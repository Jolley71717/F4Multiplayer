// The host's side of Steam networking (src/steam/SteamTransport.cpp) against a pretend Steam: what it makes of messages from
// players, strangers and nobody, and that every message's memory is let go of (src/steam/MessageDrain.h).

#include "Test.h"

#include <charconv>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <stdexcept>

#undef ERROR  // wingdi.h's, should anything bring it

// The log, which SteamTransport.cpp and ClientConnection.h write to. Nothing here reads it.
namespace REX
{
	template <class... Args>
	void INFO(std::format_string<Args...>, Args&&...)
	{}
	template <class... Args>
	void WARN(std::format_string<Args...>, Args&&...)
	{}
	template <class... Args>
	void ERROR(std::format_string<Args...>, Args&&...)
	{}
}

using namespace std::literals;

#include "../src/steam/SteamTransport.cpp"

namespace
{
	constexpr SteamApi::SteamId FRIEND = 101;
	constexpr SteamApi::SteamId STRANGER = 202;
	constexpr SteamApi::SteamId HOST = 301;  // the host as the friend's game knows them

	// Steam's connection between a host and a friend, as Valve's csteamnetworkingmessages.cpp has it: each side has its own
	// end, and what it sent that the other hasn't acknowledged. An end that breaks with something unacknowledged takes no
	// message more unless told to start again; one that breaks with nothing starts again by itself, without a word. Either
	// way what was unacknowledged is gone. Used under FakeSteam's lock.
	struct Link
	{
		struct Sent
		{
			int                       channel;
			std::vector<std::uint8_t> bytes;
		};
		struct End
		{
			int              connection = 0;  // 0: none
			bool             failed = false;
			bool             wire = true;     // what this end sends arrives
			std::deque<Sent> unacknowledged;
		};
		End                                                                       host;
		End                                                                       buddy;
		int                                                                       last = 0;
		bool                                                                      numbered = true;  // Steam says the connection's number
		std::function<void(SteamApi::SteamId, int, std::vector<std::uint8_t>)>     deliver;

		End& From(SteamApi::SteamId a_to) { return a_to == HOST ? buddy : host; }
		End& To(SteamApi::SteamId a_to) { return a_to == HOST ? host : buddy; }

		int Send(SteamApi::SteamId a_to, int a_channel, std::vector<std::uint8_t> a_bytes, bool a_restart)
		{
			auto& from = From(a_to);
			if (from.connection == 0) {
				if (from.failed && !a_restart) {
					return 35;  // k_EResultConnectFailed
				}
				from.failed = false;
				from.connection = ++last;
			}
			from.unacknowledged.push_back({ a_channel, std::move(a_bytes) });
			Carry();
			return SteamApi::RESULT_OK;
		}

		void Carry()
		{
			for (const auto& [to, sender] : { std::pair{ HOST, FRIEND }, std::pair{ FRIEND, HOST } }) {
				auto& from = From(to);
				auto& other = To(to);
				if (!from.wire || from.connection == 0) {
					continue;
				}
				if (other.connection == 0) {  // the new connection comes in
					other.connection = from.connection;
					other.failed = false;
				}
				if (other.connection != from.connection) {
					continue;  // the old one is still there on that side
				}
				for (auto& message : from.unacknowledged) {
					deliver(sender, message.channel, std::move(message.bytes));
				}
				from.unacknowledged.clear();
			}
		}

		// Steam gives up one end: it heard nothing for too long.
		static void Break(End& a_end)
		{
			a_end.failed = !a_end.unacknowledged.empty();
			a_end.unacknowledged.clear();
			a_end.connection = 0;
		}

		void Close(SteamApi::SteamId a_with)
		{
			auto&      mine = From(a_with);
			auto&      other = To(a_with);
			const auto was = mine.connection;
			mine = { .wire = mine.wire };
			if (was != 0 && mine.wire && other.connection == was) {
				Break(other);
			}
		}

		int Info(SteamApi::SteamId a_with, SteamApi::ConnectionInfo* a_info)
		{
			const auto& mine = From(a_with);
			if (a_info && numbered) {
				const auto text = std::format("#{} P2P steamid:{}", mine.connection, a_with);
				std::ranges::copy(text, a_info->description);
			}
			return mine.connection != 0 ? SteamApi::CONNECTION_CONNECTED : 0;
		}
	};

	struct FakeSteam
	{
		std::unique_ptr<Link>                                   link;     // in place of all of the below but waiting and closed
		int                                                     number = 0;  // of the connection with anybody, 0: not said
		std::mutex                                              lock;     // SteamClient has a thread of its own
		std::map<int, std::deque<SteamApi::NetworkingMessage*>> waiting;  // by channel
		std::vector<std::pair<SteamApi::SteamId, int>>          sent;     // to whom, on which channel
		std::vector<SteamApi::SteamId>                          closed;
		// Steam's queue for each player: what waits there, and how much it lets wait. Nothing goes out but by Drain.
		std::size_t                                             limit = SIZE_MAX;
		std::map<SteamApi::SteamId, std::size_t>                queued;
		int                                                     broken = 0;      // not 0: what it answers every message
		int                                                     refusals = 0;
		bool                                                    tells = false;   // whether it says how a connection stands
		std::vector<std::pair<int, std::vector<std::uint8_t>>>  taken;           // in the order Steam took them, the reliable ones
		int                                                     unreliable = 0;  // taken
		int                                                     made = 0;

		void Drain(std::size_t a_bytes)
		{
			for (auto& [id, bytes] : queued) {
				bytes -= (std::min)(bytes, a_bytes);
			}
		}
		int                                                     released = 0;
	};
	FakeSteam* steam = nullptr;

	struct Message : SteamApi::NetworkingMessage
	{
		std::vector<std::uint8_t> bytes;
	};

