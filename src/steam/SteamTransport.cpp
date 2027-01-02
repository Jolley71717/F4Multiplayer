#include "steam/SteamTransport.h"

#include "Redact.h"
#include "steam/MessageDrain.h"

namespace SteamTransport
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr std::uint8_t CONTROL_KEEPALIVE = 1;
		constexpr std::uint8_t CONTROL_BYE = 2;
		constexpr std::uint8_t BYE_BEHIND = 1;  // a goodbye's second byte: more waited to be sent than the connection could carry
		constexpr std::array   GOODBYE{ CONTROL_BYE };
		constexpr std::array   GOODBYE_BEHIND{ CONTROL_BYE, BYE_BEHIND };

		constexpr auto KEEPALIVE_INTERVAL = 1s;
		constexpr auto TIMEOUT = STEAM_TIMEOUT;
		constexpr auto CONNECT_TIMEOUT = 30s;    // includes waiting for the host to accept
		constexpr auto CLOSE_DELAY = 2s;         // lets queued messages (a rejection) arrive before closing
		constexpr auto CLOSE_LATEST = 15s;       // ... and no longer than this, when much is queued on a slow line
		constexpr auto LAST_WORDS = 500ms;       // what still waits as our side ends gets this long, and only if something waits

		Answer SendTo(const SteamApi::Api* a_api, SteamApi::SteamId a_to, int a_channel, std::span<const std::uint8_t> a_data, bool a_reliable)
		{
			if (a_data.empty()) {
				return Answer::kTaken;
			}
			if (a_data.size() > SendQueue::MAX_MESSAGE_SIZE) {
				return Answer::kRefused;
			}
			const auto identity = SteamApi::IdentityOf(a_to);
			const int  flags = SteamApi::SEND_AUTO_RESTART_BROKEN_SESSION |
			                  (a_reliable ? SteamApi::SEND_RELIABLE : SteamApi::SEND_UNRELIABLE | SteamApi::SEND_NO_NAGLE);
			switch (a_api->SendMessageToUser(a_api->messages, &identity, a_data.data(), static_cast<std::uint32_t>(a_data.size()), flags, a_channel)) {
			case SteamApi::RESULT_OK:
				return Answer::kTaken;
			case SteamApi::RESULT_LIMIT_EXCEEDED:
				return Answer::kFull;
			default:
				return Answer::kRefused;
			}
		}

		// SendQueue's way to Steam, for reliable messages to a_to.
		auto ReliablyTo(const SteamApi::Api* a_api, SteamApi::SteamId a_to)
		{
			return [a_api, a_to](int a_channel, std::span<const std::uint8_t> a_data) { return SendTo(a_api, a_to, a_channel, a_data, true); };
		}

		// Why a connection ends over a message, for the log.
		std::string Why(SendResult a_result, std::size_t a_size, std::size_t a_waiting)
		{
			switch (a_result) {
			case SendResult::kBehind:
				return std::format("{} bytes wait to be sent and the connection can't keep up", a_waiting);
			case SendResult::kTooLarge:
				return std::format("a message of {} bytes is more than Steam takes", a_size);
			default:
				return "Steam would not take a message for it";
			}
		}

		// Bytes sent reliably to a_to that it hasn't acknowledged; none when Steam can't say.
		std::optional<std::size_t> UnackedBytes(const SteamApi::Api* a_api, SteamApi::SteamId a_to)
		{
			if (!a_api->GetSessionConnectionInfo) {
				return std::nullopt;
			}
			const auto                 identity = SteamApi::IdentityOf(a_to);
			SteamApi::ConnectionStatus now;
			if (a_api->GetSessionConnectionInfo(a_api->messages, &identity, nullptr, &now) != SteamApi::CONNECTION_CONNECTED || now.pendingReliable < 0 || now.sentUnackedReliable < 0) {
				return std::nullopt;
			}
			return static_cast<std::size_t>(now.pendingReliable) + static_cast<std::size_t>(now.sentUnackedReliable);
		}

		// A keepalive goes past the queue: refused, the next is a second away.
		void SendKeepAlive(const SteamApi::Api* a_api, SteamApi::SteamId a_to, int a_channel)
		{
			static_cast<void>(SendTo(a_api, a_to, a_channel, { &CONTROL_KEEPALIVE, 1 }, true));
		}

		std::mutex                                     countsLock;
		std::map<SteamApi::SteamId, SendQueue::Counts> counts;  // what DescribeWaiting says

		// Keeps the status line's numbers of a_to, when they changed since a_told.
		void Tell(SteamApi::SteamId a_to, const SendQueue& a_queue, SendQueue::Counts& a_told)
		{
			if (const auto now = a_queue.Numbers(); now != a_told) {
				a_told = now;
				const std::scoped_lock l{ countsLock };
				counts[a_to] = now;
			}
		}

		std::span<const std::uint8_t> Payload(const SteamApi::NetworkingMessage& a_message)
		{
			if (!a_message.data || a_message.size <= 0) {
				return {};
			}
			return { static_cast<const std::uint8_t*>(a_message.data), static_cast<std::size_t>(a_message.size) };
		}
	}

	SteamApi::SteamId ParseAddress(std::string_view a_address)
	{
		constexpr auto PREFIX = "steam:"sv;
		if (!a_address.starts_with(PREFIX)) {
			return 0;
		}
		a_address.remove_prefix(PREFIX.size());
		SteamApi::SteamId id = 0;
		const auto [ptr, ec] = std::from_chars(a_address.data(), a_address.data() + a_address.size(), id);
		return ec == std::errc{} && ptr == a_address.data() + a_address.size() ? id : 0;
	}

	std::string FormatAddress(SteamApi::SteamId a_id)
	{
		return std::format("steam:{}", a_id);
	}

	std::string DescribeWaiting()
	{
		const std::scoped_lock l{ countsLock };
		std::string            out = "steamWaits=[";
		for (const auto& [id, now] : counts) {
			out += std::format("{}{} now={} most={} largest={} full={}", out.ends_with('[') ? "" : ", ", Redact::Alias(id), now.waiting, now.most, now.largest, now.refusals);
		}
		return out + "]";
	}
}

