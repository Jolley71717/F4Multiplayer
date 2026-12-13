// The friend bot (src/game/FriendBotPlan.h): the dev command's words, the load door the host took, the enemy fought, the
// right stick's aim, and the states the bot goes through as the host walks, goes through a door, fights and waits.

#include "Test.h"

#include "game/FriendBotPlan.h"

using namespace std::chrono_literals;
using FriendBotPlan::Action;
using FriendBotPlan::State;

namespace
{
	const auto START = FriendBotPlan::Clock::time_point{} + 1h;

	constexpr FriendBotPlan::Place HALL{ 0x0001F00D, 0 };
	constexpr FriendBotPlan::Place OUTSIDE{ 0, 0x0000003C };
	constexpr FriendBotPlan::Place CELLAR{ 0x0002BEEF, 0 };

	FriendBotPlan::Command ParseOk(std::string_view a_line)
	{
		auto parsed = FriendBotPlan::Parse(a_line);
		if (const auto error = std::get_if<std::string>(&parsed)) {
			Test::Fail(__FILE__, __LINE__, std::format("'{}' did not parse: {}", a_line, *error));
			throw Test::Abort{};
		}
		return std::get<FriendBotPlan::Command>(parsed);
	}

	bool Refused(std::string_view a_line)
	{
		const auto parsed = FriendBotPlan::Parse(a_line);
		return std::holds_alternative<std::string>(parsed) && std::get<std::string>(parsed).starts_with("error: ");
	}

	// In the hall with the host, both in the game, the host's stand-in 500 units off.
	FriendBotPlan::Facts Together()
	{
		FriendBotPlan::Facts f;
		f.inGame = true;
		f.hostKnown = true;
		f.ourPlace = HALL;
		f.hostPlace = HALL;
		f.hostHere = true;
		f.hostActor = 0xFF001234;
		f.hostAt = { 500.0f, 0.0f, 0.0f };
		f.us = { 0.0f, 0.0f, 0.0f };
		return f;
	}

	FriendBotPlan::Bot Following()
	{
		FriendBotPlan::Bot bot;
		bot.TurnOn(0);
		return bot;
	}
}

TEST("friend bot: the command's words")
{
	CHECK(ParseOk("").kind == FriendBotPlan::Command::Kind::kStatus);
	CHECK(ParseOk("status").kind == FriendBotPlan::Command::Kind::kStatus);
	const auto on = ParseOk("on");
	CHECK(on.kind == FriendBotPlan::Command::Kind::kOn);
	CHECK(on.player == 0);
	CHECK(ParseOk("on 2").player == 2);
	CHECK(ParseOk("  on   7 ").player == 7);
	CHECK(ParseOk("off").kind == FriendBotPlan::Command::Kind::kOff);
	CHECK(ParseOk("wait").kind == FriendBotPlan::Command::Kind::kWait);
	CHECK(ParseOk("follow").kind == FriendBotPlan::Command::Kind::kFollow);
	CHECK(ParseOk("mode travel").mode == FriendBotPlan::Mode::kTravel);
	CHECK(ParseOk("mode follow").mode == FriendBotPlan::Mode::kFollow);
	CHECK(Refused("on 0"));
	CHECK(Refused("on x"));
	CHECK(Refused("on 2 3"));
	CHECK(Refused("off now"));
	CHECK(Refused("mode"));
	CHECK(Refused("mode fly"));
	CHECK(Refused("teleport"));
}

TEST("friend bot: the door the host took leads where they are now, nearest to where they were last seen")
{
	const std::vector<FriendBotPlan::Door> doors{
		{ 0x10, { 0.0f, 0.0f, 0.0f }, CELLAR },
		{ 0x11, { 2000.0f, 0.0f, 0.0f }, OUTSIDE },
		{ 0x12, { 100.0f, 0.0f, 0.0f }, OUTSIDE },
	};
	const auto pick = FriendBotPlan::PickDoor(doors, OUTSIDE, { 50.0f, 10.0f, 0.0f });
	REQUIRE(pick.has_value());
	CHECK(doors[*pick].ref == 0x12);
	// The cellar door is nearer, but the host is outside.
	CHECK(doors[*FriendBotPlan::PickDoor(doors, OUTSIDE, { 0.0f, 0.0f, 0.0f })].ref == 0x12);
}

TEST("friend bot: with no door to where the host is, the nearest load door near their last spot, or none")
{
	const std::vector<FriendBotPlan::Door> doors{
		{ 0x10, { 300.0f, 0.0f, 0.0f }, CELLAR },
		{ 0x11, { 900.0f, 0.0f, 0.0f }, OUTSIDE },
	};
	const FriendBotPlan::Place elsewhere{ 0x00ABCDEF, 0 };
	const auto                 pick = FriendBotPlan::PickDoor(doors, elsewhere, { 0.0f, 0.0f, 0.0f });
	REQUIRE(pick.has_value());
	CHECK(doors[*pick].ref == 0x10);
	CHECK(!FriendBotPlan::PickDoor(doors, elsewhere, { 5000.0f, 0.0f, 0.0f }).has_value());
	CHECK(!FriendBotPlan::PickDoor({}, OUTSIDE, {}).has_value());
}

TEST("friend bot: it fights the nearest live hostile in combat it can see, near one of the two")
{
	using C = FriendBotPlan::Candidate;
	const std::vector<C> candidates{
		{ 0x01, 200.0f, 200.0f, true, true, false, true },     // hostile, asleep: not fighting
		{ 0x02, 300.0f, 300.0f, true, false, true, true },     // in combat, not hostile to us
		{ 0x03, 150.0f, 150.0f, false, true, true, true },     // dead
		{ 0x04, 100.0f, 100.0f, true, true, true, false },     // behind a wall
		{ 0x05, 900.0f, 900.0f, true, true, true, true },
		{ 0x06, 3500.0f, 2500.0f, true, true, true, true },    // far from us, near the host
		{ 0x07, 5000.0f, 5000.0f, true, true, true, true },    // far from both
	};
	const auto pick = FriendBotPlan::PickTarget(candidates);
	REQUIRE(pick.has_value());
	CHECK(candidates[*pick].ref == 0x05);
	const std::vector<C> onlyFar{ candidates[5], candidates[6] };
	CHECK(onlyFar[*FriendBotPlan::PickTarget(onlyFar)].ref == 0x06);
	CHECK(!FriendBotPlan::PickTarget({ candidates[0], candidates[1], candidates[2], candidates[3], candidates[6] }).has_value());
}