	SteamApi::Api FakeApi()
	{
		SteamApi::Api api;
		api.SendMessageToUser = [](void*, const SteamApi::NetworkingIdentity* a_to, const void* a_data, std::uint32_t a_size, int a_flags, int a_channel) {
			const std::scoped_lock l{ steam->lock };
			if (steam->link) {
				const auto bytes = static_cast<const std::uint8_t*>(a_data);
				return steam->link->Send(SteamApi::SteamIdOf(*a_to), a_channel, { bytes, bytes + a_size }, (a_flags & SteamApi::SEND_AUTO_RESTART_BROKEN_SESSION) != 0);
			}
			if (steam->broken != 0) {
				return steam->broken;
			}
			auto& queued = steam->queued[SteamApi::SteamIdOf(*a_to)];
			const auto size = a_size + SteamTransport::SendQueue::STEAM_HEADER;
			if (queued + size > steam->limit) {
				++steam->refusals;
				return SteamApi::RESULT_LIMIT_EXCEEDED;
			}
			if (steam->limit != SIZE_MAX) {
				queued += size;
			}
			steam->sent.emplace_back(SteamApi::SteamIdOf(*a_to), a_channel);
			if (a_flags & SteamApi::SEND_RELIABLE) {
				const auto bytes = static_cast<const std::uint8_t*>(a_data);
				steam->taken.push_back({ a_channel, { bytes, bytes + a_size } });
			} else {
				++steam->unreliable;
			}
			return SteamApi::RESULT_OK;
		};
		api.GetSessionConnectionInfo = [](void*, const SteamApi::NetworkingIdentity* a_who, SteamApi::ConnectionInfo* a_info, SteamApi::ConnectionStatus* a_out) {
			const std::scoped_lock l{ steam->lock };
			if (steam->link) {
				return steam->link->Info(SteamApi::SteamIdOf(*a_who), a_info);
			}
			if (!steam->tells) {
				return 0;
			}
			if (a_info && steam->number != 0) {
				std::ranges::copy(std::format("#{} P2P", steam->number), a_info->description);
			}
			if (a_out) {
				a_out->pendingReliable = static_cast<int>(steam->queued[SteamApi::SteamIdOf(*a_who)]);
				a_out->sentUnackedReliable = 0;
			}
			return SteamApi::CONNECTION_CONNECTED;
		};
		api.ReceiveMessagesOnChannel = [](void*, int a_channel, SteamApi::NetworkingMessage** a_out, int a_most) {
			const std::scoped_lock l{ steam->lock };
			auto& queue = steam->waiting[a_channel];
			int   count = 0;
			for (; count < a_most && !queue.empty(); ++count) {
				a_out[count] = queue.front();
				queue.pop_front();
			}
			return count;
		};
		api.CloseSessionWithUser = [](void*, const SteamApi::NetworkingIdentity* a_who) {
			const std::scoped_lock l{ steam->lock };
			if (steam->link) {
				steam->link->Close(SteamApi::SteamIdOf(*a_who));
			}
			steam->closed.push_back(SteamApi::SteamIdOf(*a_who));
			return true;
		};
		api.ReleaseMessage = [](SteamApi::NetworkingMessage* a_message) {
			++steam->released;
			delete static_cast<Message*>(a_message);
		};
		return api;
	}
	const SteamApi::Api fakeApi = FakeApi();

	struct Running
	{
		FakeSteam now;
		Running() { steam = &now; }
		~Running()
		{
			for (auto& [channel, queue] : now.waiting) {
				for (const auto message : queue) {
					delete static_cast<Message*>(message);
				}
			}
			steam = nullptr;
		}

		// a_from 0: a sender that is no Steam account.
		void Send(SteamApi::SteamId a_from, int a_channel, std::vector<std::uint8_t> a_bytes)
		{
			auto message = std::make_unique<Message>();
			message->bytes = std::move(a_bytes);
			message->data = message->bytes.empty() ? nullptr : message->bytes.data();
			message->size = static_cast<std::int32_t>(message->bytes.size());
			if (a_from != 0) {
				message->peer = SteamApi::IdentityOf(a_from);
			}
			const std::scoped_lock l{ now.lock };
			message->messageNumber = ++now.made;
			now.waiting[a_channel].push_back(message.release());
		}
	};
}

const SteamApi::Api* SteamApi::Loaded()
{
	return steam ? &fakeApi : nullptr;
}

namespace
{
	using Type = TransportEvent::Type;
}

TEST("steam transport: refused and malformed messages come to nothing, and every one is let go of")
{
	Running                     run;
	SteamServerTransport        transport{ 1 };
	std::vector<TransportEvent> events;

	run.Send(0, CHANNEL_CONTROL_TO_SERVER, { CONTROL_KEEPALIVE });  // from no Steam account
	run.Send(FRIEND, CHANNEL_CONTROL_TO_SERVER, {});                // empty
	run.Send(FRIEND, CHANNEL_TO_SERVER, { 1, 2, 3 });               // before any hello
	run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, { 77 });          // no word we know, from someone who isn't in
	transport.Poll(events, 0);
	CHECK(events.empty());
	CHECK(run.now.sent.empty());
	CHECK(run.now.released == 4);

	run.Send(FRIEND, CHANNEL_CONTROL_TO_SERVER, { CONTROL_KEEPALIVE });
	transport.Poll(events, 0);
	REQUIRE(events.size() == 1u);
	CHECK(events[0].type == Type::kConnect);
	CHECK(transport.Identity(events[0].peer) == FRIEND);
	CHECK(transport.Source(events[0].peer) == 0u);

	// The transport is full: the next one is not answered.
	events.clear();
	run.now.sent.clear();
	run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, { CONTROL_KEEPALIVE });
	run.Send(STRANGER, CHANNEL_TO_SERVER, { 9 });
	run.Send(FRIEND, CHANNEL_TO_SERVER, { 4, 5 });
	run.Send(FRIEND, CHANNEL_TO_SERVER, {});
	transport.Poll(events, 0);
	REQUIRE(events.size() == 1u);
	CHECK(events[0].type == Type::kPacket);
	CHECK((events[0].data == std::vector<std::uint8_t>{ 4, 5 }));
	CHECK(std::ranges::none_of(run.now.sent, [](const auto& a_sent) { return a_sent.first == STRANGER; }));

	events.clear();
	run.Send(FRIEND, CHANNEL_CONTROL_TO_SERVER, { CONTROL_BYE });
	transport.Poll(events, 0);
	REQUIRE(events.size() == 1u);
	CHECK(events[0].type == Type::kDisconnect);
	CHECK((run.now.closed == std::vector<SteamApi::SteamId>{ FRIEND }));
	CHECK(run.now.released == run.now.made);
}

TEST("steam transport: more messages than one asking brings are all read and let go of")
{
	Running run;
	for (int i = 0; i < 150; ++i) {
		run.Send(FRIEND, CHANNEL_TO_CLIENT, { 1 });
	}
	int read = 0;
	SteamApi::DrainMessages(&fakeApi, CHANNEL_TO_CLIENT, [&](const SteamApi::NetworkingMessage&) { ++read; });
	CHECK(read == 150);
	CHECK(run.now.released == 150);
}

TEST("steam transport: a message whose reading fails is let go of, and those that came with it")
{
	Running run;
	for (int i = 0; i < 3; ++i) {
		run.Send(FRIEND, CHANNEL_TO_CLIENT, { 1 });
	}
	bool threw = false;
	try {
		SteamApi::DrainMessages(&fakeApi, CHANNEL_TO_CLIENT, [](const SteamApi::NetworkingMessage&) { throw std::runtime_error{ "no memory" }; });
	} catch (const std::runtime_error&) {
		threw = true;
	}
	CHECK(threw);
	CHECK(run.now.released == 3);
}