using namespace SteamTransport;

SteamServerTransport::SteamServerTransport(std::size_t a_maxPeers) :
	maxPeers(a_maxPeers)
{}

SteamServerTransport::~SteamServerTransport()
{
	Close();
}

void SteamServerTransport::Receive(int a_channel, Clock::time_point a_now, std::vector<TransportEvent>& a_out)
{
	const auto api = SteamApi::Loaded();
	SteamApi::DrainMessages(api, a_channel, [&](const SteamApi::NetworkingMessage& a_message) {
		const auto from = SteamApi::SteamIdOf(a_message.peer);
		const auto payload = Payload(a_message);
		if (!from || payload.empty()) {
			return;
		}

		auto known = ids.find(from);
		if (a_channel == CHANNEL_CONTROL_TO_SERVER) {
			if (payload[0] == CONTROL_KEEPALIVE && known == ids.end()) {
				if (peers.size() >= maxPeers) {
					return;
				}
				const auto id = nextId++;
				auto& peer = peers[id];
				peer.id = from;
				peer.lastHeard = a_now;
				peer.nextKeepAlive = a_now + KEEPALIVE_INTERVAL;
				ids[from] = id;
				a_out.push_back({ TransportEvent::Type::kConnect, id, {} });
				SendKeepAlive(api, from, CHANNEL_CONTROL_TO_CLIENT);
				return;
			}
			if (known == ids.end()) {
				return;
			}
			auto& peer = peers.at(known->second);
			if (peer.closing) {
				return;
			}
			if (payload[0] == CONTROL_BYE) {
				a_out.push_back({ TransportEvent::Type::kDisconnect, known->second, {} });
				Forget(peers.find(known->second));
			} else {
				peer.lastHeard = a_now;
			}
			return;
		}

		// Data only counts from players whose connection we opened (their keepalive came first).
		if (known == ids.end()) {
			return;
		}
		auto& peer = peers.at(known->second);
		if (peer.closing) {
			return;
		}
		peer.lastHeard = a_now;
		a_out.push_back({ TransportEvent::Type::kPacket, known->second, { payload.begin(), payload.end() } });
	});
}

