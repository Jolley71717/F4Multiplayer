// Where the plugin's console commands go (ConsoleHold::RouteFor, as ConsoleQueue::Run asks it) and the order the held ones
// keep: the engine walks its console queue in place with the end read once, so a command queued inside the walk (a console
// save or load runs there) regrew the queue under the running script (a crash) or was destroyed unrun.

#include "Test.h"

#include "game/ConsoleHold.h"
#include "game/TextureFlush.h"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace
{
	using ConsoleHold::Route;
}

TEST("console hold: on the main thread outside the walk, a command goes to the engine's queue at once, as before")
{
	CHECK(ConsoleHold::RouteFor(true, false, true) == Route::kNow);
	CHECK(ConsoleHold::RouteFor(true, false, false) == Route::kNow);
}

TEST("console hold: on the main thread inside the walk (a console save or load), a command is held")
{
	CHECK(ConsoleHold::RouteFor(true, true, true) == Route::kHold);
	CHECK(ConsoleHold::RouteFor(true, true, false) == Route::kHold);
}

TEST("console hold: off the main thread a command is handed to it, the walk or not")
{
	CHECK(ConsoleHold::RouteFor(false, false, true) == Route::kPost);
	CHECK(ConsoleHold::RouteFor(false, true, true) == Route::kPost);
}

TEST("console hold: off the main thread with no main thread to take it (the window hook failed), it goes at once as before")
{
	CHECK(ConsoleHold::RouteFor(false, false, false) == Route::kNow);
	CHECK(ConsoleHold::RouteFor(false, true, false) == Route::kNow);
}

TEST("console hold: every route has a name for the log")
{
	for (const auto route : { Route::kNow, Route::kHold, Route::kPost }) {
		CHECK(ConsoleHold::Name(route) != "?");
	}
}

TEST("console hold: the held commands come back in the order they were asked for, and none are left")
{
	ConsoleHold::Held held;
	held.Hold("00001234.evp", 0);
	held.Hold("setstage 0001ED83 10", 0);
	held.Hold("player.modav experience 25", 0);
	CHECK(held.Waiting() == 3);
	const auto lines = held.Take(0);
	const std::vector<std::string> want{ "00001234.evp", "setstage 0001ED83 10", "player.modav experience 25" };
	CHECK(lines == want);
	CHECK(held.Waiting() == 0);
	CHECK(held.Take(0).empty());
	CHECK(held.LastDropped() == 0);
}

TEST("console hold: a walk that held nothing hands back nothing and is not counted")
{
	ConsoleHold::Held held;
	CHECK(held.Take(0).empty());
	CHECK(held.Walks() == 0);
	CHECK(held.Total() == 0);
	CHECK(held.Most() == 0);
	CHECK(held.Dropped() == 0);
	CHECK(!held.Logged());
	CHECK(!held.Looping());
}

TEST("console hold: the counts add up over walks; the most is one walk's")
{
	ConsoleHold::Held held;
	held.Hold("a", 0);
	held.Hold("b", 0);
	held.Hold("c", 0);
	CHECK(held.Take(0).size() == 3);
	held.Hold("d", 0);
	const auto last = held.Take(0);
	CHECK(last.size() == 1 && last[0] == "d");
	CHECK(held.Total() == 4);
	CHECK(held.Walks() == 2);
	CHECK(held.Most() == 3);
}

TEST("console hold: a load that ended in the walk drops what was asked for before it (the session's end), keeps what came after")
{
	ConsoleHold::Held held;
	// Before the load: the pre-load work (asked for with no load ended yet).
	held.Hold("stopquest 0001ED83", 0);
	held.Hold("FF000ABC.removeallitems", 0);
	held.Hold("FF000ABC.removefromfaction 0001C21C", 0);
	// The load ends (one ended now); the after-load work asks for its own.
	held.Hold("setstage 0001ED83 10", 1);
	held.Hold("startquest 0002A3B4", 1);
	const auto lines = held.Take(1);
	const std::vector<std::string> want{ "setstage 0001ED83 10", "startquest 0002A3B4" };
	CHECK(lines == want);
	CHECK(held.LastDropped() == 3);
	CHECK(held.Dropped() == 3);
	CHECK(held.Total() == 5);
	CHECK(held.Waiting() == 0);
	// The next walk, no load: nothing dropped, the total kept.
	held.Hold("player.kill", 1);
	CHECK(held.Take(1).size() == 1);
	CHECK(held.LastDropped() == 0);
	CHECK(held.Dropped() == 3);
}