namespace
{
	using SteamTransport::Answer;
	using SteamTransport::SendQueue;
	using SteamTransport::SendResult;

	std::vector<std::uint8_t> Numbered(std::uint32_t a_number, std::size_t a_size)
	{
		std::vector<std::uint8_t> bytes((std::max)(a_size, sizeof(a_number)), 0x5A);
		std::memcpy(bytes.data(), &a_number, sizeof(a_number));
		return bytes;
	}

	// The numbers of the data messages Steam took on a_channel, in its order.
	std::vector<std::uint32_t> TakenOn(FakeSteam& a_steam, int a_channel)
	{
		const std::scoped_lock     l{ a_steam.lock };
		std::vector<std::uint32_t> out;
		for (const auto& [channel, bytes] : a_steam.taken) {
			if (channel == a_channel && bytes.size() >= 4) {
				std::uint32_t number = 0;
				std::memcpy(&number, bytes.data(), sizeof(number));
				out.push_back(number);
			}
		}
		return out;
	}

	bool InOrder(const std::vector<std::uint32_t>& a_numbers, std::uint32_t a_count)
	{
		if (a_numbers.size() != a_count) {
			return false;
		}
		for (std::uint32_t i = 0; i < a_count; ++i) {
			if (a_numbers[i] != i) {
				return false;
			}
		}
		return true;
	}

	// The last goodbye Steam took on a_channel, or empty.
	std::vector<std::uint8_t> GoodbyeOn(FakeSteam& a_steam, int a_channel)
	{
		const std::scoped_lock l{ a_steam.lock };
		for (const auto& [channel, bytes] : a_steam.taken) {
			if (channel == a_channel && !bytes.empty() && bytes[0] == CONTROL_BYE) {
				return bytes;
			}
		}
		return {};
	}

	// A host with a friend let in.
	struct Hosting
	{
		Running                     run;
		SteamServerTransport        transport{ 8 };
		std::vector<TransportEvent> events;
		PeerId                      peer = 0;

		Hosting() { peer = Join(FRIEND); }

		PeerId Join(SteamApi::SteamId a_who)
		{
			events.clear();
			run.Send(a_who, CHANNEL_CONTROL_TO_SERVER, { CONTROL_KEEPALIVE });
			transport.Poll(events, 0);
			return events.empty() ? 0 : events.back().peer;
		}

		// Polls for a_for, a_perPoll bytes leaving Steam's queue before each.
		template <class Done>
		bool Until(std::chrono::milliseconds a_for, std::size_t a_perPoll, Done&& a_done)
		{
			const auto until = std::chrono::steady_clock::now() + a_for;
			while (!a_done()) {
				if (std::chrono::steady_clock::now() > until) {
					return false;
				}
				run.now.Drain(a_perPoll);
				transport.Poll(events, 0);
				std::this_thread::sleep_for(1ms);
			}
			return true;
		}

		bool Ended() const
		{
			return std::ranges::any_of(events, [](const auto& a_event) { return a_event.type == Type::kDisconnect; });
		}
	};
}

TEST("steam send queue: in order across channels, offered again no sooner than AGAIN and a bounded number at a time")
{
	using Clock = SendQueue::Clock;
	const auto                                start = Clock::time_point{} + 1h;
	SendQueue                                 queue;
	std::vector<std::pair<int, std::uint8_t>> got;
	int                                       room = 2;
	int                                       asked = 0;
	const auto                                send = [&](int a_channel, std::span<const std::uint8_t> a_data) {
        ++asked;
        if (room == 0) {
            return Answer::kFull;
        }
        --room;
        got.emplace_back(a_channel, a_data[0]);
        return Answer::kTaken;
	};
	for (std::uint8_t i = 0; i < 200; ++i) {
		CHECK(queue.Reliable(i % 3, std::array{ i }, start, send) == SendResult::kOk);
	}
	CHECK(asked == 3);  // those behind one that waits are not offered before it
	CHECK(got.size() == 2);
	CHECK(queue.Bytes() == 198 * (1 + SendQueue::OVERHEAD));
	room = 1000;
	CHECK(queue.Pump(start + SendQueue::AGAIN - 1ms, send) == SendResult::kOk);
	CHECK(got.size() == 2);
	auto now = start + SendQueue::AGAIN;
	CHECK(queue.Pump(now, send) == SendResult::kOk);
	CHECK(got.size() == 2 + SendQueue::MOST_AT_ONCE);
	// Full again in the middle: that one stays first.
	room = 5;
	CHECK(queue.Pump(now, send) == SendResult::kOk);
	room = 1000;
	for (int i = 0; i < 10; ++i) {
		now += SendQueue::AGAIN;
		CHECK(queue.Pump(now, send) == SendResult::kOk);
	}
	CHECK(!queue.Waiting());
	CHECK(queue.Bytes() == 0);
	CHECK((queue.Numbers() == SendQueue::Counts{ 0, 198 * (1 + SendQueue::OVERHEAD), 1, 2 }));
	REQUIRE(got.size() == 200);
	for (std::uint8_t i = 0; i < 200; ++i) {
		CHECK((got[i] == std::pair{ i % 3, i }));
	}
}

TEST("steam send queue: too large, too much waiting and refused for good are each said, and nothing blocks it")
{
	const auto now = SendQueue::Clock::time_point{} + 1h;
	const auto full = [](int, std::span<const std::uint8_t>) { return Answer::kFull; };
	const auto taken = [](int, std::span<const std::uint8_t>) { return Answer::kTaken; };
	const auto refused = [](int, std::span<const std::uint8_t>) { return Answer::kRefused; };
	const std::vector<std::uint8_t> largest(SendQueue::MAX_MESSAGE_SIZE);
	const std::vector<std::uint8_t> larger(SendQueue::MAX_MESSAGE_SIZE + 1);
	SendQueue                       queue;
	CHECK(queue.Reliable(0, larger, now, taken) == SendResult::kTooLarge);
	CHECK(!queue.Waiting());
	CHECK(queue.Reliable(0, largest, now, taken) == SendResult::kOk);
	CHECK(queue.Reliable(0, std::array<std::uint8_t, 1>{}, now, refused) == SendResult::kBroken);
	CHECK(!queue.Waiting());
	int kept = 0;
	while (queue.Reliable(0, largest, now, full) == SendResult::kOk) {
		++kept;
		REQUIRE(kept < 100);
	}
	CHECK(kept == 15);  // 8 MB, each a little over 512 KB
	CHECK(queue.Bytes() <= SendQueue::MAX_WAITING);
	CHECK(queue.Pump(now + 1s, refused) == SendResult::kBroken);
	queue.Clear();
	CHECK(!queue.Waiting());
	CHECK(queue.Bytes() == 0);
}

