// Our player's way into a crafting bench, watched from the E to its menu, and what ended it when no menu came
// (game/BenchEnter.h, GitHub #816).
#include "Test.h"

#include "game/BenchEnter.h"
#include "game/CatchUpMenus.h"

#include <chrono>
#include <optional>

namespace
{
	using namespace std::chrono_literals;
	using BenchEnter::End;
	using BenchEnter::Report;
	using BenchEnter::Sample;
	using BenchEnter::Watch;
	using Clock = BenchEnter::Clock;

	const Clock::time_point T0 = Clock::time_point{} + 1h;
	constexpr std::uint32_t BENCH = 0xFF001234;
	constexpr std::uint32_t SETTLER = 0x0001A4D7;

	Sample At(std::int32_t a_state, bool a_menu = false)
	{
		Sample sample;
		sample.sitState = a_state;
		sample.menuOpen = a_menu;
		return sample;
	}

	// Looks every 100 ms from a_from up to a_to with the same sample: the report, if the watch ended.
	std::optional<Report> Hold(Watch& a_watch, const Sample& a_sample, Clock::time_point a_from, Clock::time_point a_to)
	{
		for (auto t = a_from; t <= a_to; t += 100ms) {
			if (auto report = a_watch.Look(a_sample, t)) {
				return report;
			}
		}
		return std::nullopt;
	}
}

TEST("bench enter: the sit states on the way in or in are 1 to 3 and 5 to 7")
{
	CHECK(!BenchEnter::GettingIn(0));
	CHECK(BenchEnter::GettingIn(1));
	CHECK(BenchEnter::GettingIn(2));
	CHECK(BenchEnter::GettingIn(3));
	CHECK(!BenchEnter::GettingIn(4));  // getting up
	CHECK(BenchEnter::GettingIn(5));
	CHECK(BenchEnter::GettingIn(7));
	CHECK(!BenchEnter::GettingIn(8));
}

TEST("bench enter: an E that walks in and opens the menu ends as opened, timed from the E to the menu")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	CHECK(watch.Watching());
	CHECK(watch.Bench() == BENCH);
	CHECK(!Hold(watch, At(0), T0, T0 + 1s));        // the walk to the marker
	CHECK(!Hold(watch, At(1), T0 + 1100ms, T0 + 2s));
	CHECK(!watch.Look(At(2, true), T0 + 2500ms));     // the idle starts, the menu opens
	const auto report = Hold(watch, At(3, true), T0 + 2600ms, T0 + 6s);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kOpened);
	CHECK(report->took == 2500ms);
	CHECK(report->states == "0 1 2 3");
	CHECK(!BenchEnter::Failed(report->end));
	CHECK(!watch.Watching());
}

TEST("bench enter: a menu the player closes after it stayed is opened, not closed at once")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	CHECK(!watch.Look(At(2, true), T0 + 1s));
	CHECK(!watch.Look(At(3, true), T0 + 2s));
	const auto report = watch.Look(At(4, false), T0 + 3500ms);  // Tab after 2.5 s
	REQUIRE(report.has_value());
	CHECK(report->end == End::kOpened);
	CHECK(report->took == 1s);
}

TEST("bench enter: a menu the plugin closed within QUICK_CLOSE says so")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	auto open = At(3, true);
	open.closedByUs = 4;
	CHECK(!watch.Look(open, T0 + 2s));
	auto gone = At(4, false);
	gone.closedByUs = 5;  // the catch-up guard hid it
	const auto report = watch.Look(gone, T0 + 2600ms);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kClosedByUs);
	CHECK(BenchEnter::Failed(report->end));
}

TEST("bench enter: a menu that went at once with nothing of the plugin's counted is closed quickly")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	auto open = At(3, true);
	open.closedByUs = 4;
	CHECK(!watch.Look(open, T0 + 2s));
	auto gone = At(0, false);
	gone.closedByUs = 4;
	const auto report = watch.Look(gone, T0 + 2300ms);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kClosedQuickly);
}

TEST("bench enter: a second activation of the bench while getting in is what let the player go")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	CHECK(!watch.Look(At(1), T0 + 500ms));
	watch.Activated(BENCH, true, 1, T0 + 800ms);  // TESFurniture::Activate's other branch takes them out
	CHECK(watch.Watching());                       // still the same watch
	const auto report = watch.Look(At(0), T0 + 900ms);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kSecondActivation);
	CHECK(report->activations == 1);
	CHECK(report->states == "0 1 0");
}

TEST("bench enter: an E again before the way in started is a new watch, not a second activation")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	watch.Activated(BENCH, true, 0, T0 + 300ms);  // sit state still 0: the engine took it as a first press
	CHECK(watch.Watching());
	CHECK(!watch.Look(At(1), T0 + 600ms));
	const auto report = Hold(watch, At(3, true), T0 + 700ms, T0 + 4s);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kOpened);
	CHECK(report->activations == 0);
	CHECK(report->took == 400ms);  // from the second E
}

