#pragma once

#include <cmath>
#include <numbers>

// How the engine feeds an actor's locomotion graph its Speed and Direction (Fallout4.exe 1.11.240, read in the
// disassembly; ids from the Address Library): not from what is written to the graph, but from two bound channels that
// overwrite both variables on every animation update.
//   - BSTAnimationGraphDataChannel<Actor, float, ActorDirectionChannel> (vtable id 867459; its poll 0x140DF3C40) writes
//     Direction = the actor's process's movement direction, MiddleHighProcessData::rotation.z (+0xC0, radians against
//     its facing; read by 0x140CA69E0 -> 0x140D355A0), wrapped into [0, 2 pi) and divided by 2 pi: a turn, 0 forward,
//     0.25 right, 0.5 back, 0.75 left.
//   - ...<Actor, float, ActorSpeedChannel> (vtable id 163062; its poll 0x140DF3710) writes Speed from the process's
//     MiddleHighProcessData::desiredSpeed (+0x428; 0x140CA69A0 -> 0x140D35500).
// Both keep their last value while the process says the actor is animation driven, or (Direction) a graph flag holds it.
// The engine's own root-motion mover (Actor::ApplyMovementDelta, vtable 0xAD) writes the same two process fields as its
// "motion feedback" (0x140D35520 speed, 0x140D355C0 direction), from how the body moved under the clip it plays.
//
// So a stand-in told Direction 0.5 by SetGraphVariableFloat ran forward anyway: its process's rotation.z stayed 0 (no AI
// sets it, and the feedback of a forward clip's root motion is forward), and the channel wrote 0 over ours before the graph
// stepped. The rig saw a forward run sliding backwards (the probe's Direction read back, before ours was written, was 0 on
// every moving frame of every trace). A puppet's legs are told through those process fields (Puppets::UpdateHook), and
// what the feedback writes over them is put back (Puppets::ApplyMovementDeltaHook).
namespace GraphChannels
{
	inline constexpr float TURN = 2.0f * std::numbers::pi_v<float>;

	// The process's movement direction (radians, in [0, 2 pi)) that the Direction channel turns into a_direction (a turn).
	[[nodiscard]] inline float AngleOf(float a_direction)
	{
		if (!std::isfinite(a_direction)) {
			return 0.0f;
		}
		float turn = a_direction - std::floor(a_direction);
		if (turn >= 1.0f) {
			turn = 0.0f;
		}
		return turn * TURN;
	}

	// What the Direction channel writes for a process direction a_angle (radians), as the engine computes it: wrapped into
	// [0, 2 pi) and divided by 2 pi.
	[[nodiscard]] inline float DirectionOf(float a_angle)
	{
		if (!std::isfinite(a_angle)) {
			return 0.0f;
		}
		float angle = a_angle;
		if (angle > TURN) {
			angle = std::fmod(angle, TURN);
		} else if (angle < 0.0f) {
			angle = std::fmod(angle, TURN) + TURN;
		}
		return angle / TURN;
	}
}