TEST("steam transport: a joiner's world of 1040 KB arrives whole and in order through a queue of 512 KB")
{
	Hosting host;
	host.run.now.limit = 512 * 1024;
	constexpr std::uint32_t COUNT = 1400;
	std::size_t             bytes = 0;
	for (std::uint32_t i = 0; i < COUNT; ++i) {
		const auto message = Numbered(i, i % 100 == 0 ? 30000 : 440);
		bytes += message.size();
		host.transport.Send(host.peer, message, true);
	}
	CHECK(bytes > 1000 * 1000);
	CHECK(TakenOn(host.run.now, CHANNEL_TO_CLIENT).size() < COUNT);
	host.transport.Poll(host.events, 0);
	CHECK(DescribeWaiting().contains(Redact::Alias(FRIEND) + " now="));
	CHECK(!DescribeWaiting().contains(" now=0 "));
	CHECK(DescribeWaiting().contains(" largest=30000 "));
	// What may be lost waits for nobody, and doesn't go past what waits.
	host.transport.Send(host.peer, Numbered(7, 20), false);
	CHECK(host.run.now.unreliable == 0);
	CHECK(host.Until(20s, 8000, [&] { return TakenOn(host.run.now, CHANNEL_TO_CLIENT).size() >= COUNT; }));
	CHECK(InOrder(TakenOn(host.run.now, CHANNEL_TO_CLIENT), COUNT));
	CHECK(!host.Ended());
	CHECK(DescribeWaiting().contains(" now=0 most="));
	CHECK(!DescribeWaiting().contains(" most=0 "));
	host.transport.Send(host.peer, Numbered(7, 20), false);
	CHECK(host.run.now.unreliable == 1);
}

