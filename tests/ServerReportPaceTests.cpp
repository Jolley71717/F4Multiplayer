// Reports that set something in every other game, judged by the server before it passes them on: a quest completed (a HUD
// line), a choice at a quest's terminal, and the session's clock on a dedicated server (common/ClockPace.h). Honest play
// passes as it did; repeats and a pace no play makes don't.

#include "ServerFixture.h"
#include "ClockPace.h"

#include <cmath>
#include <format>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Packets = std::vector<std::vector<std::uint8_t>>;

	constexpr std::uint32_t QUEST = 0x0001ED86;

	auto QuestDone(std::uint32_t a_quest) { return Protocol::Encode(Protocol::QuestDone{ 0, a_quest }, MT::kReportQuestDone); }
	auto Choice(std::uint8_t a_row, std::uint8_t a_value) { return Protocol::Encode(Protocol::TerminalChoice{ 0, a_row, a_value, 0 }, MT::kReportTerminalChoice); }

	// A game's clock: its day count goes with the hour.
	auto Time(double a_days)
	{
		Protocol::WorldTime time;
		time.daysPassed = static_cast<float>(a_days);
		time.gameHour = static_cast<float>(std::fmod(a_days, 1.0) * 24.0);
		time.worldspace = 0x3C;
		return Protocol::Encode(time, MT::kReportTime);
	}

	void InTheWorld(Fixture& a_f, PeerId a_peer)
	{
		Protocol::PlayerState state;
		state.sequence = 1;
		state.worldspace = 0x3C;
		a_f.fake->Deliver(a_peer, Protocol::Encode(state));
	}

	bool WaitLogged(Fixture& a_f, std::string_view a_text)
	{
		return a_f.LoggedSoon(a_text);
	}
}

TEST("report pace: a quest completed is told once, and a game's own runtime quest not at all")
{
	Fixture f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.HoldClock();
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, QuestDone(QUEST));
	f.fake->Deliver(1, QuestDone(QUEST));       // again at once: a repeat
	f.fake->Deliver(1, QuestDone(0xFF000801));  // a runtime quest
	f.fake->Deliver(1, QuestDone(QUEST + 1));   // a quest line's end completes two
	auto done = Decoded(Received(f, 2), MT::kQuestDone, Protocol::DecodeQuestDone);
	REQUIRE(done.size() == 2);
	CHECK(done[0].quest == QUEST);
	CHECK(done[1].quest == QUEST + 1);
	CHECK(done[0].playerId == alice);
	CHECK(f.Logged("quest completed again"));

	// A radiant done again later is told again.
	f.Advance(3min);
	f.fake->Deliver(1, QuestDone(QUEST));
	CHECK(Decoded(Received(f, 2), MT::kQuestDone, Protocol::DecodeQuestDone).size() == 1);
}

TEST("report pace: quests completed faster than play completes them are not all told")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.HoldClock();
	Clear(f, { 1, 2 });
	for (std::uint32_t i = 0; i < 50; ++i) {
		f.fake->Deliver(1, QuestDone(QUEST + i));
	}
	const auto told = Decoded(Received(f, 2), MT::kQuestDone, Protocol::DecodeQuestDone).size();
	CHECK(told >= 4);
	CHECK(told <= 8);
	CHECK(f.Logged("quests completed faster than play completes them"));
}

TEST("report pace: a terminal choice comes from a game in the world, at a terminal's pace, and a once row once")
{
	Fixture f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.HoldClock();
	Clear(f, { 1, 2 });

	// Before her game said where she is: not taken.
	f.fake->Deliver(1, Choice(1, 2));
	CHECK(Decoded(Received(f, 2), MT::kTerminalChoice, Protocol::DecodeTerminalChoice).empty());
	CHECK(f.Logged("terminal choice before their game said where they are"));

	// At the terminal: targeting, then the race stopped and started again.
	InTheWorld(f, 1);
	f.fake->Deliver(1, Choice(1, 2));
	f.fake->Deliver(1, Choice(0, 1));
	f.fake->Deliver(1, Choice(0, 0));
	auto made = Decoded(Received(f, 2), MT::kTerminalChoice, Protocol::DecodeTerminalChoice);
	REQUIRE(made.size() == 3);
	CHECK(made[0].playerId == alice);

	// The self-destruct (a row set once): once, while it is fresh.
	f.fake->Deliver(1, Choice(4, 1));
	f.fake->Deliver(1, Choice(4, 1));
	made = Decoded(Received(f, 2), MT::kTerminalChoice, Protocol::DecodeTerminalChoice);
	REQUIRE(made.size() == 1);
	CHECK(made[0].row == 4);

	// Clicks far faster than a terminal is used: a few, then one every two seconds.
	for (int i = 0; i < 30; ++i) {
		f.fake->Deliver(1, Choice(2, static_cast<std::uint8_t>(i % 2)));
	}
	made = Decoded(Received(f, 2), MT::kTerminalChoice, Protocol::DecodeTerminalChoice);
	CHECK(made.size() <= 3);  // what is left of the burst
	CHECK(f.Logged("terminal choices faster than a terminal is used"));
	f.Advance(2s);
	f.fake->Deliver(1, Choice(2, 1));
	CHECK(Decoded(Received(f, 2), MT::kTerminalChoice, Protocol::DecodeTerminalChoice).size() == 1);
}