void SteamServerTransport::Forget(std::unordered_map<PeerId, Peer>::iterator a_it)
{
	if (const auto api = SteamApi::Loaded()) {
		const auto identity = SteamApi::IdentityOf(a_it->second.id);
		api->CloseSessionWithUser(api->messages, &identity);
	}
	ids.erase(a_it->second.id);
	peers.erase(a_it);
}

void SteamServerTransport::Poll(std::vector<TransportEvent>& a_out, int)
{
	for (const auto id : std::exchange(pendingDisconnects, {})) {
		a_out.push_back({ TransportEvent::Type::kDisconnect, id, {} });
	}

	const auto api = SteamApi::Loaded();
	if (!api) {
		return;
	}

	// Data before control, so a goodbye is handled after the packets sent before it.
	const auto now = Clock::now();
	Receive(CHANNEL_TO_SERVER, now, a_out);
	Receive(CHANNEL_CONTROL_TO_SERVER, now, a_out);

	for (auto it = peers.begin(); it != peers.end();) {
		auto& peer = it->second;
		if (peer.queue.Waiting()) {
			Check(it->first, peer, peer.queue.Pump(now, ReliablyTo(api, peer.id)), 0, now);
			if (!peer.closing && !peer.queue.Waiting() && !std::exchange(peer.caughtUpSaid, true)) {
				REX::INFO("SteamServer: {} has all that waited for it", Redact::Alias(peer.id));
			}
		}
		Tell(peer.id, peer.queue, peer.told);
		if (peer.closing) {
			if (now >= peer.closeLatest || (now >= peer.closeAt && !peer.queue.Waiting() && UnackedBytes(api, peer.id).value_or(0) == 0)) {
				const auto next = std::next(it);
				Forget(it);
				it = next;
				continue;
			}
		} else if (now - peer.lastHeard > TIMEOUT) {
			a_out.push_back({ TransportEvent::Type::kDisconnect, it->first, {} });
			const auto next = std::next(it);
			Forget(it);
			it = next;
			continue;
		} else if (now >= peer.nextKeepAlive) {
			if (!peer.queue.Waiting()) {  // (what waits is word enough from us as it comes in)
				SendKeepAlive(api, peer.id, CHANNEL_CONTROL_TO_CLIENT);
			}
			peer.nextKeepAlive = now + KEEPALIVE_INTERVAL;
		}
		++it;
	}
}

void SteamServerTransport::Send(PeerId a_peer, std::span<const std::uint8_t> a_data, bool a_reliable)
{
	const auto api = SteamApi::Loaded();
	const auto it = peers.find(a_peer);
	if (!api || it == peers.end() || it->second.closing) {
		return;
	}
	auto& peer = it->second;
	if (a_reliable) {
		SendReliable(a_peer, peer, CHANNEL_TO_CLIENT, a_data, Clock::now());
	} else if (!peer.queue.Waiting()) {  // (Steam is full: it would be refused, and the next one is newer)
		static_cast<void>(SendTo(api, peer.id, CHANNEL_TO_CLIENT, a_data, false));
	}
}

void SteamServerTransport::SendReliable(PeerId a_id, Peer& a_peer, int a_channel, std::span<const std::uint8_t> a_data, Clock::time_point a_now)
{
	const auto api = SteamApi::Loaded();
	const auto result = a_peer.queue.Reliable(a_channel, a_data, a_now, ReliablyTo(api, a_peer.id));
	if (a_peer.queue.Waiting() && !std::exchange(a_peer.queuedSaid, true)) {
		REX::INFO("SteamServer: Steam takes no more for {} just now; the rest waits here and goes in order (said once a connection)", Redact::Alias(a_peer.id));
	}
	Check(a_id, a_peer, result, a_data.size(), a_now);
}

