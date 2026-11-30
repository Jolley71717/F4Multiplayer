#include "Test.h"

#include "game/GraphChannels.h"

#include <cmath>
#include <limits>
#include <numbers>

// How a puppet's legs reach its graph (src/game/GraphChannels.h): the engine's Direction channel writes the graph's
// Direction from the process's movement direction on every animation update, so the direction is given there, as the
// angle the channel turns back into it.
namespace
{
	bool Near(float a_a, float a_b, float a_eps = 1e-4f)
	{
		return std::abs(a_a - a_b) <= a_eps;
	}
}

TEST("graph channels: forward, right, back and left become the angles the engine's Direction channel reads")
{
	constexpr float PI = std::numbers::pi_v<float>;
	CHECK(Near(GraphChannels::AngleOf(0.0f), 0.0f));
	CHECK(Near(GraphChannels::AngleOf(0.25f), PI / 2.0f));
	CHECK(Near(GraphChannels::AngleOf(0.5f), PI));
	CHECK(Near(GraphChannels::AngleOf(0.75f), 1.5f * PI));
	// A turn and more, or below 0, is the same way round.
	CHECK(Near(GraphChannels::AngleOf(1.25f), PI / 2.0f));
	CHECK(Near(GraphChannels::AngleOf(-0.25f), 1.5f * PI));
	CHECK(Near(GraphChannels::AngleOf(1.0f), 0.0f));
}

TEST("graph channels: the channel gives back every Direction it was fed, as the engine wraps it")
{
	for (int i = 0; i < 100; ++i) {
		const float direction = static_cast<float>(i) / 100.0f;
		CHECK(Near(GraphChannels::DirectionOf(GraphChannels::AngleOf(direction)), direction));
	}
	// The engine's own wrap of angles out of [0, 2 pi): past a turn by fmod, below 0 by fmod plus a turn.
	CHECK(Near(GraphChannels::DirectionOf(GraphChannels::TURN + 1.0f), 1.0f / GraphChannels::TURN));
	CHECK(Near(GraphChannels::DirectionOf(-std::numbers::pi_v<float>), 0.5f));
	CHECK(Near(GraphChannels::DirectionOf(-0.5f * std::numbers::pi_v<float>), 0.75f));
}

TEST("graph channels: a bad Direction or angle feeds forward, not a NaN")
{
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float inf = std::numeric_limits<float>::infinity();
	CHECK(GraphChannels::AngleOf(nan) == 0.0f);
	CHECK(GraphChannels::AngleOf(inf) == 0.0f);
	CHECK(GraphChannels::DirectionOf(nan) == 0.0f);
	CHECK(GraphChannels::DirectionOf(-inf) == 0.0f);
}

TEST("graph channels: what holds the Direction channel at its last value, as the engine's poll decides")
{
	// Nothing held: it reads the process.
	CHECK(!GraphChannels::DirectionHeld(false, false, false));
	// The movement controller's hold (an animation-driven agent's): held, the rig's stand-in going back.
	CHECK(GraphChannels::DirectionHeld(true, false, false));
	// The graph's bFreezeDirectionUpdate: one fresh read on the poll it is first seen, held from the next on, the process's
	// hold or not.
	CHECK(!GraphChannels::DirectionHeld(false, true, false));
	CHECK(!GraphChannels::DirectionHeld(true, true, false));
	CHECK(GraphChannels::DirectionHeld(false, true, true));
	CHECK(GraphChannels::DirectionHeld(true, true, true));
	// What a puppet whose legs we drive has after its update (Puppets::Feed, Thaw): neither, so it is read.
	CHECK(!GraphChannels::DirectionHeld(false, false, true));
}

TEST("graph channels: what holds the Speed channel at its last value")
{
	CHECK(!GraphChannels::SpeedHeld(false, false));
	CHECK(GraphChannels::SpeedHeld(true, false));
	CHECK(GraphChannels::SpeedHeld(false, true));
	CHECK(GraphChannels::SpeedHeld(true, true));
}