TEST("steam transport: the largest message goes through Steam's own queue")
{
	Hosting host;
	host.run.now.limit = 512 * 1024;
	host.transport.Send(host.peer, Numbered(0, SendQueue::MAX_MESSAGE_SIZE), true);
	host.transport.Send(host.peer, Numbered(1, 10), true);
	CHECK(TakenOn(host.run.now, CHANNEL_TO_CLIENT).size() == 1);
	CHECK(host.Until(5s, 100'000, [&] { return TakenOn(host.run.now, CHANNEL_TO_CLIENT).size() == 2; }));
	CHECK(!host.Ended());
}

TEST("steam transport: a line that stalls in the middle of a session loses nothing, and the others notice nothing")
{
	Hosting    host;
	const auto other = host.Join(STRANGER);
	REQUIRE(other != 0);
	host.run.now.limit = 4000;
	for (std::uint32_t i = 0; i < 300; ++i) {
		host.transport.Send(host.peer, Numbered(i, 100), true);
	}
	const auto refusals = host.run.now.refusals;
	const auto before = TakenOn(host.run.now, CHANNEL_TO_CLIENT).size();
	// Stalled: asked now and then, not at every poll.
	CHECK(!host.Until(200ms, 0, [] { return false; }));
	CHECK(TakenOn(host.run.now, CHANNEL_TO_CLIENT).size() == before);
	CHECK(host.run.now.refusals > refusals);
	CHECK(host.run.now.refusals - refusals <= 21);
	host.run.now.sent.clear();
	host.transport.Send(other, Numbered(0, 10), true);
	CHECK(host.run.now.sent.size() == 1);
	host.run.now.taken.pop_back();  // (that one is not the friend's)
	CHECK(host.Until(10s, 2000, [&] { return TakenOn(host.run.now, CHANNEL_TO_CLIENT).size() >= 300; }));
	CHECK(InOrder(TakenOn(host.run.now, CHANNEL_TO_CLIENT), 300));
	CHECK(!host.Ended());
}

TEST("steam transport: over 8 MB waiting, a message too large or one refused for good, the player goes, told why, and comes back to an empty queue")
{
	for (const int way : { 0, 1, 2 }) {
		Hosting host;
		host.run.now.limit = 512 * 1024;
		if (way == 0) {
			for (std::uint32_t i = 0; i < 100; ++i) {
				host.transport.Send(host.peer, Numbered(i, 100'000), true);
			}
		} else if (way == 1) {
			host.transport.Send(host.peer, Numbered(0, SendQueue::MAX_MESSAGE_SIZE + 1), true);
		} else {
			host.run.now.broken = 3;  // k_EResultNoConnection
			host.transport.Send(host.peer, Numbered(0, 10), true);
			host.run.now.broken = 0;
		}
		host.events.clear();
		host.transport.Poll(host.events, 0);
		CHECK(host.Ended());
		CHECK(host.events.size() == 1);
		// Nothing more goes to it but the goodbye.
		const auto before = TakenOn(host.run.now, CHANNEL_TO_CLIENT).size();
		host.transport.Send(host.peer, Numbered(1, 10), true);
		CHECK(host.Until(5s, 50'000, [&] { return host.transport.Identity(host.peer) == 0; }));
		CHECK(host.run.now.closed.empty() == (way == 2));  // a broken one is gone already
		CHECK(TakenOn(host.run.now, CHANNEL_TO_CLIENT).size() == before);
		if (way != 2) {  // (there is no connection for it there)
			CHECK((GoodbyeOn(host.run.now, CHANNEL_CONTROL_TO_CLIENT) == (way == 0 ? std::vector<std::uint8_t>{ CONTROL_BYE, BYE_BEHIND } : std::vector<std::uint8_t>{ CONTROL_BYE })));
		}
		if (way == 2) {
			CHECK(host.Join(FRIEND) == 0);  // told that it is over first
		}
		const auto again = host.Join(FRIEND);
		CHECK(again != 0);
		CHECK(again != host.peer);
		host.run.now.taken.clear();
		host.transport.Send(again, Numbered(0, 10), true);
		CHECK(InOrder(TakenOn(host.run.now, CHANNEL_TO_CLIENT), 1));
	}
}

TEST("steam transport: a goodbye goes out behind all that waits, on closing one player and on closing down")
{
	for (const bool all : { false, true }) {
		Hosting host;
		host.run.now.limit = 3000;
		for (std::uint32_t i = 0; i < 100; ++i) {
			host.transport.Send(host.peer, Numbered(i, 100), true);
		}
		if (all) {
			std::atomic<bool> stop{ false };
			std::thread       line{ [&] {
				while (!stop) {
					{
						const std::scoped_lock l{ host.run.now.lock };
						host.run.now.Drain(3000);
					}
					std::this_thread::sleep_for(1ms);
				}
			} };
			host.transport.Close();
			stop = true;
			line.join();
		} else {
			host.transport.Disconnect(host.peer);
			CHECK(GoodbyeOn(host.run.now, CHANNEL_CONTROL_TO_CLIENT).empty());
			CHECK(host.Until(10s, 500, [&] { return !host.run.now.closed.empty(); }));
		}
		CHECK(InOrder(TakenOn(host.run.now, CHANNEL_TO_CLIENT), 100));
		CHECK((GoodbyeOn(host.run.now, CHANNEL_CONTROL_TO_CLIENT) == std::vector<std::uint8_t>{ CONTROL_BYE }));
		CHECK(host.run.now.taken.back().second[0] == CONTROL_BYE);
	}
	// Closed no sooner than all is out: not with some of it waiting here, nor with some on its way in Steam's queue.
	{
		Hosting host;
		host.run.now.limit = 1000;
		host.run.now.tells = true;
		for (std::uint32_t i = 0; i < 15; ++i) {
			host.transport.Send(host.peer, Numbered(i, 100), true);
		}
		host.transport.Disconnect(host.peer);
		CHECK(!host.Until(CLOSE_DELAY + 300ms, 0, [&] { return !host.run.now.closed.empty(); }));
		host.run.now.Drain(1000);
		CHECK(!host.Until(100ms, 0, [&] { return !host.run.now.closed.empty(); }));
		CHECK((GoodbyeOn(host.run.now, CHANNEL_CONTROL_TO_CLIENT) == std::vector<std::uint8_t>{ CONTROL_BYE }));
		host.run.now.Drain(1000);
		CHECK(host.Until(2s, 0, [&] { return !host.run.now.closed.empty(); }));
		CHECK(InOrder(TakenOn(host.run.now, CHANNEL_TO_CLIENT), 15));
	}
	// A line that takes nothing holds up closing down no longer than a moment.
	Hosting host;
	host.run.now.limit = 50;
	host.transport.Send(host.peer, Numbered(0, 100), true);
	const auto before = std::chrono::steady_clock::now();
	host.transport.Close();
	CHECK(std::chrono::steady_clock::now() - before < 2s);
}

TEST("steam client: what Steam refuses goes again in order, and too much waiting ends it, told why")
{
	constexpr auto WAIT = 10s;
	const auto     until = [&](auto&& a_done) {
        const auto end = std::chrono::steady_clock::now() + WAIT;
        while (!a_done()) {
            if (std::chrono::steady_clock::now() > end) {
                return false;
            }
            std::this_thread::sleep_for(1ms);
        }
        return true;
	};
	const auto locked = [](FakeSteam& a_steam, auto&& a_do) {
		const std::scoped_lock l{ a_steam.lock };
		a_do();
	};
	// Connects, and waits for its first keepalive: what the host answers comes after it (what is there before is an earlier
	// connection's, and read by nobody).
	const auto connect = [&](Running& a_run, SteamClient& a_client) {
		std::size_t before = 0;
		locked(a_run.now, [&] { before = a_run.now.sent.size(); });
		return a_client.Connect("steam:101", 0) && until([&] {
			bool sent = false;
			locked(a_run.now, [&] { sent = a_run.now.sent.size() > before; });
			return sent;
		});
	};
	Running     run;
	SteamClient client;
	REQUIRE(connect(run, client));
	run.Send(FRIEND, CHANNEL_CONTROL_TO_CLIENT, { CONTROL_KEEPALIVE });
	REQUIRE(until([&] { return client.GetStatus() == ClientConnection::Status::kConnected; }));
	static_cast<void>(client.Poll());
	locked(run.now, [&] { run.now.limit = 20'000; });
	for (std::uint32_t i = 0; i < 1000; ++i) {
		client.Send(Numbered(i, 100), true);
	}
	CHECK(until([&] {
		locked(run.now, [&] { run.now.Drain(4000); });
		return TakenOn(run.now, CHANNEL_TO_SERVER).size() >= 1000;
	}));
	CHECK(InOrder(TakenOn(run.now, CHANNEL_TO_SERVER), 1000));
	CHECK(client.GetStatus() == ClientConnection::Status::kConnected);
	CHECK(until([&] { return DescribeWaiting().contains(" now=0 "); }));
	CHECK(DescribeWaiting().contains(" largest=100 "));

	for (std::uint32_t i = 0; i < 100; ++i) {
		client.Send(Numbered(i, 100'000), true);
	}
	CHECK(until([&] {
		locked(run.now, [&] { run.now.Drain(4000); });
		return client.GetStatus() == ClientConnection::Status::kDisconnected;
	}));
	const auto events = client.Poll();
	REQUIRE(events.size() == 1);
	CHECK(events[0].failure == ConnectionFailure::kBehind);
	CHECK((GoodbyeOn(run.now, CHANNEL_CONTROL_TO_SERVER) == std::vector<std::uint8_t>{ CONTROL_BYE, BYE_BEHIND }));
	client.Disconnect();

	// The host says the same of its side; a plain goodbye says nothing.
	for (const bool behind : { true, false }) {
		locked(run.now, [&] { run.now.limit = SIZE_MAX; });
		REQUIRE(connect(run, client));
		run.Send(FRIEND, CHANNEL_CONTROL_TO_CLIENT, { CONTROL_KEEPALIVE });
		run.Send(FRIEND, CHANNEL_CONTROL_TO_CLIENT, behind ? std::vector<std::uint8_t>{ CONTROL_BYE, BYE_BEHIND } : std::vector<std::uint8_t>{ CONTROL_BYE });
		REQUIRE(until([&] { return client.GetStatus() == ClientConnection::Status::kDisconnected; }));
		const auto said = client.Poll();
		REQUIRE(!said.empty());
		CHECK(said.back().failure == (behind ? ConnectionFailure::kBehind : ConnectionFailure::kNone));
		client.Disconnect();
	}

	// Leaving with something still waiting: it goes first, then the goodbye.
	REQUIRE(connect(run, client));
	run.Send(FRIEND, CHANNEL_CONTROL_TO_CLIENT, { CONTROL_KEEPALIVE });
	REQUIRE(until([&] { return client.GetStatus() == ClientConnection::Status::kConnected; }));
	locked(run.now, [&] {
		run.now.taken.clear();
		run.now.queued.clear();
		run.now.limit = 1000;
		run.now.refusals = 0;
	});
	for (std::uint32_t i = 0; i < 20; ++i) {
		client.Send(Numbered(i, 100), true);
	}
	REQUIRE(until([&] {
		bool refused = false;
		locked(run.now, [&] { refused = run.now.refusals > 0; });
		return refused;
	}));
	std::thread leaving{ [&] { client.Disconnect(); } };
	std::this_thread::sleep_for(30ms);
	locked(run.now, [&] { run.now.limit = SIZE_MAX; });
	leaving.join();
	CHECK(InOrder(TakenOn(run.now, CHANNEL_TO_SERVER), 20));
	CHECK(run.now.taken.back().second[0] == CONTROL_BYE);
}

namespace
{
	std::vector<std::uint8_t> KeepAliveOf(std::uint8_t a_kind, std::uint32_t a_connection)
	{
		const auto bytes = SteamTransport::Encode(KeepAlive{ a_kind, a_connection });
		return { bytes.begin(), bytes.end() };
	}

	// A host and a friend's game on one modeled Steam connection, the friend in.
	struct Pair
	{
		Running                     run;
		SteamServerTransport        transport{ 8 };
		SteamClient                 client;
		std::vector<TransportEvent> hostGot;
		std::vector<std::uint32_t>  friendGot;
		bool                        friendEnded = false;
		PeerId                      peer = 0;

		Pair()
		{
			run.now.link = std::make_unique<Link>();
			run.now.link->deliver = [this](SteamApi::SteamId a_from, int a_channel, std::vector<std::uint8_t> a_bytes) {
				auto message = std::make_unique<Message>();
				message->bytes = std::move(a_bytes);
				message->data = message->bytes.data();
				message->size = static_cast<std::int32_t>(message->bytes.size());
				message->peer = SteamApi::IdentityOf(a_from);
				run.now.waiting[a_channel].push_back(message.release());
				++run.now.made;
			};
			CHECK(Connect());
		}
		~Pair() { client.Disconnect(); }

		bool Connect()
		{
			friendEnded = false;
			hostGot.clear();
			if (!client.Connect(SteamTransport::FormatAddress(HOST), 0) || !Until([&] { return client.GetStatus() == ClientConnection::Status::kConnected; })) {
				return false;
			}
			peer = transport.Identity(Last(Type::kConnect)) == FRIEND ? Last(Type::kConnect) : 0;
			return peer != 0;
		}

		PeerId Last(Type a_type) const
		{
			PeerId last = 0;
			for (const auto& event : hostGot) {
				last = event.type == a_type ? event.peer : last;
			}
			return last;
		}

		std::size_t Count(Type a_type) const
		{
			return static_cast<std::size_t>(std::ranges::count(hostGot, a_type, &TransportEvent::type));
		}

		void Step()
		{
			transport.Poll(hostGot, 0);
			for (const auto& event : client.Poll()) {
				if (event.type == ClientConnection::Event::Type::kPacket) {
					std::uint32_t number = 0;
					std::memcpy(&number, event.data.data(), sizeof(number));
					friendGot.push_back(number);
				}
				friendEnded = friendEnded || event.type == ClientConnection::Event::Type::kDisconnected;
			}
			std::this_thread::sleep_for(1ms);
		}

		template <class Done>
		bool Until(Done&& a_done, std::chrono::milliseconds a_for = 8s)
		{
			const auto end = std::chrono::steady_clock::now() + a_for;
			while (!a_done()) {
				if (std::chrono::steady_clock::now() > end) {
					return false;
				}
				Step();
			}
			return true;
		}

		void Host(std::uint32_t a_number) { transport.Send(peer, Numbered(a_number, 50), true); }

		template <class Do>
		void OnLink(Do&& a_do)
		{
			const std::scoped_lock l{ run.now.lock };
			a_do(*run.now.link);
			run.now.link->Carry();
		}
	};
}

TEST("steam break: a short one that Steam holds through loses nothing, and nobody notices")
{
	Pair pair;
	pair.Host(0);
	pair.OnLink([](Link& a_link) { a_link.host.wire = a_link.buddy.wire = false; });
	for (std::uint32_t i = 1; i < 20; ++i) {
		pair.Host(i);
	}
	CHECK(!pair.Until([&] { return pair.friendEnded || pair.Count(Type::kDisconnect) > 0; }, 2500ms));
	CHECK(pair.friendGot.size() == 1);
	pair.OnLink([](Link& a_link) { a_link.host.wire = a_link.buddy.wire = true; });
	CHECK(pair.Until([&] { return pair.friendGot.size() == 20; }));
	CHECK(InOrder(pair.friendGot, 20));
	CHECK(pair.Count(Type::kDisconnect) == 0);
	CHECK(DescribeWaiting().contains("steam=#1 up="));
	CHECK(DescribeWaiting().contains("state=3"));
	CHECK(!DescribeWaiting().contains(std::to_string(HOST)));
}

// Steam gives the connection up with something not acknowledged on the host's side, the friend's, or both. Whoever has
// something lost learns it at their next send; the other may get a new connection without a word. Both must end, nothing
// sent after the hole may arrive, and the friend joins again.
TEST("steam break: whichever side lost something, both end, nothing comes after the hole and the friend is in again")
{
	struct Way
	{
		bool host;
		bool buddy;
		bool numbered;  // else only the refusals and the keepalives' second byte tell
	};
	for (const auto way : { Way{ true, true, true }, Way{ true, false, true }, Way{ false, true, true }, Way{ true, true, false }, Way{ true, false, false }, Way{ false, true, false } }) {
		Pair pair;
		pair.OnLink([&](Link& a_link) { a_link.numbered = way.numbered; });
		pair.Host(0);
		CHECK(pair.Until([&] { return pair.friendGot.size() == 1; }));
		pair.OnLink([&](Link& a_link) {
			a_link.host.wire = !way.host;
			a_link.buddy.wire = !way.buddy;
		});
		if (way.host) {
			pair.Host(1);
		}
		if (way.buddy) {
			pair.client.Send(Numbered(1, 50), true);
			CHECK(pair.Until([&] {
				bool there = false;
				pair.OnLink([&](Link& a_link) { there = !a_link.buddy.unacknowledged.empty(); });
				return there;
			}));
		}
		pair.hostGot.clear();
		pair.OnLink([&](Link& a_link) {
			CHECK(a_link.host.unacknowledged.empty() == !way.host);
			CHECK(a_link.buddy.unacknowledged.empty() == !way.buddy);
			Link::Break(a_link.host);
			Link::Break(a_link.buddy);
			a_link.host.wire = a_link.buddy.wire = true;
		});
		if (way.host || way.numbered) {  // (without numbers the host's would clear the friend's refusal)
			pair.Host(2);
		}
		pair.client.Send(Numbered(2, 50), true);
		CHECK(pair.Until([&] { return pair.friendEnded; }));
		if (way.host) {
			CHECK(pair.Count(Type::kDisconnect) == 1);
			CHECK(pair.friendGot.size() == 1);  // 2 after the missing 1 would be the hole
		}
		if (way.buddy) {
			CHECK(pair.Count(Type::kPacket) == 0);
		}
		const auto before = pair.peer;
		CHECK(pair.Connect());
		CHECK(pair.peer != before);
		CHECK(pair.transport.Identity(before) == 0);
		pair.friendGot.clear();
		pair.Host(0);
		CHECK(pair.Until([&] { return pair.friendGot.size() == 1; }));
		CHECK(pair.Count(Type::kConnect) == 1);
		CHECK(!pair.friendEnded);
	}
}

TEST("steam break: a friend who comes back before the host noticed, or while the old connection is closing, is let in at once")
{
	for (const bool closing : { false, true }) {
		Hosting host;
		host.run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_STARTING, 7));
		host.events.clear();
		host.transport.Poll(host.events, 0);
		REQUIRE(host.events.size() == 1);
		const auto old = host.events[0].peer;
		host.run.now.limit = 1000;
		for (std::uint32_t i = 0; i < 30; ++i) {
			host.transport.Send(old, Numbered(i, 100), true);
		}
		if (closing) {
			host.transport.Disconnect(old);
		}
		// The same connection's own keepalives change nothing.
		host.events.clear();
		host.run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_STARTING, 7));
		host.run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_UNDER_WAY, 7));
		host.transport.Poll(host.events, 0);
		CHECK(host.events.size() == (closing ? 1u : 0u));
		CHECK(host.transport.Identity(old) == STRANGER);

		host.events.clear();
		host.run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_STARTING, 8));
		host.transport.Poll(host.events, 0);
		REQUIRE(host.events.size() == (closing ? 1u : 2u));
		if (!closing) {
			CHECK(host.events[0].type == Type::kDisconnect);
			CHECK(host.events[0].peer == old);
		}
		CHECK(host.events.back().type == Type::kConnect);
		const auto now = host.events.back().peer;
		CHECK(now != old);
		CHECK(host.transport.Identity(now) == STRANGER);
		CHECK(host.transport.Identity(old) == 0);
		CHECK(host.run.now.closed.empty());  // that would be the new one
		// Nothing of what waited for the old one goes to the new.
		host.run.now.taken.clear();
		host.run.now.Drain(1000);
		CHECK(!host.Until(100ms, 1000, [] { return false; }));
		CHECK(TakenOn(host.run.now, CHANNEL_TO_CLIENT).empty());
		host.transport.Send(now, Numbered(0, 10), true);
		CHECK(InOrder(TakenOn(host.run.now, CHANNEL_TO_CLIENT), 1));
	}
}

// The side that lost something would be refused, but the other's new connection comes in first and clears that.
TEST("steam break: the new connection coming in before the side that lost something sends hides nothing")
{
	for (const bool hostLost : { true, false }) {
		Pair pair;
		pair.Host(0);
		CHECK(pair.Until([&] { return pair.friendGot.size() == 1; }));
		pair.hostGot.clear();
		pair.OnLink([&](Link& a_link) {
			auto& lost = hostLost ? a_link.host : a_link.buddy;
			lost.unacknowledged.push_back({ 0, { 1 } });
			Link::Break(a_link.host);
			Link::Break(a_link.buddy);
			CHECK(lost.failed);
			const auto data = Numbered(7, 50);
			CHECK(a_link.Send(hostLost ? HOST : FRIEND, hostLost ? CHANNEL_TO_SERVER : CHANNEL_TO_CLIENT, { data.begin(), data.end() }, false) == SteamApi::RESULT_OK);
			CHECK(!lost.failed);
		});
		CHECK(pair.Until([&] { return pair.friendEnded && pair.Count(Type::kDisconnect) == 1; }));
		CHECK(pair.Count(Type::kPacket) == 0);
		CHECK(pair.friendGot.size() == 1);
		CHECK(pair.Connect());
	}
}

// Their goodbye was lost and Steam's connection is still up, so all of it comes at once: the last of the old, then the new.
TEST("steam break: what a friend sent after they began to connect anew is the new connection's, their hello first")
{
	for (const bool known : { true, false }) {
		Hosting host;
		host.events.clear();
		if (known) {
			host.run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_STARTING, 7));
			host.transport.Poll(host.events, 0);
			REQUIRE(host.events.size() == 1);
		}
		const auto old = known ? host.events[0].peer : 0;
		host.events.clear();
		const auto say = [&](std::uint32_t a_number) {
			const auto bytes = Numbered(a_number, 10);
			host.run.Send(STRANGER, CHANNEL_TO_SERVER, { bytes.begin(), bytes.end() });
		};
		say(1);
		host.run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_STARTING, 8));
		say(2);
		host.run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_STARTING, 8));  // (said until they hear from us: the first counts)
		host.run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_UNDER_WAY, 8));
		say(3);
		const auto friends = Numbered(4, 10);
		host.run.Send(FRIEND, CHANNEL_TO_SERVER, { friends.begin(), friends.end() });
		host.transport.Poll(host.events, 0);

		std::vector<std::pair<Type, std::uint32_t>> got;
		PeerId now = 0;
		for (const auto& event : host.events) {
			std::uint32_t number = 0;
			if (event.type == Type::kPacket) {
				std::memcpy(&number, event.data.data(), sizeof(number));
			}
			now = event.type == Type::kConnect ? event.peer : now;
			CHECK(event.peer == (number == 4 ? host.peer : number == 1 || event.type == Type::kDisconnect ? old : now));
			got.emplace_back(event.type, number);
		}
		const std::vector<std::pair<Type, std::uint32_t>> all{ { Type::kPacket, 1 }, { Type::kPacket, 4 }, { Type::kDisconnect, 0 }, { Type::kConnect, 0 }, { Type::kPacket, 2 }, { Type::kPacket, 3 } };
		const std::vector<std::pair<Type, std::uint32_t>> fresh{ { Type::kPacket, 4 }, { Type::kConnect, 0 }, { Type::kPacket, 2 }, { Type::kPacket, 3 } };
		CHECK(got == (known ? all : fresh));
	}
	// Only one who begins anew: another's last words still come before their goodbye.
	Hosting host;
	host.events.clear();
	host.run.Send(FRIEND, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_UNDER_WAY, 9));
	const auto last = Numbered(5, 10);
	host.run.Send(FRIEND, CHANNEL_TO_SERVER, { last.begin(), last.end() });
	host.run.Send(FRIEND, CHANNEL_CONTROL_TO_SERVER, { CONTROL_BYE });
	host.transport.Poll(host.events, 0);
	REQUIRE(host.events.size() == 2);
	CHECK(host.events[0].type == Type::kPacket);
	CHECK(host.events[1].type == Type::kDisconnect);
}

