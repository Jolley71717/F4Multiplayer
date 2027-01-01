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
	const Clock::time_point START{};

	Place Given(std::uint32_t a_ref) { return { .ref = a_ref, .done = true, .ready = true }; }
}

TEST("vault: the stage done and the vault not theirs, the call is made, by what the save holds")
{
	Calls calls;
	CHECK(calls.Next(std::array{ Given(BENCH) }, START) == BENCH);
}

TEST("vault: nothing is given before its stage, to one who has it, or to one who had it and lost it")
{
	Calls calls;
	auto  before = Given(BENCH), has = Given(BENCH), lost = Given(BENCH);
	before.done = false;
	has.theirs = true;
	lost.lost = true;
	CHECK(!calls.Next(std::array{ before }, START));
	CHECK(!calls.Next(std::array{ has }, START));
	CHECK(!calls.Next(std::array{ lost }, START));
	CHECK(!calls.Next(std::array{ Place{ .done = true, .ready = true } }, START));  // no such reference
	CHECK(calls.Made(BENCH) == 0);
}

TEST("vault: a place whose script is at a press, or that isn't loaded, waits and holds up no other")
{
	Calls calls;
	auto  busy = Given(BENCH), far = Given(AREA);
	busy.busy = true;
	far.ready = false;
	CHECK(!calls.Next(std::array{ busy, far }, START));
	CHECK(calls.Next(std::array{ busy, far, Given(OTHER_AREA) }, START) == OTHER_AREA);

	Calls later;
	CHECK(!later.Next(std::array{ far }, START));
	CHECK(later.Next(std::array{ Given(AREA) }, START + 1h) == AREA);
}

TEST("vault: an area is given before the workbench's stage too")
{
	Calls calls;
	auto  bench = Given(BENCH);
	bench.done = false;
	CHECK(calls.Next(std::array{ bench, Given(AREA) }, START) == AREA);
}

TEST("vault: one call at a time, the next once the last one shows")
{
	Calls calls;
	auto  area = Given(AREA);
	CHECK(calls.Next(std::array{ area, Given(OTHER_AREA) }, START) == AREA);
	CHECK(!calls.Next(std::array{ area, Given(OTHER_AREA) }, START + 29s));
	area.theirs = true;
	CHECK(calls.Next(std::array{ area, Given(OTHER_AREA) }, START + 29s) == OTHER_AREA);
}

TEST("vault: a call that never shows is made again after its time, three times in all, until a load")
{
	Calls      calls;
	const auto area = std::array{ Given(AREA) };
	CHECK(calls.Next(area, START) == AREA);
	CHECK(!calls.Next(area, START + CALL_TAKES - 1s));
	CHECK(calls.Next(area, START + CALL_TAKES) == AREA);
	CHECK(calls.Next(area, START + 2 * CALL_TAKES) == AREA);
	CHECK(!calls.Next(area, START + 3 * CALL_TAKES));
	CHECK(calls.Made(AREA) == MAX_CALLS);
	CHECK(calls.Next(std::array{ area[0], Given(OTHER_AREA) }, START + 3 * CALL_TAKES) == OTHER_AREA);
	calls.Loaded();
	CHECK(calls.Next(area, START + 3 * CALL_TAKES) == AREA);  // what ran before a load is gone with it
}