void SteamServerTransport::Check(PeerId a_id, Peer& a_peer, SendResult a_result, std::size_t a_size, Clock::time_point a_now)
{
	if (a_result == SendResult::kOk) {
		return;
	}
	if (a_peer.closing) {
		a_peer.queue.Clear();  // it is ending already
		return;
	}
	REX::WARN("SteamServer: closing the connection to {}: {}", Redact::Alias(a_peer.id), Why(a_result, a_size, a_peer.queue.Bytes()));
	a_peer.queue.Clear();
	End(a_id, a_peer, a_result == SendResult::kBehind ? std::span<const std::uint8_t>{ GOODBYE_BEHIND } : std::span<const std::uint8_t>{ GOODBYE }, a_now);
}

// Its goodbye goes behind what waits, and the connection is closed once that is out (Poll).
void SteamServerTransport::End(PeerId a_id, Peer& a_peer, std::span<const std::uint8_t> a_goodbye, Clock::time_point a_now)
{
	a_peer.closing = true;
	a_peer.closeAt = a_now + CLOSE_DELAY;
	a_peer.closeLatest = a_now + CLOSE_LATEST;
	pendingDisconnects.push_back(a_id);
	SendReliable(a_id, a_peer, CHANNEL_CONTROL_TO_CLIENT, a_goodbye, a_now);
}

void SteamServerTransport::Disconnect(PeerId a_peer)
{
	const auto api = SteamApi::Loaded();
	const auto it = peers.find(a_peer);
	if (!api || it == peers.end() || it->second.closing) {
		return;
	}
	End(a_peer, it->second, GOODBYE, Clock::now());
}

void SteamServerTransport::Close()
{
	const auto api = SteamApi::Loaded();
	if (api) {
		const auto until = Clock::now() + LAST_WORDS;
		for (auto& [id, peer] : peers) {
			if (!peer.closing) {
				End(id, peer, GOODBYE, Clock::now());
			}
		}
		// What still waits for somebody gets a moment, its goodbye last.
		while (std::ranges::any_of(peers, [](const auto& a_peer) { return a_peer.second.queue.Waiting(); }) && Clock::now() < until) {
			std::this_thread::sleep_for(SendQueue::AGAIN);
			for (auto& [id, peer] : peers) {
				Check(id, peer, peer.queue.Pump(Clock::now(), ReliablyTo(api, peer.id)), 0, Clock::now());
			}
		}
	}
	// The sessions are left to expire, so the goodbyes still go out.
	peers.clear();
	ids.clear();
	pendingDisconnects.clear();
}

std::string SteamServerTransport::Describe(PeerId a_peer) const
{
	const auto it = peers.find(a_peer);
	return it != peers.end() ? "steam " + Redact::Alias(it->second.id) : "steam ?";
}

std::uint64_t SteamServerTransport::Identity(PeerId a_peer) const
{
	const auto it = peers.find(a_peer);
	return it != peers.end() ? it->second.id : 0;
}