TEST("friend bot: the right stick turns toward the target and fires once on it")
{
	const auto right = FriendBotPlan::AimAt(45.0f, 0.0f);
	CHECK(right.rightX > 0.79f);
	CHECK(right.rightY == 0.0f);
	CHECK(!right.fire);
	const auto left = FriendBotPlan::AimAt(-15.0f, 0.0f);
	CHECK(left.rightX < -0.39f);
	CHECK(left.rightX > -0.41f);
	// Below the aim: the game's pitch grows looking down, so the stick goes down (negative).
	CHECK(FriendBotPlan::AimAt(0.0f, 10.0f).rightY < 0.0f);
	CHECK(FriendBotPlan::AimAt(0.0f, -10.0f).rightY > 0.0f);
	const auto on = FriendBotPlan::AimAt(2.0f, -3.0f);
	CHECK(on.fire);
	CHECK(on.rightX > 0.0f);
	const auto still = FriendBotPlan::AimAt(0.2f, 0.1f);
	CHECK(still.rightX == 0.0f);
	CHECK(still.rightY == 0.0f);
	CHECK(still.fire);
	CHECK(!FriendBotPlan::AimAt(std::nanf(""), 0.0f).fire);
	CHECK(FriendBotPlan::AimAt(std::nanf(""), 0.0f).rightX == 0.0f);
}

TEST("friend bot: the pitch to a target above is up (negative), below is down")
{
	CHECK(FriendBotPlan::PitchTo(100.0f, 100.0f) < -44.9f);
	CHECK(FriendBotPlan::PitchTo(-100.0f, 100.0f) > 44.9f);
	CHECK(FriendBotPlan::PitchTo(0.0f, 100.0f) == 0.0f);
	CHECK(std::isfinite(FriendBotPlan::PitchTo(50.0f, 0.0f)));
}

TEST("friend bot: off until turned on, and on it follows the host's stand-in once")
{
	FriendBotPlan::Bot bot;
	CHECK(!bot.On());
	CHECK(bot.Wait().starts_with("off"));
	CHECK(bot.Follow().starts_with("off"));
	CHECK(!bot.On());
	bot.TurnOn(0);
	bot.SetMode(FriendBotPlan::Mode::kFollow);
	const auto first = bot.Step(START, Together());
	CHECK(first.action == Action::kFollowHost);
	CHECK(first.log.starts_with("follow FF001234 on a follow package"));
	CHECK(bot.Now() == State::kFollow);
	// The same package goes on; no line.
	const auto next = bot.Step(START + 1s, Together());
	CHECK(next.action == Action::kNone);
	CHECK(next.log.empty());
	// Made again after a while (a package can end on its own), with no line.
	const auto renewed = bot.Step(START + FriendBotPlan::FOLLOW_RENEW + 1s, Together());
	CHECK(renewed.action == Action::kFollowHost);
	CHECK(renewed.log.empty());
}

TEST("friend bot: a new stand-in (the mod respawned it) gets a new package at once")
{
	auto bot = Following();
	bot.Step(START, Together());
	auto f = Together();
	f.hostActor = 0xFF005678;
	CHECK(bot.Step(START + 1s, f).action == Action::kFollowHost);
}

TEST("friend bot: travel is the default mode, and follow says it is unsafe")
{
	FriendBotPlan::Bot bot;
	CHECK(bot.Package() == FriendBotPlan::Mode::kTravel);
	bot.TurnOn(0);
	CHECK(bot.Step(START, Together()).log.starts_with("follow FF001234 on a travel package"));
	CHECK(bot.SetMode(FriendBotPlan::Mode::kFollow).find("unsafe") != std::string::npos);
	CHECK(bot.SetMode(FriendBotPlan::Mode::kTravel) == "mode travel");
}

TEST("friend bot: travel mode makes a package again as the host moves")
{
	auto bot = Following();
	bot.SetMode(FriendBotPlan::Mode::kTravel);
	auto f = Together();
	const auto first = bot.Step(START, f);
	CHECK(first.action == Action::kFollowHost);
	CHECK(first.log.find("travel package") != std::string::npos);
	f.hostAt.x += 100.0f;
	CHECK(bot.Step(START + 500ms, f).action == Action::kNone);
	f.hostAt.x += 200.0f;
	CHECK(bot.Step(START + 1s, f).action == Action::kFollowHost);
	CHECK(bot.Step(START + 1500ms, f).action == Action::kNone);
	CHECK(bot.Step(START + 1500ms + FriendBotPlan::TRAVEL_RENEW, f).action == Action::kFollowHost);
}

TEST("friend bot: a menu, a conversation, a loading screen or being down lets go, and it resumes by itself")
{
	auto bot = Following();
	bot.Step(START, Together());
	for (const auto& [set, why] : std::vector<std::pair<void (*)(FriendBotPlan::Facts&), std::string_view>>{
			 { [](FriendBotPlan::Facts& f) { f.menu = true; }, "a menu is open" },
			 { [](FriendBotPlan::Facts& f) { f.dialogue = true; }, "a conversation" },
			 { [](FriendBotPlan::Facts& f) { f.loading = true; }, "a loading screen" },
			 { [](FriendBotPlan::Facts& f) { f.down = true; }, "our player is down" },
			 { [](FriendBotPlan::Facts& f) { f.inGame = false; }, "not in a game" },
		 }) {
		auto f = Together();
		set(f);
		const auto paused = bot.Step(START + 2s, f);
		CHECK(paused.action == Action::kRelease);
		CHECK(paused.log == std::format("paused: {}", why));
		CHECK(bot.Now() == State::kPaused);
		CHECK(bot.Pause() == why);
		// Still paused: nothing more, no line.
		const auto again = bot.Step(START + 3s, f);
		CHECK(again.action == Action::kNone);
		CHECK(again.log.empty());
		const auto back = bot.Step(START + 4s, Together());
		CHECK(back.action == Action::kFollowHost);
		CHECK(bot.Now() == State::kFollow);
	}
}

