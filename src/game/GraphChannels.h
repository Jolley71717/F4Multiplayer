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
// Each keeps the value it last wrote, and writes that over ours again, while something holds it (the polls, read in full):
//   - the process's HighProcessData::freezeGraphLocomotionChannels (+0x58C, read by 0x140CA5760 -> 0x140D0DC00) holds both.
//     The movement controller's animation-driven agents (MovementHandlerAgentAnimationDriven and its graph-driven twin, in
//     MovementControllerNPC) set it as they take over the body's movement (IMovementMotionDrivenControl slot 8, 0x140DC84E0)
//     and clear it only as they hand back, while the body is walked by its clip's root motion (Actor::ApplyMovementDelta);
//   - the graph's own bFreezeSpeedUpdate holds Speed, and its bFreezeDirectionUpdate holds Direction from the second update
//     it is set on (the first takes one fresh value). Actor graph variable cache ids 4 and 2 (the cache's names are built
//     at 0x1401534D4); the graph sets them in states that keep the legs' speed or way, a start or a pivot.
// The Direction poll also queues the engine's ActionMoveForward or ActionMoveBackward (left, right) when the graph's
// iSyncForwardState disagrees with the Direction it wrote, run after the channels (IPostAnimationChannelUpdateFunctor):
// how a graph is switched between its forward and its backward locomotion. A held channel queues none.
// The engine's own root-motion mover (Actor::ApplyMovementDelta, vtable 0xAD) writes the same two process fields as its
// "motion feedback" (0x140D35520 speed, 0x140D355C0 direction), from how the body moved under the clip it plays.
//
// So a stand-in told Direction 0.5 by SetGraphVariableFloat ran forward anyway: its process's rotation.z stayed 0 (no AI
// sets it, and the feedback of a forward clip's root motion is forward), and the channel wrote 0 over ours before the graph
// stepped. The rig saw a forward run sliding backwards (the probe's Direction read back, before ours was written, was 0 on
// every moving frame of every trace). A puppet's legs are told through those process fields (Puppets::UpdateHook), and
// what the feedback writes over them is put back (Puppets::ApplyMovementDeltaHook).
//
// Fed so, a strafe reached the graph but going back did not (the rig, 2026-11-29 evening): fed 0.5 and 236 u/s, the graph
// read back Direction 0 and Speed 0 on every frame of the back leg, and on the first 1.3 s of the strafe before both came
// through on the same frame; on just those frames the engine walked the body by root motion (the probe's engAsked) and
// not on any other. Both channels held at the standing values they last read: an animation-driven agent's hold (or the
// graph's freeze variables, the same frames). A puppet's legs are its friend's, whose own graph's holds are in the
// Direction and speed they send, so a puppet whose legs we drive is held by none of them: every update clears the
// process's hold and the graph's two freeze variables (Puppets::Thaw).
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

	// Whether the Direction channel keeps its last value (and writes that over the graph's Direction) on a poll, as 0x140DF3C40
	// decides: the graph's bFreezeDirectionUpdate (a_freeze) holds it from its second poll on (a_freezeBefore: the flag the
	// last poll saw), and without it the process's freezeGraphLocomotionChannels (a_channelsFrozen) holds it.
	[[nodiscard]] constexpr bool DirectionHeld(bool a_channelsFrozen, bool a_freeze, bool a_freezeBefore)
	{
		return a_freeze ? a_freezeBefore : a_channelsFrozen;
	}

	// Whether the Speed channel keeps its last value, as 0x140DF3710 decides: the process's freezeGraphLocomotionChannels or
	// the graph's bFreezeSpeedUpdate.
	[[nodiscard]] constexpr bool SpeedHeld(bool a_channelsFrozen, bool a_freeze)
	{
		return a_channelsFrozen || a_freeze;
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
