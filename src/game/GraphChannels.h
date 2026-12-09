#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string_view>

// How the engine feeds an actor's locomotion graph its Speed and Direction (Fallout4.exe 1.11.240, read in the
// disassembly; ids from the Address Library): not from what is written to the graph, but from two bound channels that
// overwrite both variables on every animation update.
//   - BSTAnimationGraphDataChannel<Actor, float, ActorDirectionChannel> (vtable id 867459; its update 0x140CC3930 calls the
//     poll 0x140DF3C40) writes Direction = the actor's process's movement direction, MiddleHighProcessData::rotation.z
//     (+0xC0, radians against its facing; read by 0x140CA69E0 -> 0x140D355A0), wrapped into [0, 2 pi) and divided by 2 pi:
//     a turn, 0 forward, 0.25 right, 0.5 back, 0.75 left.
//   - ...<Actor, float, ActorSpeedChannel> (vtable id 163062; update 0x140CC3B10, poll 0x140DF3710) writes Speed from the
//     process's MiddleHighProcessData::desiredSpeed (+0x428; 0x140CA69A0 -> 0x140D35500) over a scale it took as it was
//     bound (1 on the rig's stand-ins: speedRead was the speed fed).
// A channel (0x30 bytes) keeps what it last wrote at +0x18 (the value the graph is given) and its poll's state at +0x20: the
// last value (a float), then the Direction channel's last freeze flag (a byte) or the Speed channel's scale (a float); its
// actor at +0x28 (Puppets' ChannelView).
// Each keeps its last value, and writes that over ours again, while something holds it (the polls, read in full):
//   - the process's HighProcessData::freezeGraphLocomotionChannels (+0x58C, read by 0x140CA5760 -> 0x140D0DC00) holds both.
//     Its only writer in the game (a search of the whole exe for calls to its setters and for stores to +0x58C finds besides
//     it only a save-game load) is IMovementMotionDrivenControl slot 8 (0x140DC84E0: the flag = !its argument), which the
//     movement controller's animation-driven agents (MovementHandlerAgentAnimationDriven and its graph-driven twin, in
//     MovementControllerNPC) call with false as they take over the body's movement (0x1403E5280 / 0x1403E614E) and with
//     true as they hand back (0x1403E5320 / 0x1403E61ED), while the body is walked by its clip's root motion;
//   - the graph's own bFreezeSpeedUpdate holds Speed, and its bFreezeDirectionUpdate holds Direction from the second update
//     it is set on (the first takes one fresh value). Actor graph variable cache ids 4 and 2 (the cache's names are built
//     at 0x1401534D4). A stand-in's graph has bFreezeSpeedUpdate but no bFreezeDirectionUpdate (the probe, every row): its
//     Direction channel is held by the process's flag alone.
// The Direction poll also queues the engine's ActionMoveForward (0x63) or ActionMoveBackward (0x64) when the graph's
// iSyncForwardState disagrees with the Direction it wrote, and ActionMoveLeft or Right (0x65, 0x66) when the Direction
// crosses between the right half and the left (MoveActionsFor), into the process's queue (0x140CFE9D0), which the actor's
// IPostAnimationChannelUpdateFunctor (Actor+0x168, slot 1: 0x140CB3080 -> 0x140CFEAA0) performs after the channels have
// run. A held channel queues none. A stand-in's graph has no iSyncForwardState (the probe), so the engine never queues it
// a forward or backward action. (The Speed poll likewise queues the engine's move start and stop, 0x5E and 0x5F, across
// 5 u/s.)
// An Actor's reads of a graph variable (by name or by cache id) go through its process's BSAnimationGraphVariableCache
// (MiddleHighProcessData+0x260): pointers into the graph's own values, so the probe reads what the graph holds.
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
// through on the same frame; on just those frames the engine walked the body (the probe's engAsked) and not on any other.
// Both channels held at the standing values they last read, and with no bFreezeDirectionUpdate in the graph only the
// process's flag holds both: an animation-driven agent's. Taking that flag off every update (and the graph's freeze
// variables false), the rig the same night, made it worse: Direction 0 and Speed 0 read back on every row, forward too,
// with the flag found clear as each update began (ours: cleared at the end of the one before, so that column told
// nothing). The agent set it again between our update and the channels' poll on every frame: clearing an agent's hold
// behind its back had it take the body over again (its activation, its hand-back and 0x140DC8500 read the flag; which call
// re-ran it is not read). Which way of getting the legs to the graph works is tried by mode (Legs, dev: puppetlegs), all in
// one rig session; the probe reads the flag and the channels' outputs just after the channels ran (Puppets' functor hook).
//
// Written after the channels ran (kPost), the graph read Direction 0.5 and the speed on every back frame, and the strafes
// looked right; going back still drew a forward run sliding back (the rig, 2026-11-29 night). The race's graph says why
// (Actors\Character\Behaviors\WeaponBehavior.hkx, the weapon-out locomotion every human's RaiderProject loads, read
// from the game's own Animations archive): each of its locomotion state machines (walk, run, walk-run blend, sneak walk
// and sneak run, ready and relaxed) has a Forward and a Backward state. The Forward state's directional blend (bound to
// Direction) holds forward, forward-right, right, a forward-facing back-right and forward-left clips, so no Direction
// plays a backpedal there; the Backward state's holds back-right, back, back-left, left and a backward-facing
// forward-left. The only ways between them are the events moveBackward (Forward to Backward) and moveForward (back), and
// each machine starts in the state its iSyncDirection names (0 Forward, 1 Backward) whenever it is entered again (a
// move start, a gait change, a landing). Nothing in the graph raises either event or writes iSyncDirection (its only
// Direction-driven events are moveStartRight and moveStartLeft, from an EventsFromRange modifier enabled by
// bSyncDirection = iSyncIdleLocomotion && !bAnimationDriven: why a strafe came through), neither name is in the game's
// executable, and the plugins' only idles that send them (under ActionMoveForward and ActionMoveBackward) are creatures'
// (brahmin, mole rat, yao guai, bloodbug, radstag, dogmeat; DLC: hermit crab, fog crawler, swarm). And the engine's
// Direction poll queues those actions only for a graph with an iSyncForwardState, which this graph has none of. So kEvents
// tells the graph itself: iSyncDirection set every update before a move start, so a machine entered again starts the right
// way, and MOVE_BACKWARD_EVENT or MOVE_FORWARD_EVENT sent as the Direction crosses between the halves (with the poll's
// band: BackwardFor), again every WAY_RETELL while it moves. The dev probe (GraphProbe, `legsprobe`) logs every event our
// player's graph and a stand-in's get: the rig read which events take ours to its Backward state with it (below).
namespace GraphChannels
{
	inline constexpr float TURN = 2.0f * std::numbers::pi_v<float>;