TEST("steam break: an earlier connection's last words don't count for the next")
{
	Pair pair;
	pair.client.Disconnect();
	CHECK(pair.Until([&] { return pair.Count(Type::kDisconnect) == 1; }));
	pair.OnLink([](Link& a_link) {
		a_link.deliver(HOST, CHANNEL_CONTROL_TO_CLIENT, { CONTROL_BYE });
	});
	CHECK(pair.Connect());
	CHECK(!pair.Until([&] { return pair.friendEnded; }, 100ms));
}

TEST("steam break: a closing that ends after the friend's next connection came in leaves that one alone")
{
	for (const bool next : { false, true }) {
		Hosting host;
		host.run.now.tells = true;
		host.run.now.number = 1;
		host.transport.Send(host.peer, Numbered(0, 10), true);
		host.transport.Disconnect(host.peer);
		host.run.now.number = next ? 2 : 1;
		CHECK(host.Until(5s, 50'000, [&] { return host.transport.Identity(host.peer) == 0; }));
		CHECK(host.run.now.closed.empty() == next);
	}
}

TEST("steam break: the end of the old connection is told before the start of the next")
{
	Hosting host;
	host.transport.Poll(host.events, 0);
	host.events.clear();
	host.run.Send(FRIEND, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_STARTING, 8));
	host.run.Send(FRIEND, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_STARTING, 9));
	host.run.Send(FRIEND, CHANNEL_TO_SERVER, { 1 });
	host.run.now.broken = 35;  // the first answer is refused, so that one ends within the same Poll
	host.transport.Poll(host.events, 0);
	host.run.now.broken = 0;
	host.transport.Poll(host.events, 0);
	PeerId in = 0;
	for (const auto& event : host.events) {  // never two at once, and each that began ends
		if (event.type == Type::kConnect) {
			CHECK(in == 0);
			in = event.peer;
		} else if (event.type == Type::kDisconnect) {
			CHECK((in == event.peer || event.peer == host.peer));
			in = 0;
		}
	}
	CHECK(std::ranges::count(host.events, Type::kConnect, &TransportEvent::type) == 2);
	CHECK(std::ranges::count(host.events, Type::kDisconnect, &TransportEvent::type) == 3);
}

