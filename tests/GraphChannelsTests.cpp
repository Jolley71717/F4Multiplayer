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
	// Neither: it is read.
	CHECK(!GraphChannels::DirectionHeld(false, false, true));
}

TEST("graph channels: what holds the Speed channel at its last value")
{
	CHECK(!GraphChannels::SpeedHeld(false, false));
	CHECK(GraphChannels::SpeedHeld(true, false));
	CHECK(GraphChannels::SpeedHeld(false, true));
	CHECK(GraphChannels::SpeedHeld(true, true));
}

TEST("graph channels: the legs modes go by name and back, and say what each does")
{
	using GraphChannels::Legs;
	for (const auto legs : { Legs::kProcess, Legs::kThaw, Legs::kChannel, Legs::kPost, Legs::kAction, Legs::kAll, Legs::kEvents }) {
		CHECK(GraphChannels::LegsNamed(GraphChannels::NameOf(legs)) == legs);
	}
	CHECK(!GraphChannels::LegsNamed("forward").has_value());
	CHECK(!GraphChannels::LegsNamed("").has_value());
	// Only the a4c3feb28 mode takes the holds off; all is channel, post and action at once.
	CHECK(GraphChannels::Thaws(Legs::kThaw));
	CHECK(!GraphChannels::Thaws(Legs::kAll));
	CHECK(!GraphChannels::KeepsChannels(Legs::kProcess));
	CHECK(GraphChannels::KeepsChannels(Legs::kChannel) && GraphChannels::KeepsChannels(Legs::kAll));
	CHECK(GraphChannels::WritesAfterChannels(Legs::kPost) && GraphChannels::WritesAfterChannels(Legs::kAll));
	CHECK(!GraphChannels::WritesAfterChannels(Legs::kChannel));
	CHECK(GraphChannels::QueuesActions(Legs::kAction) && GraphChannels::QueuesActions(Legs::kAll));
	CHECK(!GraphChannels::QueuesActions(Legs::kPost));
	// events is post with the Forward or Backward state told; no other mode tells it, and it queues no actions.
	CHECK(GraphChannels::WritesAfterChannels(Legs::kEvents) && GraphChannels::TellsForwardBack(Legs::kEvents));
	CHECK(!GraphChannels::QueuesActions(Legs::kEvents) && !GraphChannels::KeepsChannels(Legs::kEvents));
	for (const auto legs : { Legs::kProcess, Legs::kThaw, Legs::kChannel, Legs::kPost, Legs::kAction, Legs::kAll }) {
		CHECK(!GraphChannels::TellsForwardBack(legs));
	}
}

TEST("graph channels: a stand-in going back is told the Backward state, with the action bands' hysteresis")
{
	using GraphChannels::BackwardFor;
	// Standing is never backward, whichever way it faced.
	CHECK(!BackwardFor(false, false, false, 0.5f));
	CHECK(!BackwardFor(true, false, true, 0.5f));
	// Moving: back, back-right and back-left are backward; forward, the sides' fronts are not.
	CHECK(BackwardFor(false, true, false, 0.5f));
	CHECK(BackwardFor(false, true, true, 0.4f));
	CHECK(BackwardFor(false, true, true, 0.6f));
	CHECK(!BackwardFor(true, true, true, 0.0f));
	CHECK(!BackwardFor(true, true, true, 0.1f));
	CHECK(!BackwardFor(true, true, true, 0.9f));
	// A fast run just in front of the right side stays as it was: backward if it was, forward if it was.
	CHECK(BackwardFor(true, true, true, 0.24f));
	CHECK(!BackwardFor(false, true, true, 0.24f));
	CHECK(BackwardFor(true, true, true, 0.76f));
	CHECK(!BackwardFor(false, true, true, 0.76f));
	// Under ACTION_FAST there, it turns forward.
	CHECK(!BackwardFor(true, true, false, 0.24f));
}

