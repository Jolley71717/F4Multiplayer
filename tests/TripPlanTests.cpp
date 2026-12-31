// `travelto` (src/game/TripPlan.h): the dev command's words, and a long walk's packages, stops, fights and ends.

#include "Test.h"

#include "game/TripPlan.h"

using namespace std::chrono_literals;
using TripPlan::Action;

namespace
{
	const auto START = TripPlan::Clock::time_point{} + 1h;

	constexpr FriendBotPlan::Place OUTSIDE{ 0, 0x0000003C };
	constexpr FriendBotPlan::Place HALL{ 0x0001F00D, 0 };

	TripPlan::Command Go(std::string_view a_line)
	{
		auto parsed = TripPlan::Parse(a_line);
		REQUIRE(std::holds_alternative<TripPlan::Command>(parsed));
		return std::get<TripPlan::Command>(parsed);
	}

	bool Refused(std::string_view a_line)
	{
		const auto parsed = TripPlan::Parse(a_line);
		return std::holds_alternative<std::string>(parsed) && std::get<std::string>(parsed).starts_with("error: ");
	}

	// Outside, the goal a_away units east.
	TripPlan::Facts Outside(float a_away)
	{
		TripPlan::Facts f;
		f.player.inGame = true;
		f.player.ourPlace = OUTSIDE;
		f.goalThere = true;
		f.goalPlace = OUTSIDE;
		f.goalAt = { a_away, 0.0f, 0.0f };
		return f;
	}

	TripPlan::Trip Begun(std::string_view a_line = "0001CA7D 200 600")
	{
		TripPlan::Trip trip;
		trip.Start(START, Go(a_line));
		return trip;
	}
}

TEST("travelto: the command's words")
{
	CHECK(Go("").kind == TripPlan::Command::Kind::kStatus);
	CHECK(Go("stop").kind == TripPlan::Command::Kind::kStop);
	const auto plain = Go("0001CA7D");
	CHECK(plain.kind == TripPlan::Command::Kind::kGo);
	CHECK(plain.ref == 0x0001CA7Du);
	CHECK(plain.radius == TripPlan::RADIUS);
	CHECK(plain.timeout == TripPlan::TIMEOUT);
	const auto full = Go("0001CA7D 150 1200");
	CHECK(full.radius == 150.0f);
	CHECK(full.timeout == 1200s);
	for (const auto bad : { "stop now", "crate", "00000000", "0001CA7D 0", "0001CA7D x", "0001CA7D 100 0", "0001CA7D 100 3601", "0001CA7D 100 60 1" }) {
		CHECK(Refused(bad));
	}
}

TEST("travelto: one package takes the player there, and it lets go on arriving")
{
	auto trip = Begun();
	auto f = Outside(10000.0f);
	CHECK(trip.Step(START, f).action == Action::kTravel);
	int  packages = 0;
	auto now = START;
	while (f.player.us.x < 9700.0f) {
		now += 100ms;
		f.player.us.x += 40.0f;
		packages += trip.Step(now, f).action == Action::kTravel ? 1 : 0;
	}
	CHECK(packages == 0);
	f.player.us.x = 9801.0f;
	CHECK(trip.Step(now + 100ms, f).action == Action::kRelease);
	CHECK(!trip.On());
	CHECK(trip.Last().starts_with("arrived ("));
	CHECK(trip.Status(now).starts_with("not travelling; last: arrived"));
	CHECK(trip.Step(now + 200ms, f).action == Action::kNone);
}

TEST("travelto: standing still makes a new package, then says stuck, and moving starts the count again")
{
	auto trip = Begun();
	auto f = Outside(10000.0f);
	trip.Step(START, f);
	CHECK(trip.Step(START + 7s, f).action == Action::kNone);
	CHECK(trip.Step(START + 8s, f).action == Action::kTravel);
	CHECK(trip.Step(START + 16s, f).action == Action::kTravel);
	f.player.us.x = 100.0f;
	CHECK(trip.Step(START + 17s, f).action == Action::kNone);
	CHECK(trip.Step(START + 25s, f).action == Action::kTravel);
	CHECK(trip.Step(START + 33s, f).action == Action::kTravel);
	CHECK(trip.On());
	CHECK(trip.Step(START + 41s, f).action == Action::kRelease);
	CHECK(trip.Last().starts_with("stuck ("));
}

TEST("travelto: a target the ground doesn't reach counts as reached from near it")
{
	auto trip = Begun("0001CA7D 100");
	auto f = Outside(168.0f);
	trip.Step(START, f);
	CHECK(trip.Step(START + 8s, f).action == Action::kRelease);
	CHECK(trip.Last().starts_with("arrived as near as the ground goes"));
}

TEST("travelto: a menu, a load or a save holds it, and it goes on by itself")
{
	auto trip = Begun();
	auto f = Outside(10000.0f);
	trip.Step(START, f);
	f.player.menu = true;
	const auto held = trip.Step(START + 1s, f);
	CHECK(held.action == Action::kRelease);
	CHECK(held.log == "waiting: a menu is open");
	CHECK(trip.Step(START + 60s, f).action == Action::kNone);
	f.player.menu = false;
	CHECK(trip.Step(START + 61s, f).action == Action::kTravel);  // the minute stood in the menu is no standing still

	trip.LetGoFor(START + 62s, 2s);
	CHECK(trip.Step(START + 62s, f).action == Action::kRelease);
	CHECK(trip.Step(START + 63s, f).action == Action::kNone);
	CHECK(trip.Step(START + 64s, f).action == Action::kTravel);

	trip.Renew();
	CHECK(trip.Step(START + 65s, f).action == Action::kTravel);
}