TEST("steam break: the number that counts is the one Steam has once the connection is up")
{
	static SteamApi::ConnectionInfo info;
	static int                      state;
	const auto say = [](int a_state, std::string_view a_text) {
		state = a_state;
		info = {};
		std::ranges::copy(a_text, info.description);
	};
	SteamApi::Api api;
	SameLine      line;
	CHECK(line.Holds(&api, FRIEND));  // a Steam that can't be asked
	api.GetSessionConnectionInfo = [](void*, const SteamApi::NetworkingIdentity*, SteamApi::ConnectionInfo* a_info, SteamApi::ConnectionStatus*) {
		*a_info = info;
		return state;
	};
	say(1, "#5 P2P");
	CHECK(line.Holds(&api, FRIEND));
	say(SteamApi::CONNECTION_CONNECTED, "#6 P2P");
	CHECK(line.Holds(&api, FRIEND));
	CHECK(line.Holds(&api, FRIEND));
	say(5, "#6 P2P");  // failed, and nothing in its place: the next send is refused
	CHECK(line.Holds(&api, FRIEND));
	say(1, "#7 P2P");
	CHECK(!line.Holds(&api, FRIEND));
	say(0, "");
	CHECK(!line.Holds(&api, FRIEND));
}

// An older version's keepalives don't say that it thinks it is in.
TEST("steam break: an older version whose connection broke is told once, and is in with its next try")
{
	Hosting host;
	host.run.now.broken = 35;
	host.transport.Send(host.peer, Numbered(0, 10), true);
	host.run.now.broken = 0;
	host.transport.Poll(host.events, 0);
	CHECK(host.Ended());
	host.run.now.taken.clear();
	host.events.clear();
	CHECK(host.Join(FRIEND) == 0);
	CHECK((GoodbyeOn(host.run.now, CHANNEL_CONTROL_TO_CLIENT) == std::vector<std::uint8_t>{ CONTROL_BYE }));
	CHECK(host.Join(FRIEND) != 0);
}

