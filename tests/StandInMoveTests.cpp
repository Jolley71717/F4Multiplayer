#include "Test.h"

#include "game/StandInMove.h"

#include <cmath>

// The engine's own walk of a puppet between our updates (src/game/StandInMove.h): let through as shipped, or held for a
// puppet our update places, its vertical part kept or held too.

TEST("stand-in move: held, a puppet we place loses the walk across the ground and keeps its fall")
{
	const StandInMove::Delta asked{ 6.4f, 6.4f, -1.5f };  // +9 u forward along a 45 degree heading, falling 1.5 u
	const auto               kept = StandInMove::Kept(asked, StandInMove::Holds(StandInMove::Mode::kHold, true, false) ? StandInMove::Mode::kHold : StandInMove::Mode::kLet);
	CHECK(kept.x == 0.0f);
	CHECK(kept.y == 0.0f);
	CHECK(kept.z == -1.5f);
}

TEST("stand-in move: let through, or not ours to place, the engine's delta is applied whole")
{
	const StandInMove::Delta asked{ 6.4f, 6.4f, -1.5f };
	// As shipped: let through.
	CHECK(!StandInMove::Holds(StandInMove::Mode::kLet, true, false));
	// Held, but furniture holds it, its own AI drives it, or its last update was not ours (a dead mirror's ragdoll).
	CHECK(!StandInMove::Holds(StandInMove::Mode::kHold, false, false));
	CHECK(!StandInMove::Holds(StandInMove::Mode::kHold, true, true));
	const auto kept = StandInMove::Kept(asked, StandInMove::Mode::kLet);
	CHECK(kept.x == asked.x);
	CHECK(kept.y == asked.y);
	CHECK(kept.z == asked.z);
}

TEST("stand-in move: the tally counts what was asked and what was applied across the ground")
{
	StandInMove::Tally tally;
	const StandInMove::Delta asked{ 3.0f, 4.0f, -2.0f };  // 5 u across the ground, 2 u down
	tally.Add(asked, StandInMove::Kept(asked, StandInMove::Mode::kHold));
	tally.Add(asked, StandInMove::Kept(asked, StandInMove::Mode::kLet));
	CHECK(tally.calls == 2);
	CHECK(std::abs(tally.asked - 10.0f) < 0.001f);
	CHECK(std::abs(tally.applied - 5.0f) < 0.001f);
	CHECK(std::abs(tally.askedZ + 4.0f) < 0.001f);   // both falls asked ...
	CHECK(std::abs(tally.appliedZ + 4.0f) < 0.001f); // ... and both applied (held across the ground only, or let)
}

TEST("stand-in move: all held, a puppet we place loses the fall too, and one not ours to place still falls")
{
	const StandInMove::Delta asked{ 0.0f, 0.0f, -25.0f };  // a jump's frame on the rig: nothing across the ground, 25 u down
	CHECK(StandInMove::Holds(StandInMove::Mode::kAll, true, false));
	const auto kept = StandInMove::Kept(asked, StandInMove::Mode::kAll);
	CHECK(kept.x == 0.0f);
	CHECK(kept.y == 0.0f);
	CHECK(kept.z == 0.0f);
	// Furniture, its own AI or a dead mirror's ragdoll: the engine's, whole.
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAll, false, false));
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAll, true, true));
	StandInMove::Tally tally;
	tally.Add(asked, kept);
	CHECK(std::abs(tally.askedZ + 25.0f) < 0.001f);
	CHECK(tally.appliedZ == 0.0f);
}
