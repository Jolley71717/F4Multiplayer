#include "Test.h"

#include "game/StandInMove.h"

#include <chrono>
#include <cmath>
#include <string_view>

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

TEST("stand-in move: held in the air, a puppet we place keeps its footing on the ground and loses the fall while its friend is in the air")
{
	using namespace std::chrono_literals;
	const auto               t0 = std::chrono::steady_clock::time_point{} + 1h;
	const StandInMove::Delta step{ 6.4f, 6.4f, 4.0f };    // on the ground: walked on, and stepped up a stair by the controller
	const StandInMove::Delta fall{ 0.0f, 0.0f, -25.0f };  // in the air: the controller's fall
	CHECK(StandInMove::Holds(StandInMove::Mode::kAir, true, false));
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAir, false, false));  // not ours to place (a dead mirror's ragdoll)
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAir, true, true));    // its own AI's turn
	StandInMove::Air air;
	// On the ground: the stair's step up is ours (the engine's footing), the walk is not.
	air.Saw(false, t0);
	CHECK(!air.Airborne(t0));
	auto kept = StandInMove::Kept(step, StandInMove::Mode::kAir, air.Airborne(t0));
	CHECK(kept.x == 0.0f);
	CHECK(kept.y == 0.0f);
	CHECK(kept.z == 4.0f);
	// Its friend jumps: nothing of the fall, every update of the jump.
	for (int i = 0; i < 20; ++i) {
		const auto now = t0 + 33ms * (i + 1);
		air.Saw(true, now);
		CHECK(air.Airborne(now));
		kept = StandInMove::Kept(fall, StandInMove::Mode::kAir, air.Airborne(now));
		CHECK(kept.x == 0.0f);
		CHECK(kept.y == 0.0f);
		CHECK(kept.z == 0.0f);
	}
	// Landed by their states: still held for LANDED (the flag is read up to a state ahead of what is drawn), then the footing.
	const auto landed = t0 + 33ms * 21;
	air.Saw(false, landed);
	CHECK(air.Airborne(landed));
	CHECK(air.Airborne(landed - 33ms + StandInMove::LANDED - 1ms));  // LANDED from the last Saw(true), 33 ms before
	CHECK(!air.Airborne(landed - 33ms + StandInMove::LANDED));
	kept = StandInMove::Kept(step, StandInMove::Mode::kAir, air.Airborne(landed + 200ms));
	CHECK(kept.z == 4.0f);
	// The other modes are as they were whatever the air says.
	CHECK(StandInMove::Kept(fall, StandInMove::Mode::kHold, true).z == -25.0f);
	CHECK(StandInMove::Kept(step, StandInMove::Mode::kAll, false).z == 0.0f);
	CHECK(StandInMove::Kept(fall, StandInMove::Mode::kLet, true).z == -25.0f);
	CHECK(std::string_view{ StandInMove::Name(StandInMove::Mode::kAir) } == "air");
}

TEST("stand-in move: one put at a height of its own never falls between two updates, and has its footing again once it isn't")
{
	using namespace std::chrono_literals;
	CHECK(!StandInMove::OwnsHeight(false, false));
	CHECK(StandInMove::OwnsHeight(true, false));
	CHECK(StandInMove::OwnsHeight(false, true));
	CHECK(StandInMove::OwnsHeight(true, true));
	const StandInMove::Delta fall{ 0.0f, 0.0f, -13.0f };
	StandInMove::Air         air;
	auto                     now = std::chrono::steady_clock::time_point{} + 1h;
	for (int i = 0; i < 100; ++i, now += 33ms) {  // seated, on the ground by their states
		air.Saw(StandInMove::OwnsHeight(false, true), now);
		CHECK(StandInMove::Kept(fall, StandInMove::Mode::kAir, air.Airborne(now + 32ms)).z == 0.0f);
	}
	now += StandInMove::LANDED;
	air.Saw(StandInMove::OwnsHeight(false, false), now);
	CHECK(StandInMove::Kept(fall, StandInMove::Mode::kAir, air.Airborne(now)).z == -13.0f);
}

TEST("stand-in move: the physics' place is left out only for one at a height of its own that our update puts")
{
	CHECK(StandInMove::KeepsPlace(true, true, false, false));
	CHECK(!StandInMove::KeepsPlace(false, true, false, false));  // on our ground: its footing
	CHECK(!StandInMove::KeepsPlace(true, false, false, false));  // the engine's to put
	CHECK(!StandInMove::KeepsPlace(true, true, true, false));    // its own AI's turn
	CHECK(!StandInMove::KeepsPlace(true, true, false, true));    // held for furniture
}

TEST("stand-in move: the tally shows the fall held in the air and the footing let on the ground")
{
	StandInMove::Tally tally;
	const StandInMove::Delta stair{ 0.0f, 9.0f, 5.0f };
	const StandInMove::Delta fall{ 0.0f, 0.0f, -20.0f };
	tally.Add(stair, StandInMove::Kept(stair, StandInMove::Mode::kAir, false));
	tally.Add(fall, StandInMove::Kept(fall, StandInMove::Mode::kAir, true));
	CHECK(std::abs(tally.askedZ + 15.0f) < 0.001f);
	CHECK(std::abs(tally.appliedZ - 5.0f) < 0.001f);
	CHECK(tally.applied == 0.0f);
}

TEST("stand-in move: our legs' speed and direction are put back only for a puppet whose update fed them and that is still ours to drive")
{
	CHECK(StandInMove::FeedsBack(true, false, false, false));
	// Its update did not feed them: a dead mirror, its own AI's turn, furniture, lying down or no target (the update clears them).
	CHECK(!StandInMove::FeedsBack(false, false, false, false));
	// Fed, but since then its AI was let run, furniture holds it, or (a mirror) it died: the engine's own feedback stands.
	CHECK(!StandInMove::FeedsBack(true, true, false, false));
	CHECK(!StandInMove::FeedsBack(true, false, true, false));
	CHECK(!StandInMove::FeedsBack(true, false, false, true));
}