TEST("friend bot: waits when told, and follows again when told")
{
	auto bot = Following();
	bot.Step(START, Together());
	bot.Wait();
	const auto wait = bot.Step(START + 1s, Together());
	CHECK(wait.action == Action::kRelease);
	CHECK(wait.log == "waiting");
	CHECK(bot.Now() == State::kWait);
	auto far = Together();
	far.hostAt = { 5000.0f, 0.0f, 0.0f };
	CHECK(bot.Step(START + 2s, far).action == Action::kNone);
	bot.Follow();
	CHECK(bot.Step(START + 3s, far).action == Action::kFollowHost);
}

TEST("friend bot: off lets go once")
{
	auto bot = Following();
	bot.Step(START, Together());
	bot.TurnOff();
	CHECK(bot.Step(START + 1s, Together()).action == Action::kRelease);
	CHECK(bot.Step(START + 2s, Together()).action == Action::kNone);
	CHECK(bot.Now() == State::kOff);
}

TEST("friend bot: a fight comes first, goes on briefly with no target, then it follows again")
{
	auto bot = Following();
	bot.Step(START, Together());
	auto f = Together();
	f.target = 0x000ABCDE;
	const auto fight = bot.Step(START + 1s, f);
	CHECK(fight.action == Action::kFight);
	CHECK(fight.log == "fight 000ABCDE");
	CHECK(bot.Now() == State::kFight);
	CHECK(bot.Step(START + 1100ms, f).log.empty());
	f.target = 0x000ABCDF;
	CHECK(bot.Step(START + 1200ms, f).log == "fight 000ABCDF");
	// Lost from sight: the fight goes on for FIGHT_GRACE, then the bot follows.
	const auto lost = bot.Step(START + 2s, Together());
	CHECK(lost.action == Action::kFight);
	const auto after = bot.Step(START + 1200ms + FriendBotPlan::FIGHT_GRACE + 100ms, Together());
	CHECK(after.action == Action::kFollowHost);
	CHECK(bot.Now() == State::kFollow);
}

TEST("friend bot: the host went through a door: it asks for the door, walks to it, uses it, and follows on the far side")
{
	auto bot = Following();
	bot.Step(START, Together());
	// The host's stand-in was last at (500, 0) in the hall; now their state says outside.
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	const auto ask = bot.Step(START + 1s, gone);
	CHECK(ask.action == Action::kPickDoor);
	CHECK(ask.log == "paused: looking for the load door the host took");
	CHECK(bot.LastSeen().x == 500.0f);
	// Not asked again at once.
	CHECK(bot.Step(START + 2s, gone).action == Action::kNone);
	// The glue found it.
	gone.door = FriendBotPlan::Door{ 0x00DD0001, { 600.0f, 0.0f, 0.0f }, OUTSIDE };
	const auto go = bot.Step(START + 3s, gone);
	CHECK(go.action == Action::kTravelToDoor);
	CHECK(go.log.starts_with("door 00DD0001 to where the host is"));
	CHECK(bot.Now() == State::kDoor);
	gone.door.reset();
	CHECK(bot.Step(START + 4s, gone).action == Action::kNone);
	// At the door: let go and activate it.
	gone.us = { 520.0f, 0.0f, 0.0f };
	const auto use = bot.Step(START + 5s, gone);
	CHECK(use.action == Action::kUseDoor);
	CHECK(use.log == "activate door 00DD0001 (try 1 of 3)");
	// The loading screen: paused, the door kept.
	auto loading = gone;
	loading.loading = true;
	CHECK(bot.Step(START + 6s, loading).action == Action::kRelease);
	REQUIRE(bot.DoorTaken().has_value());
	// Outside with the host: following again, the door forgotten.
	auto outside = Together();
	outside.ourPlace = OUTSIDE;
	outside.hostPlace = OUTSIDE;
	outside.hostActor = 0xFF009999;
	CHECK(bot.Step(START + 12s, outside).action == Action::kFollowHost);
	CHECK(!bot.DoorTaken().has_value());
}

TEST("friend bot: a door that does not take it through is tried three times, then it stops and says so")
{
	auto bot = Following();
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	gone.us = { 590.0f, 0.0f, 0.0f };
	gone.door = FriendBotPlan::Door{ 0x00DD0002, { 600.0f, 0.0f, 0.0f }, OUTSIDE };
	CHECK(bot.Step(START + 1s, gone).action == Action::kTravelToDoor);
	gone.door.reset();
	auto t = START + 2s;
	for (int i = 1; i <= FriendBotPlan::DOOR_TRIES; ++i) {
		CHECK(bot.Step(t, gone).action == Action::kUseDoor);
		CHECK(bot.Step(t + 1s, gone).action == Action::kNone);
		t += FriendBotPlan::DOOR_RETRY;
	}
	const auto stop = bot.Step(t, gone);
	CHECK(stop.action == Action::kRelease);
	CHECK(stop.log == "paused: door 00DD0002 did not take us through after 3 tries");
	CHECK(bot.Now() == State::kPaused);
}

TEST("friend bot: the host somewhere it never saw them: a load door here that leads where they are, else a pause")
{
	auto bot = Following();
	auto f = Together();
	f.hostPlace = OUTSIDE;
	f.hostHere = false;
	f.us = { 40.0f, 30.0f, 0.0f };
	// No door they took to look for: the glue is asked for one of ours that leads where they are, from where we stand.
	const auto d = bot.Step(START, f);
	CHECK(d.action == Action::kPickDoor);
	CHECK(d.log == "paused: looking for a load door here that leads where the host is");
	CHECK(bot.Search().exactOnly);
	CHECK(bot.Search().from.x == 40.0f);
	CHECK(bot.Search().from.y == 30.0f);
	CHECK(bot.Step(START + 1s, f).action == Action::kNone);
	// None found by the grace: a pause that says so, once, asked again every few seconds.
	const auto none = bot.Step(START + FriendBotPlan::NO_DOOR_GRACE, f);
	CHECK(none.action == Action::kRelease);
	CHECK(none.log == "paused: the host is elsewhere, was never seen here, and no load door here leads where they are");
	CHECK(bot.Step(START + FriendBotPlan::NO_DOOR_GRACE + 1s, f).log.empty());
	const auto again = bot.Step(START + FriendBotPlan::DOOR_RETRY, f);
	CHECK(again.action == Action::kPickDoor);
	CHECK(again.log.empty());
	// One found: walked to, as a door the host took.
	f.door = FriendBotPlan::Door{ 0xDD0007, { 300.0f, 0.0f, 0.0f }, OUTSIDE };
	const auto go = bot.Step(START + FriendBotPlan::DOOR_RETRY + 1s, f);
	CHECK(go.action == Action::kTravelToDoor);
	CHECK(bot.Now() == State::kDoor);
	CHECK(bot.DoorTaken()->ref == 0xDD0007u);
}