TEST("steam break: Steam's number of a connection is read from its description")
{
	CHECK(NumberIn("#123456 P2P steamid:1 vport 0") == 123456);
	CHECK(NumberIn("steamid:5 #7 P2P") == 7);
	CHECK(NumberIn("") == 0);
	CHECK(NumberIn("#") == 0);
	CHECK(NumberIn("P2P 99") == 0);
}

TEST("steam break: one who thinks they are in and isn't is told at once; an older version is let in as ever")
{
	Hosting host;
	host.events.clear();
	host.run.now.taken.clear();
	host.run.Send(STRANGER, CHANNEL_CONTROL_TO_SERVER, KeepAliveOf(KEEPALIVE_UNDER_WAY, 7));
	host.transport.Poll(host.events, 0);
	CHECK(host.events.empty());
	CHECK((GoodbyeOn(host.run.now, CHANNEL_CONTROL_TO_CLIENT) == std::vector<std::uint8_t>{ CONTROL_BYE }));
	// An older version's keepalive is one byte, whichever it is: it opens a connection, and again on one there is nothing.
	CHECK(host.Join(STRANGER) != 0);
	CHECK(host.Join(STRANGER) == 0);
	// What we send begins as it always did: all an older version reads.
	CHECK(KeepAliveOf(KEEPALIVE_STARTING, 0x01020304) == (std::vector<std::uint8_t>{ CONTROL_KEEPALIVE, KEEPALIVE_STARTING, 4, 3, 2, 1 }));
	CHECK(DecodeKeepAlive(KeepAliveOf(KEEPALIVE_UNDER_WAY, 0xFEDCBA98)).connection == 0xFEDCBA98);
	CHECK(DecodeKeepAlive(std::array{ CONTROL_KEEPALIVE }).kind == 0);
}

TEST("steam break: a keepalive refused as full ends nothing, one refused for good ends it")
{
	Hosting host;
	host.events.clear();
	host.run.now.limit = 1;  // not even a keepalive
	CHECK(!host.Until(KEEPALIVE_INTERVAL + 300ms, 0, [&] { return host.Ended(); }));
	CHECK(host.run.now.refusals > 0);
	host.run.now.limit = SIZE_MAX;
	host.run.now.broken = 35;
	CHECK(host.Until(KEEPALIVE_INTERVAL + 300ms, 0, [&] { return host.Ended(); }));
	CHECK(host.transport.Identity(host.peer) == 0);
	CHECK(host.run.now.closed.empty());
}
