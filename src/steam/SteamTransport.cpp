#include "steam/SteamTransport.h"

#include "Redact.h"
#include "steam/MessageDrain.h"

#include <atomic>
#include <random>

namespace SteamTransport
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr std::uint8_t CONTROL_KEEPALIVE = 1;
		constexpr std::uint8_t CONTROL_BYE = 2;
		constexpr std::uint8_t BYE_BEHIND = 1;  // a goodbye's second byte: more waited to be sent than the connection could carry
		// A keepalive's second byte, and then four that name this connection of the friend's (one number for each time their
		// game connects). An older version sends only the first byte, and reads only that.
		constexpr std::uint8_t KEEPALIVE_STARTING = 1;  // the friend's side isn't up yet: it waits for our first answer
		constexpr std::uint8_t KEEPALIVE_UNDER_WAY = 2;
		constexpr std::array   GOODBYE{ CONTROL_BYE };
		constexpr std::array   GOODBYE_BEHIND{ CONTROL_BYE, BYE_BEHIND };

		constexpr auto KEEPALIVE_INTERVAL = 1s;
		constexpr auto TIMEOUT = STEAM_TIMEOUT;
		constexpr auto CONNECT_TIMEOUT = 30s;    // includes waiting for the host to accept
		constexpr auto CLOSE_DELAY = 2s;         // lets queued messages (a rejection) arrive before closing
		constexpr auto CLOSE_LATEST = 15s;       // ... and no longer than this, when much is queued on a slow line
		constexpr auto LAST_WORDS = 500ms;       // what still waits as our side ends gets this long, and only if something waits

		// Whether a message may start a Steam connection that broke again. What was queued or not acknowledged on the broken one
		// is thrown away then, and Steam tells neither side. So only these may: a friend's keepalives until the host has
		// answered, and the host's first answer (each may find an old broken connection still there, and nothing of this one can
		// be lost yet). Any other is refused once the connection broke, and ours ends with it: the friend joins again.
		enum class Broken
		{
			kRefuse,
			kRestart,
		};

		// Which answer of Steam's (EResult) a message was refused with, for the log: no more than 40 lines, as a connection that is gone
		// refuses each one.
		void SayRefused(SteamApi::SteamId a_to, int a_result, int a_channel, std::size_t a_size, bool a_reliable)
		{
			static std::atomic<int> said{ 0 };
			if (said.load() < 40 && said.fetch_add(1) < 40) {
				REX::WARN("Steam: refused a message to {} with result {} ({} bytes, channel {}, {})", Redact::Alias(a_to), a_result, a_size, a_channel, a_reliable ? "reliable" : "unreliable");
			}
		}

		Answer SendTo(const SteamApi::Api* a_api, SteamApi::SteamId a_to, int a_channel, std::span<const std::uint8_t> a_data, bool a_reliable, Broken a_broken = Broken::kRefuse)
		{
			if (a_data.empty()) {
				return Answer::kTaken;
			}
			if (a_data.size() > SendQueue::MAX_MESSAGE_SIZE) {
				return Answer::kRefused;
			}
			const auto identity = SteamApi::IdentityOf(a_to);
			const int  flags = (a_broken == Broken::kRestart ? SteamApi::SEND_AUTO_RESTART_BROKEN_SESSION : 0) |
			                  (a_reliable ? SteamApi::SEND_RELIABLE : SteamApi::SEND_UNRELIABLE | SteamApi::SEND_NO_NAGLE);
			const int  result = a_api->SendMessageToUser(a_api->messages, &identity, a_data.data(), static_cast<std::uint32_t>(a_data.size()), flags, a_channel);
			switch (result) {
			case SteamApi::RESULT_OK:
				return Answer::kTaken;
			case SteamApi::RESULT_LIMIT_EXCEEDED:
				return Answer::kFull;
			default:
				SayRefused(a_to, result, a_channel, a_data.size(), a_reliable);
				return Answer::kRefused;
			}
		}

		// SendQueue's way to Steam, for reliable messages to a_to.
		auto ReliablyTo(const SteamApi::Api* a_api, SteamApi::SteamId a_to, SameLine& a_line)
		{
			return [a_api, a_to, &a_line](int a_channel, std::span<const std::uint8_t> a_data) {
				return a_line.Holds(a_api, a_to) ? SendTo(a_api, a_to, a_channel, a_data, true) : Answer::kRefused;
			};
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
				return "it broke: Steam takes no message for it any more";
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

		// A keepalive goes past the queue: refused as full, the next is a second away. kBroken: the connection is gone.
		SendResult SendKeepAlive(const SteamApi::Api* a_api, SteamApi::SteamId a_to, int a_channel, std::span<const std::uint8_t> a_keepAlive, SameLine& a_line, Broken a_broken = Broken::kRefuse)
		{
			if (a_broken == Broken::kRefuse && !a_line.Holds(a_api, a_to)) {
				return SendResult::kBroken;
			}
			return SendTo(a_api, a_to, a_channel, a_keepAlive, true, a_broken) == Answer::kRefused ? SendResult::kBroken : SendResult::kOk;
		}

		struct KeepAlive
		{
			std::uint8_t  kind = 0;  // 0: an older version's
			std::uint32_t connection = 0;
		};

		std::array<std::uint8_t, 6> Encode(KeepAlive a_keepAlive)
		{
			std::array<std::uint8_t, 6> bytes{ CONTROL_KEEPALIVE, a_keepAlive.kind };
			for (std::size_t i = 0; i < 4; ++i) {
				bytes[2 + i] = static_cast<std::uint8_t>(a_keepAlive.connection >> (8 * i));
			}
			return bytes;
		}

		KeepAlive DecodeKeepAlive(std::span<const std::uint8_t> a_bytes)
		{
			KeepAlive out;
			if (a_bytes.size() >= 6) {
				out.kind = a_bytes[1];
				for (std::size_t i = 0; i < 4; ++i) {
					out.connection |= static_cast<std::uint32_t>(a_bytes[2 + i]) << (8 * i);
				}
			}
			return out;
		}

		// What DescribeWaiting says of one player.
		struct Shown
		{
			SendQueue::Counts counts;
			Clock::time_point since;           // our connection with them
			bool              ended = false;
			int               state = 0;       // Steam's connection, as last asked (SteamApi::ConnectionStatus::state)
			std::uint32_t     connection = 0;  // ... and its number: another one is another connection
		};
		std::mutex                         shownLock;
		std::map<SteamApi::SteamId, Shown> shown;

		// Keeps the status line's numbers of a_to, when they changed since a_told.
		void Tell(SteamApi::SteamId a_to, const SendQueue& a_queue, SendQueue::Counts& a_told)
		{
			if (const auto now = a_queue.Numbers(); now != a_told) {
				a_told = now;
				const std::scoped_lock l{ shownLock };
				shown[a_to].counts = now;
			}
		}

		void TellStarted(SteamApi::SteamId a_with, Clock::time_point a_now)
		{
			const std::scoped_lock l{ shownLock };
			shown[a_with] = { .since = a_now };
		}

		void TellEnded(SteamApi::SteamId a_with)
		{
			const std::scoped_lock l{ shownLock };
			if (const auto it = shown.find(a_with); it != shown.end()) {
				it->second.ended = true;
			}
		}

		// Asked with each keepalive.
		void TellConnection(const SteamApi::Api* a_api, SteamApi::SteamId a_with)
		{
			const auto             now = ConnectionWith(a_api, a_with);
			const std::scoped_lock l{ shownLock };
			auto&                  entry = shown[a_with];
			entry.state = now.state;
			entry.connection = now.number;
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
		const std::scoped_lock l{ shownLock };
		std::string            out = "steamWaits=[";
		for (const auto& [id, now] : shown) {
			out += std::format("{}{} now={} most={} largest={} full={} state={} steam=#{} {}", out.ends_with('[') ? "" : ", ", Redact::Alias(id), now.counts.waiting, now.counts.most, now.counts.largest,
				now.counts.refusals, now.state, now.connection, now.ended ? "ended"s : std::format("up={}s", std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - now.since).count()));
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

std::vector<SteamServerTransport::Heard> SteamServerTransport::Read(int a_channel)
{
	std::vector<Heard> heard;
	SteamApi::DrainMessages(SteamApi::Loaded(), a_channel, [&](const SteamApi::NetworkingMessage& a_message) {
		const auto from = SteamApi::SteamIdOf(a_message.peer);
		const auto payload = Payload(a_message);
		if (from && !payload.empty()) {
			heard.push_back({ a_channel, from, a_message.messageNumber, { payload.begin(), payload.end() } });
		}
	});
	return heard;
}

void SteamServerTransport::Receive(Clock::time_point a_now, std::vector<TransportEvent>& a_out)
{
	// Data before control, so a goodbye is handled after the packets sent before it.
	auto data = Read(CHANNEL_TO_SERVER);
	auto control = Read(CHANNEL_CONTROL_TO_SERVER);
	// But not what a friend sent after they began to connect anew on a Steam connection that is still up (their goodbye was
	// lost): it is the new connection's, its hello first. Steam numbers the messages of all channels together.
	std::unordered_map<SteamApi::SteamId, std::int64_t> anew;
	for (const auto& message : control) {
		const auto keepAlive = message.bytes[0] == CONTROL_KEEPALIVE ? DecodeKeepAlive(message.bytes) : KeepAlive{};
		const auto known = ids.find(message.from);
		if (keepAlive.kind == KEEPALIVE_STARTING && (known == ids.end() || peers.at(known->second).connection != keepAlive.connection)) {
			anew.try_emplace(message.from, message.number);
		}
	}
	const auto after = std::ranges::stable_partition(data, [&](const Heard& a_message) {
		const auto it = anew.find(a_message.from);
		return it == anew.end() || a_message.number <= it->second;
	});
	for (auto it = data.begin(); it != after.begin(); ++it) {
		Take(*it, a_now, a_out);
	}
	for (auto& message : control) {
		Take(message, a_now, a_out);
	}
	for (auto& message : after) {
		Take(message, a_now, a_out);
	}
}

void SteamServerTransport::Take(Heard& a_message, Clock::time_point a_now, std::vector<TransportEvent>& a_out)
{
	const auto  api = SteamApi::Loaded();
	const auto  from = a_message.from;
	const auto& payload = a_message.bytes;

	auto known = ids.find(from);
	// On another connection of Steam's than ours with them: what came before it may be missing, so this is not taken either.
	if (known != ids.end()) {
		if (auto& peer = peers.at(known->second); !peer.closing && !peer.line.Holds(api, from)) {
			Check(known->second, peer, SendResult::kBroken, 0, a_now);
		}
	}
	if (a_message.channel == CHANNEL_CONTROL_TO_SERVER) {
		const auto keepAlive = payload[0] == CONTROL_KEEPALIVE ? DecodeKeepAlive(payload) : KeepAlive{};
		// Their game connects anew while we still have the connection before, which broke for them or is being closed: that
		// one is over now, whatever still waited for it, and nothing holds the new one up. (An older version doesn't say:
		// its new hello on the old connection starts it over, ServerRun::welcome.)
		if (known != ids.end() && keepAlive.kind == KEEPALIVE_STARTING && keepAlive.connection != peers.at(known->second).connection) {
			if (!peers.at(known->second).closing || std::erase(pendingDisconnects, known->second) != 0) {
				a_out.push_back({ TransportEvent::Type::kDisconnect, known->second, {} });  // before the new one's kConnect
			}
			REX::INFO("SteamServer: {} connects anew; the connection before is over", Redact::Alias(from));
			Drop(peers.find(known->second));
			known = ids.end();
		}
		if (payload[0] == CONTROL_KEEPALIVE && known == ids.end()) {
			const bool broke = unaware.erase(from) != 0;
			if (keepAlive.kind == KEEPALIVE_UNDER_WAY || (keepAlive.kind == 0 && broke)) {
				// They think they are connected, and we ended it (or are another session by now): told at once, so they join again.
				// (An older version may be joining already: then it tries once more.)
				static_cast<void>(SendTo(api, from, CHANNEL_CONTROL_TO_CLIENT, GOODBYE, true));
				return;
			}
			if (peers.size() >= maxPeers) {
				return;
			}
			const auto id = nextId++;
			auto& peer = peers[id];
			peer.id = from;
			peer.lastHeard = a_now;
			peer.nextKeepAlive = a_now + KEEPALIVE_INTERVAL;
			peer.connection = keepAlive.connection;
			ids[from] = id;
			TellStarted(from, a_now);
			a_out.push_back({ TransportEvent::Type::kConnect, id, {} });
			Check(id, peer, SendKeepAlive(api, from, CHANNEL_CONTROL_TO_CLIENT, { &CONTROL_KEEPALIVE, 1 }, peer.line, Broken::kRestart), 1, a_now);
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
	a_out.push_back({ TransportEvent::Type::kPacket, known->second, std::move(a_message.bytes) });
}

void SteamServerTransport::Forget(std::unordered_map<PeerId, Peer>::iterator a_it)
{
	// (Another connection of Steam's by now is the friend's next one.)
	if (const auto api = SteamApi::Loaded(); api && a_it->second.line.Holds(api, a_it->second.id)) {
		const auto identity = SteamApi::IdentityOf(a_it->second.id);
		api->CloseSessionWithUser(api->messages, &identity);
	}
	Drop(a_it);
}

// Without a word to Steam: its connection is gone already, or is the friend's new one.
void SteamServerTransport::Drop(std::unordered_map<PeerId, Peer>::iterator a_it)
{
	TellEnded(a_it->second.id);
	ids.erase(a_it->second.id);
	peers.erase(a_it);
}

void SteamServerTransport::Poll(std::vector<TransportEvent>& a_out, int)
{
	for (const auto id : std::exchange(pendingDisconnects, {})) {
		a_out.push_back({ TransportEvent::Type::kDisconnect, id, {} });
		// A broken one goes now, before anything is read: the friend may be back already.
		if (const auto it = peers.find(id); it != peers.end() && it->second.broken) {
			unaware.insert(it->second.id);
			Drop(it);
		}
	}

	const auto api = SteamApi::Loaded();
	if (!api) {
		return;
	}

	const auto now = Clock::now();
	Receive(now, a_out);

	for (auto it = peers.begin(); it != peers.end();) {
		auto& peer = it->second;
		if (peer.queue.Waiting()) {
			Check(it->first, peer, peer.queue.Pump(now, ReliablyTo(api, peer.id, peer.line)), 0, now);
			if (!peer.closing && !peer.queue.Waiting() && !std::exchange(peer.caughtUpSaid, true)) {
				REX::INFO("SteamServer: {} has all that waited for it", Redact::Alias(peer.id));
			}
		}
		Tell(peer.id, peer.queue, peer.told);
		if (peer.broken) {  // just now: gone at the next Poll
			++it;
			continue;
		}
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
				Check(it->first, peer, SendKeepAlive(api, peer.id, CHANNEL_CONTROL_TO_CLIENT, { &CONTROL_KEEPALIVE, 1 }, peer.line), 1, now);
			}
			TellConnection(api, peer.id);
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
	const auto result = a_peer.queue.Reliable(a_channel, a_data, a_now, ReliablyTo(api, a_peer.id, a_peer.line));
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
	if (a_result == SendResult::kBroken) {
		// No goodbye: it would go nowhere, or to the friend's next connection. Gone at the next Poll.
		a_peer.closing = true;
		a_peer.broken = true;
		pendingDisconnects.push_back(a_id);
		return;
	}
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
				Check(id, peer, peer.queue.Pump(Clock::now(), ReliablyTo(api, peer.id, peer.line)), 0, Clock::now());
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
	KeepAlive  keepAlive{ KEEPALIVE_STARTING, std::random_device{}() };
	bool       connected = false;
	bool       hostClosed = false;
	bool       queuedSaid = false;
	auto       failure = Failure::kNone;
	SendQueue  queue;
	SendQueue::Counts told{};
	SameLine   line;
	const auto toHost = ReliablyTo(api, host, line);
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

	// Whether what the host sent may be taken. On another connection of Steam's than ours, what came before it may be missing.
	bool       broke = false;
	const auto same = [&] {
		broke = broke || (connected && !line.Holds(api, host));
		return !broke;
	};

	const auto receiveData = [&](Clock::time_point a_now) {
		SteamApi::DrainMessages(api, CHANNEL_TO_CLIENT, [&](const SteamApi::NetworkingMessage& a_message) {
			const auto payload = Payload(a_message);
			if (SteamApi::SteamIdOf(a_message.peer) != host || payload.empty() || !same()) {
				return;
			}
			lastHeard = a_now;
			if (connected) {
				Push({ Event::Type::kPacket, { payload.begin(), payload.end() } });
			}
		});
	};

	// What an earlier connection's host still sent is nobody's: its keepalive would count as an answer, its goodbye as an end.
	for (const int channel : { CHANNEL_TO_CLIENT, CHANNEL_CONTROL_TO_CLIENT }) {
		SteamApi::DrainMessages(api, channel, [](const SteamApi::NetworkingMessage&) {});
	}
	TellStarted(host, started);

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
				const auto result = SendKeepAlive(api, host, CHANNEL_CONTROL_TO_SERVER, Encode(keepAlive), line, connected ? Broken::kRefuse : Broken::kRestart);
				if (connected && !goesOn(result, 1)) {
					break;
				}
			}
			TellConnection(api, host);
			nextKeepAlive = now + KEEPALIVE_INTERVAL;
		}

		// Data before control, so a rejection is shown before the goodbye that follows it.
		receiveData(now);
		SteamApi::DrainMessages(api, CHANNEL_CONTROL_TO_CLIENT, [&](const SteamApi::NetworkingMessage& a_message) {
			const auto payload = Payload(a_message);
			if (SteamApi::SteamIdOf(a_message.peer) != host || payload.empty() || !same()) {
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
				keepAlive.kind = KEEPALIVE_UNDER_WAY;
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
		if (broke) {
			static_cast<void>(goesOn(SendResult::kBroken, 0));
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
	TellEnded(host);
	Finish(failure);
}