TEST("friend bot: seen here, the door search is near where the host was last seen, with its fallback")
{
	auto bot = Following();
	auto here = Together();
	here.hostAt = { 900.0f, 100.0f, 0.0f };
	bot.Step(START, here);
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	CHECK(bot.Step(START + 1s, gone).action == Action::kPickDoor);
	CHECK(!bot.Search().exactOnly);
	CHECK(bot.Search().from.x == 900.0f);
}

TEST("friend bot: a door search from our own spot takes only a door that leads where the host is")
{
	const FriendBotPlan::Place elsewhere{ 0x00AA0001, 0 };
	const std::vector<FriendBotPlan::Door> doors{ { 0x11, { 10.0f, 0.0f, 0.0f }, elsewhere }, { 0x12, { 900.0f, 0.0f, 0.0f }, OUTSIDE },
		{ 0x13, { 400.0f, 0.0f, 0.0f }, OUTSIDE } };
	CHECK(doors[*FriendBotPlan::PickDoor(doors, OUTSIDE, { 0.0f, 0.0f, 0.0f }, true)].ref == 0x13);
	// None leads there: none, though one stands right beside us (no fallback).
	const FriendBotPlan::Place nowhere{ 0x00BB0001, 0 };
	CHECK(!FriendBotPlan::PickDoor(doors, nowhere, { 0.0f, 0.0f, 0.0f }, true).has_value());
	CHECK(FriendBotPlan::PickDoor(doors, nowhere, { 0.0f, 0.0f, 0.0f }).has_value());
}

TEST("friend bot: no door found: asked again every few seconds, with one line")
{
	auto bot = Following();
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	CHECK(bot.Step(START + 1s, gone).action == Action::kPickDoor);
	CHECK(bot.Step(START + 2s, gone).action == Action::kNone);
	const auto again = bot.Step(START + 1s + FriendBotPlan::DOOR_RETRY, gone);
	CHECK(again.action == Action::kPickDoor);
	CHECK(again.log.empty());
}

TEST("friend bot: no stand-in yet in the same place: paused until it comes")
{
	auto bot = Following();
	auto f = Together();
	f.hostHere = false;
	const auto d = bot.Step(START, f);
	CHECK(d.action == Action::kRelease);
	CHECK(d.log == "paused: the host's stand-in is not here");
	CHECK(bot.Step(START + 1s, Together()).action == Action::kFollowHost);
	auto none = Together();
	none.hostKnown = false;
	none.hostHere = false;
	CHECK(bot.Step(START + 2s, none).log == "paused: no host in the session");
}

TEST("friend bot: after a save let go of the package, the next frame makes another")
{
	auto bot = Following();
	bot.Step(START, Together());
	CHECK(bot.Step(START + 1s, Together()).action == Action::kNone);
	bot.Renew();
	CHECK(bot.Step(START + 2s, Together()).action == Action::kFollowHost);
}

TEST("friend bot: a reference our package names lets go of the player before it goes")
{
	constexpr std::uint32_t STAND_IN = 0xFF000F81;
	constexpr std::uint32_t DOOR = 0x000022CB;
	CHECK(FriendBotPlan::LetGoBefore(true, STAND_IN, STAND_IN, STAND_IN));    // a follow package's target and place
	CHECK(FriendBotPlan::LetGoBefore(true, 0, DOOR, DOOR));                   // a travel package's door
	CHECK(!FriendBotPlan::LetGoBefore(true, STAND_IN, STAND_IN, 0xFF000F99)); // someone else's stand-in
	CHECK(!FriendBotPlan::LetGoBefore(false, STAND_IN, STAND_IN, STAND_IN));  // not driving: nothing to let go of
	CHECK(!FriendBotPlan::LetGoBefore(true, 0, 0, 0));
}

TEST("friend bot: a travel package that ends short of the door uses it from there, once it has stopped near it")
{
	auto bot = Following();
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	gone.us = { 400.0f, 0.0f, 0.0f };
	gone.door = FriendBotPlan::Door{ 0x00DD0003, { 600.0f, 0.0f, 0.0f }, OUTSIDE };
	CHECK(bot.Step(START + 1s, gone).action == Action::kTravelToDoor);
	gone.door.reset();
	// Still on its way (it moved): no use yet.
	CHECK(bot.Step(START + 2s, gone).action == Action::kNone);
	gone.us.x = 432.0f;  // 168 units short of the door, as at Valentine's office
	CHECK(bot.Step(START + 4s, gone).action == Action::kNone);
	gone.us.x = 436.0f;  // less than DOOR_STALL_MOVE since the last move
	CHECK(bot.Step(START + 6s, gone).action == Action::kNone);
	const auto use = bot.Step(START + 4s + FriendBotPlan::DOOR_STALL, gone);
	CHECK(use.action == Action::kUseDoor);
	CHECK(use.log == "activate door 00DD0003 (try 1 of 3)");
}

TEST("friend bot: stopped far from the door, it keeps travelling instead")
{
	auto bot = Following();
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	gone.us = { -400.0f, 0.0f, 0.0f };
	gone.door = FriendBotPlan::Door{ 0x00DD0004, { 600.0f, 0.0f, 0.0f }, OUTSIDE };
	CHECK(bot.Step(START + 1s, gone).action == Action::kTravelToDoor);
	gone.door.reset();
	for (auto t = START + 2s; t < START + 1s + FriendBotPlan::FOLLOW_RENEW; t += 1s) {
		CHECK(bot.Step(t, gone).action == Action::kNone);
	}
	CHECK(bot.Step(START + 1s + FriendBotPlan::FOLLOW_RENEW, gone).action == Action::kTravelToDoor);
}