TEST("bench enter: let go with another actor seen on a marker is the marker taken")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	auto walking = At(1);
	walking.otherUser = SETTLER;  // a settler on the marker as the step reads it
	CHECK(!watch.Look(walking, T0 + 1s));
	const auto report = watch.Look(At(0), T0 + 1100ms);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kMarkerTaken);
	CHECK(report->otherUser == SETTLER);
}

TEST("bench enter: let go with nothing seen is let go")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	CHECK(!watch.Look(At(1), T0 + 1s));
	CHECK(!watch.Look(At(2), T0 + 1500ms));
	const auto report = watch.Look(At(0), T0 + 1600ms);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kLetGo);
	CHECK(BenchEnter::Failed(report->end));
}

TEST("bench enter: seated with marker 0 someone else's and no menu ends at the wait as marker 0 other")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	auto seated = At(3);
	seated.marker0Other = true;  // ShowCraftingMenu returns with nothing
	const auto report = Hold(watch, seated, T0 + 1s, T0 + BenchEnter::MENU_WAIT + 1s);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kMarker0Other);
	CHECK(report->marker0Other);
}

TEST("bench enter: seated with no menu and nothing seen ends at the wait as no menu")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	const auto report = Hold(watch, At(3), T0 + 1s, T0 + BenchEnter::MENU_WAIT + 1s);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kNoMenu);
}

TEST("bench enter: a use the engine refused never gets in, and is no failure of ours")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);  // "You have no weapons to modify": sit state stays 0
	const auto report = Hold(watch, At(0), T0, T0 + BenchEnter::MENU_WAIT + 1s);
	REQUIRE(report.has_value());
	CHECK(report->end == End::kNeverIn);
	CHECK(!BenchEnter::Failed(report->end));
}

TEST("bench enter: an activation of something else starts nothing, and doesn't end a watch")
{
	Watch watch;
	watch.Activated(0x0001F00D, false, 0, T0);
	CHECK(!watch.Watching());
	CHECK(!watch.Look(At(0), T0 + 1s));
	watch.Activated(BENCH, true, 0, T0 + 2s);
	watch.Activated(0x0001F00D, false, 1, T0 + 2500ms);
	CHECK(watch.Watching());
	CHECK(watch.Bench() == BENCH);
}

TEST("bench enter: the sit states kept are capped")
{
	Watch watch;
	watch.Activated(BENCH, true, 0, T0);
	auto t = T0;
	for (int i = 0; i < 40; ++i) {
		t += 10ms;
		static_cast<void>(watch.Look(At(i % 2 ? 1 : 2), t));
	}
	const auto report = Hold(watch, At(3), t, t + BenchEnter::MENU_WAIT);
	REQUIRE(report.has_value());
	std::size_t words = 1;
	for (const char c : report->states) {
		words += c == ' ';
	}
	CHECK(words == BenchEnter::MAX_STATES);
}

TEST("bench enter: our player is at a bench on the way in from an E, or in a workbench")
{
	CHECK(BenchEnter::AtBench(true, 0, false));   // the walk, before the sit state moves
	CHECK(BenchEnter::AtBench(false, 3, true));   // in a workbench
	CHECK(BenchEnter::AtBench(false, 1, true));
	CHECK(!BenchEnter::AtBench(false, 3, false));  // in a chair
	CHECK(!BenchEnter::AtBench(false, 0, true));   // not in it
	CHECK(!BenchEnter::AtBench(false, 4, true));   // getting up
}

TEST("bench enter: a bench's inspection opening 8 s after the E is left to the player when they are counted at the bench meanwhile")
{
	// The catch-up guard as QuestSync feeds it: the E, then each look while BenchEnter::AtBench says so.
	using CatchUpMenus::Action;
	using CatchUpMenus::Menu;
	CatchUpMenus::Guard guard;
	guard.StageSet(T0);                 // a friend's stage set here
	guard.PlayerActed(T0 + 1s);         // the E (its activation event)
	for (auto t = T0 + 1s; t <= T0 + 9s; t += 100ms) {
		guard.PlayerActed(t);           // on the way in (AtBench)
	}
	const auto opened = T0 + 9s;        // the menu opens as the idle starts, 8 s after the E
	CHECK(guard.Watch(Menu::kExamine, true, opened) == Action::kNone);
	guard.PlayerActed(opened + CatchUpMenus::SETTLE);  // in the bench
	CHECK(guard.Watch(Menu::kExamine, true, opened + CatchUpMenus::SETTLE) == Action::kNone);
	CHECK(guard.left == 1);
	CHECK(guard.sent == 0);
}

TEST("bench enter: without the bench counted, the same late inspection would have been hidden")
{
	using CatchUpMenus::Action;
	using CatchUpMenus::Menu;
	CatchUpMenus::Guard guard;
	guard.StageSet(T0);
	guard.PlayerActed(T0 + 1s);  // the E alone, 8 s before the menu: past PLAYER_QUIET
	const auto opened = T0 + 9s;
	CHECK(guard.Watch(Menu::kExamine, true, opened) == Action::kNone);
	CHECK(guard.Watch(Menu::kExamine, true, opened + CatchUpMenus::SETTLE) == Action::kClose);
}