	// How a puppet's legs' Speed and Direction are got to its graph; every mode feeds its process's fields (the channels'
	// inputs) as kProcess does. Dev: puppetlegs. kEvents is the default (the rig, 2026-11-29: the strafes look right with
	// kPost, and kEvents adds the backpedal).
	enum class Legs : std::uint8_t
	{
		kProcess,  // only the process's fields (desiredSpeed, rotation.z): a held channel writes its last value (50c448829)
		kThaw,     // ... and the holds taken off every update: the flag and the graph's freeze variables (a4c3feb28)
		kChannel,  // ... and each channel's kept value and output set to ours every update, so held or not it writes ours
		kPost,     // ... and the graph's Speed and Direction written right after the channels ran (the post-channel functor)
		kAction,   // ... and the engine's ActionMoveForward/Backward/Left/Right queued as the Direction crosses, as its poll would
		kAll,      // kChannel, kPost and kAction together
		kEvents,   // kPost, and the graph's Forward or Backward locomotion told by its own iSyncDirection and move events
	};
	inline constexpr std::array<std::string_view, 7> LEGS_NAMES{ "process", "thaw", "channel", "post", "action", "all", "events" };

	[[nodiscard]] constexpr std::string_view NameOf(Legs a_legs)
	{
		const auto i = static_cast<std::size_t>(a_legs);
		return i < LEGS_NAMES.size() ? LEGS_NAMES[i] : std::string_view{ "?" };
	}