TEST("friend bot: a locked door, or one given up on here, is never picked")
{
	std::vector<FriendBotPlan::Door> doors{ { 0x11, { 100.0f, 0.0f, 0.0f }, OUTSIDE, true }, { 0x12, { 700.0f, 0.0f, 0.0f }, OUTSIDE },
		{ 0x13, { 800.0f, 0.0f, 0.0f }, CELLAR } };
	CHECK(doors[*FriendBotPlan::PickDoor(doors, OUTSIDE, { 0.0f, 0.0f, 0.0f })].ref == 0x12);
	CHECK(doors[*FriendBotPlan::PickDoor(doors, OUTSIDE, { 0.0f, 0.0f, 0.0f }, true)].ref == 0x12);
	// 0x12 given up on: the exact search has none; the fallback takes the next door near the spot, never the locked one.
	const std::vector<std::uint32_t> skip{ 0x12 };
	CHECK(!FriendBotPlan::PickDoor(doors, OUTSIDE, { 0.0f, 0.0f, 0.0f }, true, skip).has_value());
	CHECK(doors[*FriendBotPlan::PickDoor(doors, OUTSIDE, { 0.0f, 0.0f, 0.0f }, false, skip)].ref == 0x13);
	// The key in our pockets: not locked to us.
	doors[0].locked = false;
	CHECK(doors[*FriendBotPlan::PickDoor(doors, OUTSIDE, { 0.0f, 0.0f, 0.0f }, true, skip)].ref == 0x11);
}

TEST("friend bot: a door it gets no nearer to is given up on, and another looked for")
{
	auto bot = Following();
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	gone.us = { -2000.0f, 0.0f, 0.0f };
	const FriendBotPlan::Door far{ 0x00DD0005, { 600.0f, 0.0f, 0.0f }, OUTSIDE };
	gone.door = far;
	CHECK(bot.Step(START + 1s, gone).action == Action::kTravelToDoor);
	gone.door.reset();
	// Coming nearer starts the clock over.
	gone.us.x = -1900.0f;
	CHECK(bot.Step(START + 20s, gone).action != Action::kRelease);
	CHECK(bot.Step(START + 20s + FriendBotPlan::DOOR_NO_PROGRESS - 1s, gone).action != Action::kRelease);
	CHECK(bot.Now() == State::kDoor);
	// No nearer for DOOR_NO_PROGRESS (no path there): given up on, never re-issued forever.
	const auto t = START + 20s + FriendBotPlan::DOOR_NO_PROGRESS;
	const auto quit = bot.Step(t, gone);
	CHECK(quit.action == Action::kRelease);
	CHECK(quit.log == "paused: door 00DD0005 could not be reached (30 s without getting nearer): looking for another");
	CHECK(!bot.DoorTaken().has_value());
	// The next frame asks for another door, the one given up on left out; offered again (a stale answer), it is not taken.
	const auto ask = bot.Step(t + 1s, gone);
	CHECK(ask.action == Action::kPickDoor);
	CHECK(ask.log == "paused: looking for the load door the host took (1 given up on here)");
	CHECK(bot.Search().skip == std::vector<std::uint32_t>{ 0x00DD0005 });
	gone.door = far;
	CHECK(bot.Step(t + 2s, gone).action != Action::kTravelToDoor);
	// Another door: taken.
	gone.door = FriendBotPlan::Door{ 0x00DD0006, { -2100.0f, 0.0f, 0.0f }, OUTSIDE };
	CHECK(bot.Step(t + 3s, gone).action == Action::kTravelToDoor);
	CHECK(bot.DoorTaken()->ref == 0x00DD0006u);
	// In another place, the doors given up on are another place's.
	auto cellar = gone;
	cellar.ourPlace = CELLAR;
	cellar.door.reset();
	bot.Step(t + 4s, cellar);
	CHECK(bot.Search().skip.empty());
}

TEST("friend bot: a long fight on the way to a door is no failure to reach it: the clock starts over after")
{
	auto bot = Following();
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	gone.us = { -2000.0f, 0.0f, 0.0f };
	gone.door = FriendBotPlan::Door{ 0x00DD000A, { 600.0f, 0.0f, 0.0f }, OUTSIDE };
	CHECK(bot.Step(START + 1s, gone).action == Action::kTravelToDoor);
	gone.door.reset();
	// A 40 s fight between door frames, standing its ground.
	auto fight = gone;
	fight.target = 0x000ABCDE;
	for (auto t = START + 2s; t <= START + 42s; t += 1s) {
		CHECK(bot.Step(t, fight).action == Action::kFight);
	}
	// Back on the way: the package made again, not the door given up on.
	const auto back = START + 42s + FriendBotPlan::FIGHT_GRACE;
	CHECK(bot.Step(back, gone).action == Action::kTravelToDoor);
	CHECK(bot.DoorTaken().has_value());
	CHECK(bot.Step(back + FriendBotPlan::DOOR_NO_PROGRESS - 1s, gone).action != Action::kRelease);
	CHECK(bot.DoorTaken().has_value());
	// Still no nearer a whole DOOR_NO_PROGRESS after it came back: given up on then.
	CHECK(bot.Step(back + FriendBotPlan::DOOR_NO_PROGRESS, gone).log.starts_with("paused: door 00DD000A could not be reached"));
}

TEST("friend bot: a door that did not take it through is not picked again here")
{
	auto bot = Following();
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	gone.us = { 590.0f, 0.0f, 0.0f };
	const FriendBotPlan::Door stuckDoor{ 0x00DD0008, { 600.0f, 0.0f, 0.0f }, OUTSIDE };
	gone.door = stuckDoor;
	CHECK(bot.Step(START + 1s, gone).action == Action::kTravelToDoor);
	gone.door.reset();
	auto t = START + 2s;
	for (int i = 1; i <= FriendBotPlan::DOOR_TRIES; ++i) {
		CHECK(bot.Step(t, gone).action == Action::kUseDoor);
		t += FriendBotPlan::DOOR_RETRY;
	}
	CHECK(bot.Step(t, gone).log == "paused: door 00DD0008 did not take us through after 3 tries");
	CHECK(bot.Step(t + 1s, gone).action == Action::kPickDoor);
	CHECK(bot.Search().skip == std::vector<std::uint32_t>{ 0x00DD0008 });
	gone.door = stuckDoor;
	CHECK(bot.Step(t + 2s, gone).action != Action::kTravelToDoor);
	CHECK(!bot.DoorTaken().has_value());
	// A locked door offered: not taken either.
	gone.door = FriendBotPlan::Door{ 0x00DD0009, { 650.0f, 0.0f, 0.0f }, OUTSIDE, true };
	CHECK(bot.Step(t + 3s, gone).action != Action::kTravelToDoor);
}

