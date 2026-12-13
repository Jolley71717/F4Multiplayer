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
	held.Hold("00001234.evp");
	held.Hold("setstage 0001ED83 10");
	held.Hold("player.modav experience 25");
	CHECK(held.Waiting() == 3);
	const auto lines = held.Take();
	const std::vector<std::string> want{ "00001234.evp", "setstage 0001ED83 10", "player.modav experience 25" };
	CHECK(lines == want);
	CHECK(held.Waiting() == 0);
	CHECK(held.Take().empty());
}

TEST("console hold: a walk that held nothing hands back nothing and is not counted")
{
	ConsoleHold::Held held;
	CHECK(held.Take().empty());
	CHECK(held.Walks() == 0);
	CHECK(held.Total() == 0);
	CHECK(held.Most() == 0);
}

TEST("console hold: the counts add up over walks; the most is one walk's")
{
	ConsoleHold::Held held;
	held.Hold("a");
	held.Hold("b");
	held.Hold("c");
	CHECK(held.Take().size() == 3);
	held.Hold("d");
	const auto last = held.Take();
	CHECK(last.size() == 1 && last[0] == "d");
	CHECK(held.Total() == 4);
	CHECK(held.Walks() == 2);
	CHECK(held.Most() == 3);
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