	[[nodiscard]] constexpr std::optional<Legs> LegsNamed(std::string_view a_name)
	{
		for (std::size_t i = 0; i < LEGS_NAMES.size(); ++i) {
			if (LEGS_NAMES[i] == a_name) {
				return static_cast<Legs>(i);
			}
		}
		return std::nullopt;
	}

	[[nodiscard]] constexpr bool Thaws(Legs a_legs) { return a_legs == Legs::kThaw; }
	[[nodiscard]] constexpr bool KeepsChannels(Legs a_legs) { return a_legs == Legs::kChannel || a_legs == Legs::kAll; }
	[[nodiscard]] constexpr bool WritesAfterChannels(Legs a_legs) { return a_legs == Legs::kPost || a_legs == Legs::kAll || a_legs == Legs::kEvents; }
	[[nodiscard]] constexpr bool QueuesActions(Legs a_legs) { return a_legs == Legs::kAction || a_legs == Legs::kAll; }
	[[nodiscard]] constexpr bool TellsForwardBack(Legs a_legs) { return a_legs == Legs::kEvents; }

	// The human weapon graph's own names for its Forward and Backward locomotion (kEvents; the comment above). The rig's
	// legsprobe (2026-11-29): our player's graph backpedals on runbackstart (its RunBack state) and runs on runForwardStart;
	// it never gets moveBackward or moveForward, and a stand-in's graph refused both.
	inline constexpr std::string_view MOVE_FORWARD_EVENT = "runForwardStart";
	inline constexpr std::string_view MOVE_BACKWARD_EVENT = "runbackstart";
	inline constexpr std::string_view SYNC_DIRECTION_VARIABLE = "iSyncDirection";  // 0 Forward, 1 Backward, as a machine is entered
	inline constexpr float            WAY_RETELL_SECONDS = 1.0f;                     // going forward, the event sent again this often

	// Whether the way is told on this update (kEvents; while it moves, not in the air and not crouched: Puppets): going back,
	// on every update; going forward, as it crosses over from back (a_toldBackward: the way last told) and every
	// WAY_RETELL_SECONDS (a_retellDue). Whatever iSyncDirection says, every way into the Run enters its Forward state: a
	// set-off, a gait event (runStart after walkStart, a resync's), a jump's end 0.15 to 0.3 s after jumpLand (the rig's
	// legsprobe, 2026-11-29; our player's graph lands straight into RunBack), and a set-off out of the weapon-drawn relaxed
	// idle that the drive learns of a frame late (MoveSync::SET_OFF_CHECK); a draw mid-move or the end of a stagger or a
	// get-up enters it again too. Told only after those, each one missed left the legs in a forward run going back until the
	// next retell (the landing's 0.38 s, the gait change's 0.99 s, issue #711's 0.2 to 0.45 s). The Backward state refuses
	// MOVE_BACKWARD_EVENT (every retell in RunBack on the rig: taken=0), as do the walk, a jump and the idles; only the
	// Forward one takes it. So telling it on every update going back costs a refused event, and puts any of those right on
	// the update after it.
	[[nodiscard]] constexpr bool TellWay(bool a_backward, bool a_toldBackward, bool a_retellDue)
	{
		return a_backward || a_backward != a_toldBackward || a_retellDue;
	}