TEST("console hold: a walk whose held commands all came before a load hands none back and ends the streak")
{
	ConsoleHold::Held held;
	held.Hold("a", 0);
	CHECK(held.Take(0).size() == 1);
	CHECK(held.Streak() == 1);
	held.Hold("b", 0);
	held.Hold("c", 0);
	CHECK(held.Take(1).empty());
	CHECK(held.LastDropped() == 2);
	CHECK(held.Streak() == 0);
	CHECK(held.Walks() == 1);
}

TEST("console hold: the first walks that hold commands are logged, the later ones not")
{
	ConsoleHold::Held held;
	for (std::uint64_t walk = 1; walk <= ConsoleHold::LOGGED_WALKS + 2; ++walk) {
		held.Hold("player.kill", 0);
		CHECK(held.Take(0).size() == 1);
		CHECK(held.Logged() == (walk <= ConsoleHold::LOGGED_WALKS));
		CHECK(!held.Take(0).size());  // a walk with none between: no streak
		CHECK(!held.Logged());
	}
}

TEST("console hold: walks that hold commands STREAK times in a row are warned of once; a walk holding none starts over")
{
	ConsoleHold::Held held;
	std::uint32_t warned = 0;
	for (std::uint32_t walk = 1; walk <= ConsoleHold::STREAK * 2 + 3; ++walk) {
		held.Hold("00001234.equipitem 0001F66B", 0);
		CHECK(held.Take(0).size() == 1);
		CHECK(held.Streak() == walk);
		warned += held.Looping() ? 1 : 0;
	}
	CHECK(warned == 1);  // the STREAK-th only, not every walk after it
	CHECK(held.Take(0).empty());
	CHECK(held.Streak() == 0);
	for (std::uint32_t walk = 1; walk <= ConsoleHold::STREAK; ++walk) {
		held.Hold("x", 0);
		CHECK(held.Take(0).size() == 1);
	}
	CHECK(held.Looping());  // a new streak is warned of again
}

TEST("console hold: Main::OnIdle's call of the console queue's walk, as 1.11.240 has it, is read as a call of it")
{
	// +C339D0 + 0xDC4 = +C34794: E8 E7 20 40 00, a call of +1036880 (Console_RunQueuedCommands).
	constexpr std::uintptr_t BASE = 0x140000000;
	constexpr std::uintptr_t SITE = BASE + 0xC339D0 + ConsoleHold::WALK_CALL;
	static_assert(SITE == BASE + 0xC34794);
	constexpr std::array<std::uint8_t, 5> CALL{ 0xE8, 0xE7, 0x20, 0x40, 0x00 };
	CHECK(TextureFlush::CallTarget(CALL, SITE) == BASE + 0x1036880);
	// A jump there (another plugin's hook) is not a call: the hook stays out.
	constexpr std::array<std::uint8_t, 5> JUMP{ 0xE9, 0xE7, 0x20, 0x40, 0x00 };
	CHECK(!TextureFlush::CallTarget(JUMP, SITE).has_value());
}

TEST("console hold: work asked for after a command outside the walk is due as this frame's walk ends, when the command has run")
{
	ConsoleHold::Afters<int> afters;
	afters.Add(1, false, 0);
	afters.Add(2, false, 0);
	const auto due = afters.Take(0);
	CHECK((due == std::vector<int>{ 1, 2 }));  // oldest first
	CHECK(afters.Waiting() == 0);
	CHECK(afters.Take(0).empty());
}

TEST("console hold: work asked for inside the walk waits one walk more, as the command before it is held to the next walk")
{
	ConsoleHold::Afters<int> afters;
	afters.Add(1, true, 0);
	CHECK(afters.Take(0).empty());  // the walk it was asked in ends: its command is only handed over now
	CHECK(afters.Waiting() == 1);
	CHECK(afters.Take(0) == std::vector<int>{ 1 });  // the next walk ran the command
	CHECK(afters.Waiting() == 0);
}

TEST("console hold: work asked for inside a walk and in the next frame's work both come due as the next walk ends, oldest first")
{
	ConsoleHold::Afters<int> afters;
	afters.Add(1, true, 0);   // inside this walk
	CHECK(afters.Take(0).empty());  // the walk it was asked in ends
	afters.Add(2, false, 0);        // the next frame's work, before the next walk
	CHECK((afters.Take(0) == std::vector<int>{ 1, 2 }));
}

TEST("console hold: work asked for before a load that ended since is dropped, as its held commands are")
{
	ConsoleHold::Afters<int> afters;
	afters.Add(1, true, 0);
	afters.Add(2, false, 1);
	const auto due = afters.Take(1);  // a load ended in this walk
	CHECK(due == std::vector<int>{ 2 });
	CHECK(afters.Dropped() == 1);
	CHECK(afters.Waiting() == 0);
}
