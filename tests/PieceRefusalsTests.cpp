#include "Test.h"

#include "game/PieceRefusals.h"

using PieceRefusals::Clock;
using PieceRefusals::Gate;
using PieceRefusals::Why;
using namespace std::chrono_literals;

TEST("piece refusals: one line for each reason and workbench at a time, the next one with how many went unsaid")
{
	Gate                    gate;
	const Clock::time_point t0{ 100s };
	CHECK(gate.Say(Why::kOurs, 1, t0) == 0u);
	CHECK(!gate.Say(Why::kOurs, 1, t0 + 1s));
	CHECK(!gate.Say(Why::kOurs, 1, t0 + 59s));
	CHECK(gate.Say(Why::kOurs, 2, t0 + 1s) == 0u);
	CHECK(gate.Say(Why::kReach, 1, t0 + 1s) == 0u);
	CHECK(gate.Say(Why::kOurs, 1, t0 + Gate::AGAIN) == 2u);
	CHECK(!gate.Say(Why::kOurs, 1, t0 + Gate::AGAIN + 1s));
	CHECK(gate.Say(Why::kOurs, 1, t0 + 3 * Gate::AGAIN) == 1u);
}

TEST("piece refusals: many workbenches at once are held to a number, and old ones make room")
{
	Gate                    gate;
	const Clock::time_point t0{ 100s };
	for (std::uint32_t bench = 0; bench < Gate::MAX_KEPT; ++bench) {
		CHECK(gate.Say(Why::kWaits, bench, t0) == 0u);
	}
	CHECK(!gate.Say(Why::kWaits, 100000, t0 + 1s));
	CHECK(gate.Say(Why::kWaits, 100000, t0 + Gate::AGAIN) == 0u);
}