TEST("friend bot: a let-go the engine asked for (a save, the Pip-Boy key) pauses it, then it drives again by itself")
{
	auto bot = Following();
	CHECK(bot.Step(START, Together()).action == Action::kFollowHost);
	bot.LetGoFor(START + 1s, FriendBotPlan::LET_GO_HOLD, "a save is asked for");
	const auto held = bot.Step(START + 1s, Together());
	CHECK(held.action == Action::kRelease);
	CHECK(held.log == "paused: a save is asked for");
	CHECK(bot.Now() == State::kPaused);
	CHECK(bot.Pause() == "a save is asked for");
	// Held: nothing more, and no package, until the hold has passed.
	CHECK(bot.Step(START + 2s, Together()).action == Action::kNone);
	const auto back = bot.Step(START + 1s + FriendBotPlan::LET_GO_HOLD, Together());
	CHECK(back.action == Action::kFollowHost);
	CHECK(bot.Now() == State::kFollow);
	CHECK(bot.On());
}

TEST("friend bot: another let-go only lengthens the hold, and a menu after it still pauses it")
{
	auto bot = Following();
	bot.Step(START, Together());
	bot.LetGoFor(START + 1s, 2s, "the Pip-Boy key");
	bot.LetGoFor(START + 2s, 2s, "a save is asked for");
	bot.LetGoFor(START + 2s, 1s, "a save is asked for");  // shorter: the hold stays as it was
	bot.Step(START + 2s, Together());
	CHECK(bot.Step(START + 3s + 500ms, Together()).action == Action::kNone);
	auto menu = Together();
	menu.menu = true;
	const auto under = bot.Step(START + 4s, menu);
	CHECK(bot.Now() == State::kPaused);
	CHECK(bot.Pause() == "a menu is open");
	CHECK(under.log == "paused: a menu is open");
	CHECK(bot.Step(START + 5s, Together()).action == Action::kFollowHost);
}

TEST("friend bot: a save while it waits, or off, changes nothing it was told")
{
	auto bot = Following();
	bot.Wait();
	bot.Step(START, Together());
	bot.LetGoFor(START, FriendBotPlan::LET_GO_HOLD, "a save is asked for");
	bot.Step(START + 1s, Together());
	const auto after = bot.Step(START + 5s, Together());
	CHECK(bot.Now() == State::kWait);
	CHECK(after.action == Action::kRelease);
	CHECK(bot.Wanted() == State::kWait);

	FriendBotPlan::Bot off;
	off.LetGoFor(START, FriendBotPlan::LET_GO_HOLD, "a save is asked for");
	CHECK(off.Step(START + 5s, Together()).action == Action::kNone);
	CHECK(off.Now() == State::kOff);
}

TEST("friend bot: follow clears a hold at once")
{
	auto bot = Following();
	bot.Step(START, Together());
	bot.LetGoFor(START + 1s, 10s, "a save is asked for");
	bot.Step(START + 1s, Together());
	bot.Follow();
	CHECK(bot.Step(START + 2s, Together()).action == Action::kFollowHost);
}

TEST("friend bot: a key of the game's pressed by the person playing takes over until follow")
{
	auto bot = Following();
	CHECK(bot.WatchesKeys());
	bot.Step(START, Together());
	const auto line = bot.TakeOver("Forward, key 0x57");
	CHECK(line == "the player took over (Forward, key 0x57): waiting until friendbot follow");
	CHECK(bot.Takeovers() == 1);
	CHECK(!bot.WatchesKeys());
	const auto step = bot.Step(START + 1s, Together());
	CHECK(step.action == Action::kRelease);
	CHECK(bot.Now() == State::kWait);
	// Waiting: no package however far the host goes, and a second key changes nothing.
	auto far = Together();
	far.hostAt = { 3000.0f, 0.0f, 0.0f };
	CHECK(bot.Step(START + 20s, far).action == Action::kNone);
	CHECK(bot.TakeOver("Jump, key 0x20").empty());
	CHECK(bot.Takeovers() == 1);
	bot.Follow();
	CHECK(bot.WatchesKeys());
	CHECK(bot.Step(START + 21s, far).action == Action::kFollowHost);
}

TEST("friend bot: a take-over ends a let-go's hold and does nothing when off")
{
	auto bot = Following();
	bot.Step(START, Together());
	bot.LetGoFor(START, 10s, "a save is asked for");
	CHECK(!bot.TakeOver("Activate, key 0x45").empty());
	bot.Follow();
	CHECK(bot.Step(START + 1s, Together()).action == Action::kFollowHost);

	FriendBotPlan::Bot off;
	CHECK(off.TakeOver("Forward, key 0x57").empty());
	CHECK(!off.WatchesKeys());
	CHECK(off.Takeovers() == 0);
}

namespace
{
	using FriendBotPlan::KeyDevice;