void SteamClient::Run(std::string a_address, std::uint16_t)
{
	const auto api = SteamApi::Loaded();
	const auto host = ParseAddress(a_address);
	if (!api || !host) {
		REX::ERROR("SteamClient: can't connect to {} ({})", host ? Redact::Alias(host) : "that address"s, api ? "bad address" : "Steam isn't running");
		Finish();
		return;
	}

	const auto started = Clock::now();
	auto       lastHeard = started;
	auto       nextKeepAlive = started;
	auto       nextQueued = started;
	bool       connected = false;
	bool       hostClosed = false;
	bool       queuedSaid = false;
	auto       failure = Failure::kNone;
	SendQueue  queue;
	SendQueue::Counts told{};
	const auto toHost = ReliablyTo(api, host);
	// Whether the connection goes on after a_result: a reliable message left out would leave a hole nobody sees.
	const auto goesOn = [&](SendResult a_result, std::size_t a_size) {
		if (a_result == SendResult::kOk) {
			return true;
		}
		REX::WARN("SteamClient: closing the connection to {}: {}", Redact::Alias(host), Why(a_result, a_size, queue.Bytes()));
		failure = a_result == SendResult::kBehind ? Failure::kBehind : Failure::kNone;
		queue.Clear();
		return false;
	};

	const auto receiveData = [&](Clock::time_point a_now) {
		SteamApi::DrainMessages(api, CHANNEL_TO_CLIENT, [&](const SteamApi::NetworkingMessage& a_message) {
			const auto payload = Payload(a_message);
			if (SteamApi::SteamIdOf(a_message.peer) != host || payload.empty()) {
				return;
			}
			lastHeard = a_now;
			if (connected) {
				Push({ Event::Type::kPacket, { payload.begin(), payload.end() } });
			}
		});
	};

	while (!stopRequested) {
		const auto now = Clock::now();

		auto pending = TakeOutgoing();
		if (connected) {
			bool good = goesOn(queue.Pump(now, toHost), 0);
			for (const auto& packet : pending) {
				if (!good) {
					break;
				}
				if (packet.reliable) {
					good = goesOn(queue.Reliable(CHANNEL_TO_SERVER, packet.data, now, toHost), packet.data.size());
				} else if (!queue.Waiting()) {  // (Steam is full: it would be refused, and the next one is newer)
					static_cast<void>(SendTo(api, host, CHANNEL_TO_SERVER, packet.data, false));
				}
			}
			Tell(host, queue, told);
			if (!good) {
				break;
			}
			if (queue.Waiting() && !std::exchange(queuedSaid, true)) {
				REX::INFO("SteamClient: Steam takes no more for {} just now; the rest waits here and goes in order (said once a connection)", Redact::Alias(host));
			}
		}
		if (connected && now >= nextQueued && QueueWatched()) {
			auto unacked = UnackedBytes(api, host);
			SetQueued(unacked ? std::optional{ *unacked + queue.Bytes() } : std::nullopt);
			nextQueued = now + 50ms;
		}
		if (now >= nextKeepAlive) {
			if (!queue.Waiting()) {
				SendKeepAlive(api, host, CHANNEL_CONTROL_TO_SERVER);
			}
			nextKeepAlive = now + KEEPALIVE_INTERVAL;
		}

		// Data before control, so a rejection is shown before the goodbye that follows it.
		receiveData(now);
		SteamApi::DrainMessages(api, CHANNEL_CONTROL_TO_CLIENT, [&](const SteamApi::NetworkingMessage& a_message) {
			const auto payload = Payload(a_message);
			if (SteamApi::SteamIdOf(a_message.peer) != host || payload.empty()) {
				return;
			}
			lastHeard = now;
			if (payload[0] == CONTROL_BYE) {
				hostClosed = true;
				if (payload.size() > 1 && payload[1] == BYE_BEHIND) {
					failure = Failure::kBehind;
				}
			} else if (payload[0] == CONTROL_KEEPALIVE && !connected) {
				connected = true;
				status = Status::kConnected;
				Push({ Event::Type::kConnected, {} });
				REX::INFO("SteamClient: connected to {}", Redact::Alias(host));
			}
		});

		if (hostClosed) {
			receiveData(now);
			REX::INFO("SteamClient: host closed the connection{}", failure == Failure::kBehind ? ": it could not carry all the host had to send" : "");
			break;
		}
		if (!connected && now - started > CONNECT_TIMEOUT) {
			REX::WARN("SteamClient: {} did not answer", Redact::Alias(host));
			break;
		}
		if (connected && now - lastHeard > TIMEOUT) {
			REX::WARN("SteamClient: lost connection to {}", Redact::Alias(host));
			break;
		}
		std::this_thread::sleep_for(2ms);
	}

	if (connected && !hostClosed) {
		// Our goodbye, behind what still waits, which gets a moment.
		const auto until = Clock::now() + LAST_WORDS;
		auto       result = queue.Reliable(CHANNEL_CONTROL_TO_SERVER, failure == Failure::kBehind ? std::span<const std::uint8_t>{ GOODBYE_BEHIND } : std::span<const std::uint8_t>{ GOODBYE }, Clock::now(), toHost);
		while (result == SendResult::kOk && queue.Waiting() && Clock::now() < until) {
			std::this_thread::sleep_for(SendQueue::AGAIN);
			result = queue.Pump(Clock::now(), toHost);
		}
	}
	Finish(failure);
}