TEST("graph channels: going back, the way is told on every update; forward, as it crosses and every retell")
{
	using GraphChannels::TellWay;
	// Back: every update, told back already or not, retell due or not. Each way into the Run (a set-off, a gait event, a
	// landing, the relaxed idle's late set-off, a draw) enters its Forward state; the Backward one refuses the event.
	CHECK(TellWay(true, true, false));
	CHECK(TellWay(true, false, false));
	CHECK(TellWay(true, true, true));
	// Forward: as it crosses over from back, and on the retell.
	CHECK(TellWay(false, true, false));
	CHECK(TellWay(false, false, true));
	CHECK(!TellWay(false, false, false));
}

TEST("graph channels: the move actions the engine's Direction poll would queue")
{
	using namespace GraphChannels;
	// Standing forward, going back: backward, and no side (0 and 0.5 are on either side of the right half's edge).
	auto a = MoveActionsFor(false, true, 0.0f, 0.5f);
	CHECK(a.forwardBack == ACTION_MOVE_BACKWARD);
	CHECK(a.backward);
	CHECK(a.side == ACTION_MOVE_RIGHT);  // 0.5 is in (0, 0.5]: the poll counts it right
	// Held at it: nothing more.
	a = MoveActionsFor(true, true, 0.5f, 0.5f);
	CHECK(a.forwardBack == -1);
	CHECK(a.side == -1);
	CHECK(a.backward);
	// Back to forward.
	a = MoveActionsFor(true, true, 0.5f, 0.0f);
	CHECK(a.forwardBack == ACTION_MOVE_FORWARD);
	CHECK(!a.backward);
	CHECK(a.side == ACTION_MOVE_LEFT);
	// A strafe right from forward: right, still forward (0.25 is under 0.25 + 0.025).
	a = MoveActionsFor(false, true, 0.0f, 0.25f);
	CHECK(a.forwardBack == -1);
	CHECK(a.side == ACTION_MOVE_RIGHT);
	// Left from right.
	a = MoveActionsFor(false, true, 0.25f, 0.75f);
	CHECK(a.side == ACTION_MOVE_LEFT);
	CHECK(a.forwardBack == -1);
	// The band: going back fast, 0.24 stays backward (forward needs under 0.225); slow, it is forward.
	CHECK(MoveActionsFor(true, true, 0.5f, 0.24f).forwardBack == -1);
	CHECK(MoveActionsFor(true, false, 0.5f, 0.24f).forwardBack == ACTION_MOVE_FORWARD);
	CHECK(MoveActionsFor(true, true, 0.5f, 0.2f).forwardBack == ACTION_MOVE_FORWARD);
}

TEST("graph channels: the way a step went against the heading, as a turn")
{
	using GraphChannels::WayOf;
	const float pi = std::numbers::pi_v<float>;
	// Facing north (heading 0): north is forward, south back, east right, west left.
	CHECK(Near(WayOf(0.0f, 10.0f, 0.0f), 0.0f));
	CHECK(Near(WayOf(0.0f, -10.0f, 0.0f), 0.5f));
	CHECK(Near(WayOf(10.0f, 0.0f, 0.0f), 0.25f));
	CHECK(Near(WayOf(-10.0f, 0.0f, 0.0f), 0.75f));
	// Facing east, a step north is a step to the left.
	CHECK(Near(WayOf(0.0f, 10.0f, pi / 2.0f), 0.75f));
	// Too short, or not a number: none.
	CHECK(WayOf(0.1f, 0.1f, 0.0f) == -1.0f);
	CHECK(WayOf(std::numeric_limits<float>::quiet_NaN(), 10.0f, 0.0f) == -1.0f);
}

TEST("graph channels: the way a body's own-frame step went, with no heading taken off it again")
{
	using GraphChannels::LocalWayOf;
	// +y is ahead and +x the right, whichever way the body faces.
	CHECK(Near(LocalWayOf(0.0f, 10.0f), 0.0f));
	CHECK(Near(LocalWayOf(0.0f, -10.0f), 0.5f));
	CHECK(Near(LocalWayOf(10.0f, 0.0f), 0.25f));
	CHECK(Near(LocalWayOf(-10.0f, 0.0f), 0.75f));
	CHECK(Near(LocalWayOf(-7.0f, -7.0f), 0.625f));
	CHECK(LocalWayOf(0.1f, -0.1f) == -1.0f);
}