	// The game's own control map in play (Fallout4.exe 1.11.240's ControlMap.txt, its main gameplay context): each user
	// event's keyboard key (a virtual key), mouse button and groups, as the game loads them; 0xFF is no key.
	struct GameBinding
	{
		const char*   name;
		std::int32_t  key;
		std::int32_t  mouse;
		std::uint32_t groups;
	};
	constexpr GameBinding GAME_MAIN_GAMEPLAY[] = {
		{ "Forward", 0x57, 0xff, 0x1 }, { "Back", 0x53, 0xff, 0x1 }, { "StrafeLeft", 0x41, 0xff, 0x1 }, { "StrafeRight", 0x44, 0xff, 0x1 },
		{ "Move", 0xff, 0xff, 0x1 }, { "Look", 0xff, 0xa00, 0x2 }, { "PrimaryAttack", 0xff, 0x0, 0x40 }, { "SecondaryAttack", 0xff, 0x1, 0x40 },
		{ "Melee", 0xa4, 0xff, 0x40 }, { "Activate", 0x45, 0xff, 0x04 }, { "ReadyWeapon", 0x52, 0xff, 0x40 }, { "Pipboy", 0x09, 0xff, 0x108 },
		{ "TogglePOV", 0x56, 0x2, 0x20 }, { "ZoomIn", 0xff, 0x800, 0x220 }, { "ZoomOut", 0xff, 0x900, 0x220 }, { "Jump", 0x20, 0xff, 0x401 },
		{ "Sprint", 0xa0, 0xff, 0x1 }, { "VATS", 0x51, 0xff, 0x40 }, { "Sneak", 0xa2, 0xff, 0x81 }, { "Run", 0x43, 0xff, 0x1 },
		{ "ToggleAlwaysRun", 0x14, 0xff, 0x1 }, { "AutoMove", 0x58, 0xff, 0x1 }, { "Quickkeys", 0x46, 0xff, 0x8 }, { "QuickkeyUp", 0xff, 0xff, 0x8 },
		{ "Quickkey1", 0x31, 0xff, 0x8 }, { "Quickkey2", 0x32, 0xff, 0x8 }, { "Quickkey3", 0x33, 0xff, 0x8 }, { "Quickkey4", 0x34, 0xff, 0x8 },
		{ "Quickkey5", 0x35, 0xff, 0x8 }, { "Quickkey6", 0x36, 0xff, 0x8 }, { "Quickkey7", 0x37, 0xff, 0x8 }, { "Quickkey8", 0x38, 0xff, 0x8 },
		{ "Quickkey9", 0x39, 0xff, 0x8 }, { "Quickkey10", 0x30, 0xff, 0x8 }, { "Quickkey11", 0xbd, 0xff, 0x8 }, { "Quickkey12", 0xbb, 0xff, 0x8 },
		{ "Quicksave", 0x74, 0xff, 0x0 }, { "Quickload", 0x78, 0xff, 0x0 }, { "Pause", 0x1b, 0xff, 0x8 }, { "Screenshot", 0x2c, 0xff, 0x10 },
		{ "Console", 0xc0, 0xff, 0x10 }, { "ConsoleToggles", 0x2d, 0xff, 0x10 }, { "CameraPath", 0x7b, 0xff, 0x0 }, { "QuickStats", 0x4b, 0xff, 0x108 },
		{ "QuickInventory", 0x49, 0xff, 0x108 }, { "QuickData", 0x4a, 0xff, 0x108 }, { "QuickMap", 0x4d, 0xff, 0x108 }, { "QuickRadio", 0x4f, 0xff, 0x108 },
	};

	std::vector<FriendBotPlan::Binding> GameBindings()
	{
		std::vector<FriendBotPlan::Binding> out;
		for (const auto& b : GAME_MAIN_GAMEPLAY) {
			out.push_back({ b.name, KeyDevice::kKeyboard, b.key, b.groups });
		}
		for (const auto& b : GAME_MAIN_GAMEPLAY) {
			out.push_back({ b.name, KeyDevice::kMouse, b.mouse, b.groups });
		}
		return out;
	}

	std::string WatchedAs(const std::vector<FriendBotPlan::WatchedKey>& a_watched, std::uint32_t a_key)
	{
		const auto it = std::ranges::find(a_watched, a_key, &FriendBotPlan::WatchedKey::key);
		return it != a_watched.end() ? it->userEvent : std::string{};
	}
}

TEST("friend bot: which of the game's keys take over")
{
	for (const auto event : { "Forward", "Back", "StrafeLeft", "StrafeRight", "Activate", "Jump", "Sneak", "Sprint", "Run", "ToggleAlwaysRun", "AutoMove",
			 "ReadyWeapon", "PrimaryAttack", "SecondaryAttack", "Melee", "VATS", "TogglePOV" }) {
		CHECK(FriendBotPlan::TakesOver(event));
	}
	// Every key whose job is a save, a load, a menu or the console: by name, with or without its groups.
	for (const auto event : { "Quicksave", "Quickload", "Pipboy", "Pause", "Journal", "Console", "ConsoleToggles", "Screenshot", "CameraPath", "Wait",
			 "Quickkeys", "QuickStats", "QuickInventory", "QuickData", "QuickMap", "QuickRadio" }) {
		CHECK(!FriendBotPlan::TakesOver(event));
	}
	// By group: a menu's or the console's key, whatever its name (a hotkey, one a mod adds).
	CHECK(!FriendBotPlan::TakesOver("Quickkey1", FriendBotPlan::GROUP_MENU));
	CHECK(!FriendBotPlan::TakesOver("SomeModsMenu", FriendBotPlan::GROUP_MENU | 0x100));
	CHECK(!FriendBotPlan::TakesOver("SomeModsConsole", FriendBotPlan::GROUP_CONSOLE));
	CHECK(FriendBotPlan::TakesOver("SomeModsMove", 0x1));
	CHECK(!FriendBotPlan::TakesOver(""));
	// Every event of the game's own map in play, each with its own groups.
	for (const auto& b : GAME_MAIN_GAMEPLAY) {
		const std::string_view name = b.name;
		const bool menuOrSave = (b.groups & 0x18) != 0 || name.starts_with("Quick") || name == "Pipboy" || name == "CameraPath";
		CHECK(FriendBotPlan::TakesOver(name, b.groups) == !menuOrSave);
	}
}

TEST("friend bot: the control map's codes as the keys watched")
{
	// The keyboard's codes are virtual keys already: F9 is 0x78 and C (Run) 0x43, never read as scan codes.
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kKeyboard, 0x78) == 0x78u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kKeyboard, 0x43) == 0x43u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kKeyboard, 0x57) == 0x57u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kKeyboard, 0xa0) == 0xa0u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kKeyboard, 0xff) == 0u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kKeyboard, 0) == 0u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kKeyboard, -1) == 0u);
	// The mouse's buttons: left, right, middle and the side ones; its wheel and movement are no key.
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kMouse, 0) == 0x01u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kMouse, 1) == 0x02u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kMouse, 2) == 0x04u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kMouse, 3) == 0x05u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kMouse, 4) == 0x06u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kMouse, 0x800) == 0u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kMouse, 0xa00) == 0u);
	CHECK(FriendBotPlan::WatchKey(KeyDevice::kMouse, 0xff) == 0u);
}