TEST("report pace: on a dedicated server, a clock moves the session's on at most at a sleep's pace")
{
	Fixture f;  // no host
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.HoldClock();
	Clear(f, { 1, 2 });

	const auto timeTo = [&](PeerId a_peer) { return Decoded(Received(f, a_peer), MT::kWorldTime, Protocol::DecodeWorldTime); };
	f.fake->Deliver(1, Time(3.25));
	f.fake->Deliver(1, Time(3.5));   // a night's sleep
	f.fake->Deliver(1, Time(5.5));   // two days' waits
	f.fake->Deliver(1, Time(7.5));
	f.fake->Deliver(1, Time(9.5));
	f.fake->Deliver(1, Time(11.5));  // past the week's burst
	auto told = timeTo(2);
	REQUIRE(told.size() == 6);
	CHECK(told[0].playerId == alice);
	CHECK(std::fabs(told[1].daysPassed - 3.5f) < 1e-3f);
	CHECK(std::fabs(told[4].daysPassed - 9.5f) < 1e-3f);
	CHECK(std::fabs(told[5].daysPassed - 10.25f) < 1e-3f);  // as far as the budget went: 18 of the 48 hours
	CHECK(f.Logged("clock moving on faster than sleeping does"));

	// Some minutes on, the rest follows.
	f.Advance(13min);  // 30 hours to go: a day every ten minutes
	f.fake->Deliver(1, Time(11.5));
	told = timeTo(2);
	REQUIRE(told.size() == 1);
	CHECK(std::fabs(told[0].daysPassed - 11.5f) < 1e-3f);
}

TEST("report pace: the host's own game's clock is the session's, sleeps and all")
{
	constexpr std::uint64_t HOST = 0x1111;
	Server::Options         options;
	options.hostIdentity = HOST;
	Fixture f{ options };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	JoinAs(f, 2, "Bob");
	f.HoldClock();
	Clear(f, { 1, 2 });
	for (const double days : { 3.25, 4.25, 5.25, 6.25, 7.25 }) {
		f.fake->Deliver(1, Time(days));
	}
	const auto told = Decoded(Received(f, 2), MT::kWorldTime, Protocol::DecodeWorldTime);
	REQUIRE(told.size() == 5);
	CHECK(std::fabs(told[4].daysPassed - 7.25f) < 1e-3f);
	CHECK(!f.Logged("clock moving on faster than sleeping does"));
}

TEST("report pace: the dedicated server's console names whose clock is the session's")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Clear(f, { 1, 2, 3 });

	f.server.Console(std::format("clock {}", bob));
	REQUIRE(WaitLogged(f, std::format("player {}'s game keeps the session's clock", bob)));
	f.fake->Deliver(1, Time(3.25));  // Alice, the lowest number, no longer
	f.fake->Deliver(2, Time(8.5));
	auto told = Decoded(Received(f, 3), MT::kWorldTime, Protocol::DecodeWorldTime);
	REQUIRE(told.size() == 1);
	CHECK(told[0].playerId == bob);

	f.server.Console("clock auto");
	REQUIRE(WaitLogged(f, "the session's clock is the host's game's, else the lowest player number's"));
	f.fake->Deliver(2, Time(8.6));
	CHECK(Decoded(Received(f, 3), MT::kWorldTime, Protocol::DecodeWorldTime).empty());
}