	// The engine's move actions, as its process's action queue takes them.
	inline constexpr std::int32_t ACTION_MOVE_FORWARD = 0x63;
	inline constexpr std::int32_t ACTION_MOVE_BACKWARD = 0x64;
	inline constexpr std::int32_t ACTION_MOVE_LEFT = 0x65;
	inline constexpr std::int32_t ACTION_MOVE_RIGHT = 0x66;
	inline constexpr float        ACTION_FAST = 5.0f;  // u/s: faster, a backward state keeps the wider band (the poll's -0.025)

	struct MoveActions
	{
		std::int32_t forwardBack = -1;  // ACTION_MOVE_FORWARD or _BACKWARD to queue, -1 none
		std::int32_t side = -1;         // ACTION_MOVE_LEFT or _RIGHT, -1 none
		bool         backward = false;  // the state after them (what the graph's iSyncForwardState would say: true backward)
	};

	// What the engine's Direction poll (0x140DF3C40) queues for a Direction going from a_before to a_now (turns), a graph in
	// its backward locomotion when a_backward, moving faster than ACTION_FAST when a_fast: forward or backward when the
	// Direction's half (forward within 0.25 of 0, give or take 0.025 so a state moving fast keeps itself) disagrees with the
	// state; left or right when it crosses between (0, 0.5] and the rest.
	[[nodiscard]] constexpr MoveActions MoveActionsFor(bool a_backward, bool a_fast, float a_before, float a_now)
	{
		MoveActions out;
		const float band = (a_backward && a_fast ? -1.0f : 1.0f) * 0.025f;
		const bool  forward = a_now < 0.25f + band || a_now + 1.1920929e-07f >= 0.75f - band;
		out.backward = a_backward;
		if (forward == a_backward) {
			out.forwardBack = forward ? ACTION_MOVE_FORWARD : ACTION_MOVE_BACKWARD;
			out.backward = !forward;
		}
		const bool rightBefore = a_before > 0.0f && a_before <= 0.5f;
		const bool rightNow = a_now > 0.0f && a_now <= 0.5f;
		if (rightBefore != rightNow) {
			out.side = rightNow ? ACTION_MOVE_RIGHT : ACTION_MOVE_LEFT;
		}
		return out;
	}

	// Whether a graph whose locomotion was last told a_backward is to be in its Backward state (kEvents): only while it moves
	// (a_moving), by the Direction a_direction with the engine's Direction poll's band (MoveActionsFor), a_fast over
	// ACTION_FAST. Standing, Forward: its next start is told afresh.
	[[nodiscard]] constexpr bool BackwardFor(bool a_backward, bool a_moving, bool a_fast, float a_direction)
	{
		return a_moving && MoveActionsFor(a_backward, a_fast, a_direction, a_direction).backward;
	}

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

	// The way a step (a_dx, a_dy, world units) went against a_heading (radians, the engine's: 0 north, clockwise), as a turn
	// in [0, 1) like the Direction channel's; -1 for a step under a_least long. The way the engine walked the body tells the
	// clip it played: a backward clip's root motion goes back. The engine's own movement calls give their steps in the
	// actor's frame already (LocalWayOf).
	[[nodiscard]] inline float WayOf(float a_dx, float a_dy, float a_heading, float a_least = 0.5f)
	{
		if (!std::isfinite(a_dx) || !std::isfinite(a_dy) || !std::isfinite(a_heading) || std::hypot(a_dx, a_dy) < a_least) {
			return -1.0f;
		}
		float turn = (std::atan2(a_dx, a_dy) - a_heading) / TURN;
		turn -= std::floor(turn);
		return turn >= 1.0f ? 0.0f : turn;
	}

	// The way a step the engine asked of an actor (Actor::ApplyMovementDelta's delta: in the actor's own frame, +y ahead,
	// +x to its right) went, as a turn like the Direction channel's; -1 for a step under a_least. The probe's engWay: taking
	// the heading off again gave the Direction fed less the heading on every row (the rig, 2026-11-29).
	[[nodiscard]] inline float LocalWayOf(float a_dx, float a_dy, float a_least = 0.5f)
	{
		return WayOf(a_dx, a_dy, 0.0f, a_least);
	}
}