TEST("friend bot: the keys watched in the game's own control map")
{
	const auto watched = FriendBotPlan::KeysToWatch(GameBindings());
	// Each named as its own event (the rig saw F9 take over as "Run": C read as a scan code is F9).
	CHECK(WatchedAs(watched, 0x57) == "Forward");
	CHECK(WatchedAs(watched, 0x45) == "Activate");
	CHECK(WatchedAs(watched, 0x43) == "Run");
	CHECK(WatchedAs(watched, 0x20) == "Jump");
	CHECK(WatchedAs(watched, 0x56) == "TogglePOV");
	CHECK(WatchedAs(watched, 0x01) == "PrimaryAttack");
	CHECK(WatchedAs(watched, 0x02) == "SecondaryAttack");
	CHECK(WatchedAs(watched, 0x04) == "TogglePOV");
	// No key of a save, a load, a menu or the console is watched.
	for (const auto& b : GAME_MAIN_GAMEPLAY) {
		if (!FriendBotPlan::TakesOver(b.name, b.groups)) {
			for (const auto key : { FriendBotPlan::WatchKey(KeyDevice::kKeyboard, b.key), FriendBotPlan::WatchKey(KeyDevice::kMouse, b.mouse) }) {
				CHECK(key == 0 || WatchedAs(watched, key).empty());
			}
		}
	}
	for (const auto key : { 0x74u, 0x78u, 0x09u, 0x1Bu, 0xC0u, 0x2Cu, 0x2Du, 0x7Bu, 0x46u, 0x31u, 0x30u, 0x4Bu, 0x49u, 0x4Au, 0x4Du, 0x4Fu }) {
		CHECK(WatchedAs(watched, key).empty());
	}
	// One entry a key.
	for (const auto& w : watched) {
		CHECK(std::ranges::count(watched, w.key, &FriendBotPlan::WatchedKey::key) == 1);
	}
}

TEST("friend bot: a key a save, a load or a menu has as well is never watched")
{
	using FriendBotPlan::Binding;
	// Rebound: quick load on W as well as Forward, the Pip-Boy on E as well as Activate, favourites on the left button as
	// well as the attack: none of them takes over; Jump does; an event with no name is no key.
	const std::vector<Binding> rebound{
		{ "Forward", KeyDevice::kKeyboard, 0x57, 0x1 },
		{ "Quickload", KeyDevice::kKeyboard, 0x57, 0x0 },
		{ "Activate", KeyDevice::kKeyboard, 0x45, 0x4 },
		{ "Pipboy", KeyDevice::kKeyboard, 0x45, 0x108 },
		{ "Jump", KeyDevice::kKeyboard, 0x20, 0x401 },
		{ "PrimaryAttack", KeyDevice::kMouse, 0, 0x40 },
		{ "Quickkeys", KeyDevice::kMouse, 0, 0x8 },
		{ "", KeyDevice::kKeyboard, 0x41, 0x1 },
	};
	const auto watched = FriendBotPlan::KeysToWatch(rebound);
	CHECK(watched.size() == 1u);
	CHECK(WatchedAs(watched, 0x20) == "Jump");
	CHECK(FriendBotPlan::KeysToWatch({}).empty());
}

TEST("friend bot: the engine's question, on the main thread and off it")
{
	using FriendBotPlan::Ask;
	CHECK(FriendBotPlan::EngineAsks(false, true) == Ask::kEngineAnswers);
	CHECK(FriendBotPlan::EngineAsks(false, false) == Ask::kEngineAnswers);
	CHECK(FriendBotPlan::EngineAsks(true, true) == Ask::kLetGoNow);
	CHECK(FriendBotPlan::EngineAsks(true, false) == Ask::kNotDrivenLater);
	CHECK(FriendBotPlan::AskedWhy(0).empty());
	CHECK(FriendBotPlan::AskedWhy(FriendBotPlan::ASKED_SAVE) == "a save is asked for");
	CHECK(FriendBotPlan::AskedWhy(FriendBotPlan::ASKED_PIPBOY) == "the Pip-Boy key");
	CHECK(FriendBotPlan::AskedWhy(FriendBotPlan::ASKED_SAVE | FriendBotPlan::ASKED_PIPBOY) == "a save is asked for");
}

TEST("friend bot: a let-go asked off the main thread holds it as one asked on it")
{
	// The frame after the off-thread ask: the glue lets go and holds (LetGoFor), as the main thread's ask does.
	auto bot = Following();
	CHECK(bot.Step(START, Together()).action == Action::kFollowHost);
	bot.LetGoFor(START + 1s, FriendBotPlan::LET_GO_HOLD, FriendBotPlan::AskedWhy(FriendBotPlan::ASKED_PIPBOY));
	const auto held = bot.Step(START + 1s, Together());
	CHECK(held.action == Action::kRelease);
	CHECK(held.log == "paused: the Pip-Boy key");
	// The Pip-Boy opens under the hold: held still; open past the hold, paused for the menu; shut, it drives again.
	auto menu = Together();
	menu.menu = true;
	CHECK(bot.Step(START + 2s, menu).action == Action::kNone);
	CHECK(bot.Pause() == "the Pip-Boy key");
	bot.Step(START + 1s + FriendBotPlan::LET_GO_HOLD, menu);
	CHECK(bot.Now() == State::kPaused);
	CHECK(bot.Pause() == "a menu is open");
	CHECK(bot.Step(START + 2s + FriendBotPlan::LET_GO_HOLD, Together()).action == Action::kFollowHost);
}

TEST("friend bot: a key counts once seen up while watched, once per press")
{
	using Key = FriendBotPlan::KeyEdges::Key;
	FriendBotPlan::KeyEdges edges;
	// Held as the watch began (the Enter that shut the console): nothing until it is let go and pressed again.
	CHECK(!edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, false } }));
	CHECK(!edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, false } }));
	CHECK(!edges.Poll({ Key{ 0x0D, false }, Key{ 0x57, false } }));
	CHECK(edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, false } }) == 0x0Du);
	// Still held: not again.
	CHECK(!edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, false } }));
	CHECK(edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, true } }) == 0x57u);
	// Two at once: the first in the list, the other on the next poll.
	CHECK(!edges.Poll({ Key{ 0x0D, false }, Key{ 0x57, false } }));
	CHECK(edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, true } }) == 0x0Du);
	CHECK(edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, true } }) == 0x57u);
	CHECK(!edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, true } }));
	// Not watched for a while (a menu): a key pressed meanwhile and still held does not count.
	edges.Reset();
	CHECK(!edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, false } }));
	CHECK(!edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, false } }));
	CHECK(edges.Poll({ Key{ 0x0D, true }, Key{ 0x57, true } }) == 0x57u);
}