TEST("travelto: a fight on the way is fought, then the way goes on")
{
	auto trip = Begun();
	auto f = Outside(10000.0f);
	trip.Step(START, f);
	f.player.target = 0xFF001111;
	CHECK(trip.Step(START + 1s, f).action == Action::kFight);
	CHECK(trip.Step(START + 30s, f).action == Action::kFight);
	f.player.target.reset();
	CHECK(trip.Step(START + 31s, f).action == Action::kFight);
	CHECK(trip.Step(START + 33s, f).action == Action::kTravel);
	CHECK(trip.On());
}

TEST("travelto: an enemy that still stands after a minute is passed over, and the next one is fought")
{
	auto trip = Begun();
	auto f = Outside(10000.0f);
	trip.Step(START, f);
	f.player.target = 0xFF001111;
	auto now = START;
	int  frames = 0;
	auto decision = trip.Step(now, f);
	while (decision.action == Action::kFight && frames < 5000) {
		now += 100ms;
		++frames;
		decision = trip.Step(now, f);
	}
	CHECK(decision.action == Action::kTravel);
	CHECK(frames == 600);
	CHECK(decision.log == "FF001111 still stands after 60 s of fighting: passed over");
	CHECK(trip.Step(now + 100ms, f).action == Action::kNone);  // it walks, with that enemy still there
	f.player.target = 0xFF002222;
	CHECK(trip.Step(now + 200ms, f).action == Action::kFight);
}

TEST("travelto: it ends when time is up, and when the target goes or is somewhere else")
{
	auto late = Begun("0001CA7D 200 30");
	auto f = Outside(10000.0f);
	late.Step(START, f);
	f.player.menu = true;  // time runs in a menu too: a plan never waits for ever
	CHECK(late.Step(START + 30s, f).action == Action::kRelease);
	CHECK(late.Last().starts_with("timed out"));

	auto gone = Begun();
	f = Outside(10000.0f);
	gone.Step(START, f);
	f.goalThere = false;
	CHECK(gone.Step(START + 1s, f).action == Action::kRelease);
	CHECK(gone.Last().starts_with("the target is gone"));

	auto moved = Begun();
	f = Outside(10000.0f);
	moved.Step(START, f);
	f.player.ourPlace = HALL;
	CHECK(moved.Step(START + 1s, f).action == Action::kRelease);
	CHECK(moved.Last().starts_with("the target is in another place now"));

	auto told = Begun();
	told.Step(START, Outside(500.0f));
	CHECK(told.End("stopped").starts_with("stopped ("));
	CHECK(told.End("stopped").empty());
}

TEST("travelto: a target that walks gets a new package, and a load's jump is not walked")
{
	auto trip = Begun();
	auto f = Outside(10000.0f);
	trip.Step(START, f);
	f.goalAt.y = 200.0f;
	CHECK(trip.Step(START + 1s, f).action == Action::kNone);
	f.goalAt.y = 300.0f;
	CHECK(trip.Step(START + 2s, f).action == Action::kTravel);
	f.player.us = { 5000.0f, 0.0f, 0.0f };
	trip.Step(START + 3s, f);
	f.player.us.x += 40.0f;
	trip.Step(START + 4s, f);
	CHECK(trip.Status(START + 4s).find(" 40 walked") != std::string::npos);
}

TEST("travelto: a player the engine took out of the world ends the trip in ten seconds, and says what they were doing")
{
	auto trip = Begun();
	auto f = Outside(10000.0f);
	trip.Step(START, f);
	f.player.inGame = false;
	const auto out = trip.Step(START + 1s, f);
	CHECK(out.action == Action::kRelease);
	CHECK(out.describe);
	CHECK(!trip.Step(START + 10s, f).describe);
	CHECK(trip.On());
	const auto ended = trip.Step(START + 11s, f);
	CHECK(ended.log.starts_with("our player is in no cell"));
	CHECK(ended.describe);
	CHECK(!trip.On());
}

TEST("travelto: a loading screen, however long, is not out of the world, and a short gap starts the count again")
{
	auto trip = Begun();
	auto f = Outside(10000.0f);
	trip.Step(START, f);
	f.player.inGame = false;
	f.player.loading = true;
	CHECK(!trip.Step(START + 1s, f).describe);
	trip.Step(START + 60s, f);
	CHECK(trip.On());
	f.player.loading = false;
	trip.Step(START + 61s, f);
	f.player.inGame = true;
	trip.Step(START + 70s, f);
	f.player.inGame = false;
	trip.Step(START + 71s, f);
	trip.Step(START + 80s, f);
	CHECK(trip.On());
}

TEST("travelto: standing still says what the player is doing, at each new package and at the end")
{
	auto trip = Begun();
	auto f = Outside(10000.0f);
	CHECK(!trip.Step(START, f).describe);
	CHECK(trip.Step(START + 8s, f).describe);
	CHECK(trip.Step(START + 16s, f).describe);
	const auto ended = trip.Step(START + 24s, f);
	CHECK(ended.log.starts_with("stuck"));
	CHECK(ended.describe);
}
