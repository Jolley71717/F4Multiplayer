#include "Test.h"

#include "game/VaultRules.h"

#include <array>
#include <chrono>

// When a game is given Vault 88's workbench and build areas that another player's control board opened (src/game/VaultRules.h).

namespace
{
	using namespace VaultRules;
	using namespace std::chrono_literals;

	constexpr std::uint32_t BENCH = 0x06000FEF, AREA = 0x06000801, OTHER_AREA = 0x06000802;

	Place Bench() { return { .ref = BENCH, .bench = true, .done = true, .ready = true }; }
	Place Area(std::uint32_t a_ref = AREA) { return { .ref = a_ref, .done = true, .ready = true }; }

	// A game whose frames come ten a second.
	struct Game
	{
		Calls             calls;
		Clock::time_point now{};

		void Runs(Clock::duration a_for, bool a_stopped = false)
		{
			for (const auto end = now + a_for; now < end;) {
				now += 100ms;
				calls.Tick(now, a_stopped);
			}
		}
		void Stands(Clock::duration a_for) { Runs(a_for, true); }
	};

	// One loaded long enough ago.
	Game Settled()
	{
		Game game;
		game.calls.Tick(game.now, false);
		game.Runs(SETTLES);
		return game;
	}
}

TEST("vault: the stage done and the vault not theirs, the call is made, by what the save holds")
{
	Game game;
	CHECK(game.calls.Next(std::array{ Bench() }) == BENCH);
}

TEST("vault: nothing is given before its stage, to one who has it, or to one who had it and lost it")
{
	auto game = Settled();
	auto before = Bench(), has = Bench(), lost = Bench(), open = Area();
	before.done = false;
	has.theirs = true;
	lost.lost = true;
	open.theirs = true;
	CHECK(!game.calls.Next(std::array{ before }));
	CHECK(!game.calls.Next(std::array{ has, open }));
	CHECK(!game.calls.Next(std::array{ lost }));
	CHECK(!game.calls.Next(std::array{ Place{ .done = true, .ready = true } }));  // no such reference
	CHECK(game.calls.Made(BENCH) == 0);
}

TEST("vault: an area whose script is at a press, or that isn't loaded, waits and holds up no other")
{
	auto game = Settled();
	auto busy = Area(), far = Area();
	busy.busy = true;
	far.ready = false;
	CHECK(!game.calls.Next(std::array{ busy }));
	CHECK(!game.calls.Next(std::array{ far }));
	CHECK(game.calls.Next(std::array{ far, Area(OTHER_AREA) }) == OTHER_AREA);
	game.Runs(1h);
	CHECK(game.calls.Next(std::array{ Area() }) == AREA);
}

TEST("vault: an area is given before the workbench's stage too")
{
	auto game = Settled();
	auto bench = Bench();
	bench.done = false;
	CHECK(game.calls.Next(std::array{ bench, Area() }) == AREA);
}

TEST("vault: one call at a time, the next once the last one shows")
{
	auto game = Settled();
	auto area = Area();
	CHECK(game.calls.Next(std::array{ area, Area(OTHER_AREA) }) == AREA);
	game.Runs(CALL_TAKES - 1s);
	CHECK(!game.calls.Next(std::array{ area, Area(OTHER_AREA) }));
	area.theirs = true;
	CHECK(game.calls.Next(std::array{ area, Area(OTHER_AREA) }) == OTHER_AREA);
}

TEST("vault: an area's call is made once until the next load, however long it takes to show")
{
	auto game = Settled();
	CHECK(game.calls.Next(std::array{ Area() }) == AREA);
	for (int i = 0; i < 5; ++i) {
		game.Runs(CALL_TAKES);
		CHECK(!game.calls.Next(std::array{ Area() }));
	}
	CHECK(game.calls.Made(AREA) == 1);
	CHECK(game.calls.Next(std::array{ Area(), Area(OTHER_AREA) }) == OTHER_AREA);  // it holds up no other for good
}

TEST("vault: the workbench's call that never shows is made again after its time, three times in all, until a load")
{
	auto       game = Settled();
	const auto bench = std::array{ Bench() };
	for (int i = 0; i < 3; ++i) {
		CHECK(game.calls.Next(bench) == BENCH);
		game.Runs(CALL_TAKES - 1s);
		CHECK(!game.calls.Next(bench));
		game.Runs(1s);
	}
	CHECK(!game.calls.Next(bench));
	game.calls.Loaded();
	CHECK(game.calls.Next(bench) == BENCH);
}

TEST("vault: the time a call is given is time played, not time in the Pip-Boy or a hitch")
{
	auto game = Settled();
	CHECK(game.calls.Next(std::array{ Bench() }) == BENCH);
	game.Stands(10min);
	CHECK(!game.calls.Next(std::array{ Bench() }));
	game.now += 10min;  // one long frame
	game.calls.Tick(game.now, false);
	CHECK(!game.calls.Next(std::array{ Bench() }));
	CHECK(!game.calls.Next(std::array{ Area() }));  // nor does another go ahead of it
	game.Runs(CALL_TAKES);
	CHECK(game.calls.Next(std::array{ Bench() }) == BENCH);
}

TEST("vault: after a load no area is given until some seconds were played, as the save may hold a call under way")
{
	auto game = Settled();
	CHECK(game.calls.Next(std::array{ Area() }) == AREA);
	game.calls.Loaded();
	CHECK(!game.calls.Next(std::array{ Area() }));
	game.Stands(10min);
	CHECK(!game.calls.Next(std::array{ Area() }));
	game.calls.Tick(game.now, false);
	game.Runs(SETTLES - 1s);
	CHECK(!game.calls.Next(std::array{ Area() }));
	game.Runs(1s);
	CHECK(game.calls.Next(std::array{ Area() }) == AREA);

	Game first;  // the first load of the run is one too
	CHECK(!first.calls.Next(std::array{ Area() }));
	CHECK(first.calls.Next(std::array{ Area(), Bench() }) == BENCH);  // the workbench needn't wait
}
