// The host's side of Steam networking (src/steam/SteamTransport.cpp) against a pretend Steam: what it makes of messages from
// players, strangers and nobody, and that every message's memory is let go of (src/steam/MessageDrain.h).

#include "Test.h"

#include <charconv>
#include <condition_variable>
#include <deque>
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
	struct FakeSteam
	{
		std::map<int, std::deque<SteamApi::NetworkingMessage*>> waiting;  // by channel
		std::vector<std::pair<SteamApi::SteamId, int>>          sent;     // to whom, on which channel
		std::vector<SteamApi::SteamId>                          closed;
		int                                                     made = 0;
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
		api.SendMessageToUser = [](void*, const SteamApi::NetworkingIdentity* a_to, const void*, std::uint32_t, int, int a_channel) {
			steam->sent.emplace_back(SteamApi::SteamIdOf(*a_to), a_channel);
			return 1;
		};
		api.ReceiveMessagesOnChannel = [](void*, int a_channel, SteamApi::NetworkingMessage** a_out, int a_most) {
			auto& queue = steam->waiting[a_channel];
			int   count = 0;
			for (; count < a_most && !queue.empty(); ++count) {
				a_out[count] = queue.front();
				queue.pop_front();
			}
			return count;
		};
		api.CloseSessionWithUser = [](void*, const SteamApi::NetworkingIdentity* a_who) {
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
			now.waiting[a_channel].push_back(message.release());
			++now.made;
		}
	};
}

const SteamApi::Api* SteamApi::Loaded()
{
	return steam ? &fakeApi : nullptr;
}

namespace
{
	constexpr SteamApi::SteamId FRIEND = 101;
	constexpr SteamApi::SteamId STRANGER = 202;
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

TEST("steam transport: a queue that stays over a second behind is said once a connection, a short one never")
{
	SteamTransport::QueueWatch watch;
	auto                       now = SteamTransport::QueueWatch::Clock::time_point{} + 1h;
	const auto                 look = [&](std::optional<std::chrono::microseconds> a_wait) {
		now += 500ms;
		return watch.Due(now) && watch.Look(a_wait, now);
	};
	CHECK(watch.Due(now));
	CHECK(!watch.Due(now + 499ms));
	for (int i = 0; i < 50; ++i) {
		CHECK(!look(1s));  // not over it
	}
	for (int i = 0; i < 6; ++i) {
		CHECK(!look(2s));
	}
	CHECK(!look(200ms));  // it caught up: counted from the start again
	for (int i = 0; i < 6; ++i) {
		CHECK(!look(2s));
	}
	CHECK(!look(std::nullopt));
	for (int i = 0; i < 6; ++i) {
		CHECK(!look(2s));
	}
	CHECK(look(2s));
	for (int i = 0; i < 50; ++i) {
		CHECK(!look(5s));
	}
}
