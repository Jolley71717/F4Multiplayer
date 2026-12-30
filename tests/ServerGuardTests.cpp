// The server's guards (Server::Run, game/PartGuard.h): what throws in one player's message or in one timed step is logged,
// and the session goes on for everyone else. The faults are the transport's (FakeTransport::FailSends, FailPolls).

#include "ServerFixture.h"

#include "game/PartGuard.h"

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	constexpr PeerId GUARD_FIRST = 1;
	constexpr PeerId GUARD_SECOND = 2;

	bool Answers(Fixture& a_f, PeerId a_peer)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::Heartbeat{ 0x5C000001 }, MT::kHeartbeat));
		return a_f.fake->WaitFor(a_peer, Type(MT::kHeartbeatAck)).has_value();
	}
}

TEST("server guard: a message of the moment that fails is logged, and its player stays")
{
	Fixture f;
	JoinAs(f, GUARD_FIRST, "One", 0x11);
	f.fake->FailSends(MT::kHeartbeatAck, 1);
	f.fake->Deliver(GUARD_FIRST, Protocol::Encode(Protocol::Heartbeat{ 0x5C000001 }, MT::kHeartbeat));
	REQUIRE(f.fake->Settle());
	CHECK(f.LoggedTimes("could not be taken in") == 1);
	CHECK(!f.fake->Disconnected(GUARD_FIRST));
	CHECK(Answers(f, GUARD_FIRST));
}

TEST("server guard: a message about items that fails closes its player's connection alone, and they join again")
{
	Fixture f;
	JoinAs(f, GUARD_FIRST, "One", 0x11);
	JoinAs(f, GUARD_SECOND, "Two", 0x22);
	f.fake->FailSends(MT::kContainerChanged, 1);
	f.fake->Deliver(GUARD_FIRST, Protocol::Encode(Protocol::ContainerChange{ 0x0001A332, 0x0000000F, -5 }, MT::kReportContainer));
	REQUIRE(f.fake->WaitDisconnected(GUARD_FIRST));
	REQUIRE(f.fake->Settle());
	CHECK(f.LoggedTimes("could not be taken in") == 1);
	CHECK(!f.fake->Disconnected(GUARD_SECOND));
	CHECK(Answers(f, GUARD_SECOND));
	JoinAs(f, 3, "One", 0x11);
	CHECK(Answers(f, 3));
}

TEST("server guard: a player whose items fail at every join is refused after the third, and the others play on")
{
	Server::Options options;
	options.worldStateRefill = 0s;  // (each join takes a world state)
	Fixture f{ options };
	JoinAs(f, GUARD_SECOND, "Two", 0x22);
	for (PeerId peer = 11; peer <= 14; ++peer) {
		JoinAs(f, peer, "One", 0x11);
		REQUIRE(f.fake->Settle());  // all of the welcome is sent
		f.fake->FailSends(MT::kContainerChanged, 1);
		f.fake->Deliver(peer, Protocol::Encode(Protocol::ContainerChange{ 0x0001A332, 0x0000000F, -1 }, MT::kReportContainer));
		REQUIRE(f.fake->WaitDisconnected(peer));
		REQUIRE(f.fake->Settle());
		const auto refusals = Decoded(f.fake->Take(peer), MT::kReject, [](auto a_data) { return Protocol::DecodeReject(a_data); });
		CHECK(refusals.size() == (peer == 14 ? 1u : 0u));
		CHECK((refusals.empty() || refusals.front().reason == Protocol::REJECT_FAULT));
	}
	CHECK(f.server.Running());
	CHECK(Answers(f, GUARD_SECOND));
}

TEST("server guard: a player whose leaving can't be told to one is gone all the same, and the others hear all of it")
{
	constexpr std::uint32_t COMPANION = 0x0001D162;
	Fixture f;
	JoinAs(f, GUARD_FIRST, "One", 0x11);
	JoinAs(f, GUARD_SECOND, "Two", 0x22);
	JoinAs(f, 3, "Three", 0x33);
	f.fake->Deliver(GUARD_FIRST, Protocol::Encode(Protocol::CompanionReport{ COMPANION, true }));
	REQUIRE(f.fake->Settle());
	Clear(f, { GUARD_SECOND, 3 });
	f.fake->FailSends(MT::kPlayerLeft, 1);
	f.fake->Drop(GUARD_FIRST);
	REQUIRE(f.fake->Settle());
	CHECK(f.LoggedTimes("telling of a player who left failed") == 1);
	const auto second = Received(f, GUARD_SECOND);
	const auto third = Received(f, 3);
	// One of the two couldn't be told; the other was, and what comes after it reached both.
	CHECK(Count(second, MT::kPlayerLeft) + Count(third, MT::kPlayerLeft) == 1);
	CHECK(Count(second, MT::kCompanionOwner) == 1);
	CHECK(Count(third, MT::kCompanionOwner) == 1);
	CHECK(Answers(f, GUARD_SECOND));
	Clear(f, { GUARD_SECOND, 3 });
	// Nobody is there but those two: a fourth is told of them alone.
	JoinAs(f, 4, "Four", 0x44);
	CHECK(Count(Received(f, 4), MT::kPlayerJoined) == 2);
}

TEST("server guard: a step the session can't do without that fails every time stops the server, which can start again")
{
	Fixture f;
	JoinAs(f, GUARD_FIRST, "One", 0x11);
	f.fake->FailPolls();
	CHECK(f.LoggedSoon("hearing the connections failed"));
	CHECK(f.server.Running());  // not for one failure
	const auto until = std::chrono::steady_clock::now() + 30s;
	while (f.server.Running() && std::chrono::steady_clock::now() < until) {
		f.Advance(1s);
		std::this_thread::sleep_for(5ms);
	}
	CHECK(!f.server.Running());
	CHECK(f.Logged("the server stops"));
	f.server.Stop();  // its thread is ended
	CHECK(f.LoggedTimes("server: stopped") == 1);
	Server::Options options;
	options.port = f.udpPort;
	options.udpLoopbackOnly = true;
	CHECK(f.server.Start(options));
	CHECK(f.server.Running());
}

TEST("server guard: losing who holds which items asks for joining again, what is of the moment for nothing")
{
	using PartGuard::Loss;
	CHECK(PartGuard::ServerLossOf(MT::kHello) == Loss::kMustHave);
	CHECK(PartGuard::ServerLossOf(MT::kReportContainer) == Loss::kMustHave);
	CHECK(PartGuard::ServerLossOf(MT::kClaimDrop) == Loss::kMustHave);
	CHECK(PartGuard::ServerLossOf(MT::kReportQuestStage) == Loss::kJoinAgain);
	CHECK(PartGuard::ServerLossOf(MT::kPlayerState) == Loss::kNothing);
	CHECK(PartGuard::ServerLossOf(MT::kReportShot) == Loss::kNothing);
}

TEST("part guard: a file error is logged without its path")
{
	PartGuard::Watch watch;
	std::string      what;
	PartGuard::Run(watch, PartGuard::Clock::time_point{} + 1h, [] {
		throw std::filesystem::filesystem_error("rename", "C:\\Somewhere\\private.session", std::make_error_code(std::errc::permission_denied));
	}, [&](std::string_view a_what, std::uint32_t) { what = a_what; });
	CHECK(what.starts_with("a file error: "));
	CHECK(what.find("private") == std::string::npos);
}
