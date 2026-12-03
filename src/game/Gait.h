#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "game/MoveSync.h"

// Walk or run for a humanoid puppet (a friend's stand-in, a mirrored person). The humanoid graph does not pick
// its gait by Speed: MTLocomotionBlend_SM (weapon away) leaves Walk for Run, and comes back, only on the
// events "Run" and "Walk" (the jog's, if it has one, is not known: see Event), and the weapon-drawn
// locomotion on "walkStart"/"runStart". The engine's AI movement sends
// them from the AnimationSpeedInfo data; with the AI off nothing did, so a stand-in moving at a run's pace
// played the walk cycle (its animation speed read 88 where the player's own read 373). Each clip then plays at
// speed over its own pace (WalkSpeedMult, RunSpeedMult and the weapon-drawn ones), as the engine's contour
// does, so the feet match the ground. A player walks (about 90 to 130 units/s) or runs (373, a sprint more):
// the graph's jog is left out. Kept free of the game so it can be tested.
namespace Gait
{
	// The values are the weapon-away graph's states (its sync variable, iSyncLocomotionSpeed). A stand-in never
	// jogs (Pick leaves it out); a mirrored person jogs when its owner's graph does (MirrorGait.h).
	enum class Kind : std::uint8_t
	{
		kWalk = 0,
		kJog = 1,
		kRun = 2,
	};

	// The clips' own paces, units/second (AnimationSpeedInfo for MTBehavior.hkb/MTDefault and
	// WeaponBehavior.hkb/RifleReady_SM).
	inline constexpr float WALK_CLIP = 92.4f;
	inline constexpr float RUN_CLIP = 373.0f;
	inline constexpr float WEAPON_WALK_CLIP = 133.5f;
	inline constexpr float WEAPON_RUN_CLIP = 360.0f;

	// A walk turns into a run above RUN_UP, and a run back into a walk below RUN_DOWN: well clear of a walk's
	// pace, and far enough apart that a speed wavering between them keeps the gait it has.
	inline constexpr float RUN_UP = 200.0f;
	inline constexpr float RUN_DOWN = 160.0f;

	// The speed the gait and the playback go by: the owner's reported speed, smoothed over about TAU seconds. A
	// slow game's reports swing from frame to frame (live, a 16 fps friend running read 88 to 747 units/s, 350
	// on average), which switched the gait back and forth.
	inline constexpr float TAU = 0.4f;

	// The speed a state carries. The owner's own animation speed (MiddleHighProcessData::animationSpeed: what
	// its legs play, live a steady 373 running, 92.6 walking, 500 sprinting and 0 standing, however unevenly the
	// owner's frames come) while it has one. The distance covered since the last sample only when it has none
	// (no process data, or moved by a script, a lift or a vehicle with its legs still): over uneven frames that
	// read 88 to 747 for a steady run.
	constexpr float Reported(float a_animationSpeed, float a_travelled)
	{
		return a_animationSpeed > 0.0f ? a_animationSpeed : a_travelled;
	}
	inline float Smooth(float a_previous, float a_speed, float a_seconds)
	{
		const float keep = std::exp(-std::clamp(a_seconds, 0.0f, 0.25f) / TAU);
		return a_previous * keep + a_speed * (1.0f - keep);
	}

	// Smooth, but from the speed itself when the smoothed speed says the friend was standing (below STANDING): it
	// decays toward 0 there, and a run that set off from it played its clips at the slowest rate (MIN_PLAYBACK)
	// for most of a second while the body already moved at full pace. Judged by the speed, not by whether the
	// graph took a moveStart, which it may refuse for a while with the friend running.
	inline constexpr float STANDING = 25.0f;  // MoveSync::START
	inline float Smoothed(float a_previous, float a_speed, float a_seconds)
	{
		return Smooth(a_previous < STANDING ? a_speed : a_previous, a_speed, a_seconds);
	}

	constexpr Kind Pick(float a_speed, Kind a_current)
	{
		return a_speed > (a_current == Kind::kRun ? RUN_DOWN : RUN_UP) ? Kind::kRun : Kind::kWalk;
	}

	// The owner's own gait, sent with every state as its ActorState::moveMode (live: 0x66 walking, 0xA6
	// running, 0x1A6 sprinting, 0 standing; the low bits are the direction). What the owner's game plays, so
	// it goes before the speed, which a slow game reports unevenly. A sprint is the run played faster. With
	// none of the bits (an older build, a mirrored NPC moved by a script) the gait goes by the speed. The running
	// bit alone is the run toggle, set at a walk's pace too: a stand-in's goes through WalkPace first.
	inline constexpr std::uint16_t MOVE_WALKING = 0x40;
	inline constexpr std::uint16_t MOVE_RUNNING = 0x80;
	inline constexpr std::uint16_t MOVE_SPRINTING = 0x100;
	constexpr Kind Pick(float a_speed, Kind a_current, std::uint16_t a_moveMode)
	{
		if (a_moveMode & (MOVE_RUNNING | MOVE_SPRINTING)) {
			return Kind::kRun;
		}
		if (a_moveMode & MOVE_WALKING) {
			return Kind::kWalk;
		}
		return Pick(a_speed, a_current);
	}

	// The running bit is the owner's run toggle, not what their legs play (public issue #703): a friend whose stick is
	// pushed gently, or who walks the run off some other way, goes at a walk's pace with the bit still set, and their
	// own legs walk. Played as the bit said, their stand-in ran in slow motion. So, with the bit set and neither the
	// walking nor the sprinting bit, a stand-in walks once its friend has gone at a walk's pace (under WALK_PACE, by
	// the speed sent and the smoothed one both) for WALK_HOLD seconds, and runs again as soon as either goes over
	// RUN_PACE. The hold keeps a run's start a run (its first speeds read 70 to 190 before 350, live) and the gap
	// between the two paces keeps a speed wavering at one of them from flickering the gait. The paces sit between a
	// walk's (90 to 135, weapon out the most) and the slowest run seen (a sneak's run, 200 to 209 live; a backward
	// run 236; power armor's 312). A state with no running bit is left as it came: the walking bit walks, the
	// sprinting bit runs, none goes by the speed (Pick). Applied to a stand-in's moveMode before Pick, so a friend's
	// game sends nothing new.
	inline constexpr float WALK_PACE = 150.0f;
	inline constexpr float RUN_PACE = 175.0f;
	inline constexpr float WALK_HOLD = 0.2f;
	struct WalkPace
	{
		float slowFor = 0.0f;  // seconds at a walk's pace with the running bit, while moving
		bool  walks = false;   // the running bit is taken as a walk

		// The moveMode the gait goes by: a_moveMode, or with the running bit swapped for the walking one while the friend
		// goes at a walk's pace. a_speed: the sent speed; a_smoothed: Smoothed's; a_seconds: since the last call.
		std::uint16_t Filter(std::uint16_t a_moveMode, float a_speed, float a_smoothed, float a_seconds)
		{
			const bool runningOnly = (a_moveMode & MOVE_RUNNING) != 0 && (a_moveMode & (MOVE_WALKING | MOVE_SPRINTING)) == 0;
			if (!runningOnly || a_speed <= STANDING) {
				// Standing, or the bits say it plainly: the next set-off starts from a run, as the bit says.
				slowFor = 0.0f;
				walks = false;
				return a_moveMode;
			}
			const float pace = std::max(a_speed, a_smoothed);
			if (pace > RUN_PACE) {
				slowFor = 0.0f;
				walks = false;
			} else if (pace < WALK_PACE) {
				slowFor += std::clamp(a_seconds, 0.0f, 0.25f);
				walks = walks || slowFor >= WALK_HOLD;
			} else {
				slowFor = 0.0f;  // between the two: the gait it has
			}
			return walks ? static_cast<std::uint16_t>((a_moveMode & ~MOVE_RUNNING) | MOVE_WALKING) : a_moveMode;
		}
	};

	// A clip's playback rate for a speed: the engine's own (speed over the clip's pace), held to a range
	// that still looks like the gait (a sprint plays the run at most 1.6 times as fast).
	inline constexpr float MIN_PLAYBACK = 0.5f;
	inline constexpr float MAX_PLAYBACK = 1.6f;
	constexpr float Playback(float a_speed, float a_clip)
	{
		return std::clamp(a_speed / a_clip, MIN_PLAYBACK, MAX_PLAYBACK);
	}

	// The weapon-away graph's event, and the value of its sync variable, which picks the state a moveStart
	// enters. A jog has no event (null): the sync variable, set first, enters it at a start, and a change
	// into the jog while moving waits for the next start. "Jog" was a guess that nothing names (not the
	// engine's headers, not a reading of the graph), where "Run" is seen to be taken; and "Walk" in its
	// place, sent right after the start as every gait's event is, would pull a copy out of the jog its
	// start entered.
	constexpr const char* Event(Kind a_gait)
	{
		return a_gait == Kind::kRun ? "Run" : a_gait == Kind::kWalk ? "Walk" : nullptr;
	}
	constexpr std::int32_t SyncValue(Kind a_gait)
	{
		return static_cast<std::int32_t>(a_gait);
	}

	// The weapon-drawn graph's (iLocomotionSpeedState 0 and 1). It has no jog; a jog is nearer its run.
	constexpr const char* WeaponEvent(Kind a_gait)
	{
		return a_gait == Kind::kWalk ? "walkStart" : "runStart";
	}
	constexpr std::int32_t WeaponState(Kind a_gait)
	{
		return a_gait == Kind::kWalk ? 0 : 1;
	}

	// The weapon-drawn graph's sneak (SneakWPNLocomotion_SM), walk or run: its start state by the sync variable
	// iSyncSneakWalkRun (0 walk, 1 run, as WeaponState), and while moving these events. The weapon-away sneak has
	// one locomotion, a blend by Speed, and needs neither.
	constexpr const char* SneakEvent(Kind a_gait)
	{
		return a_gait == Kind::kWalk ? "sneakWalkStart" : "sneakRunStart";
	}

	// The Speed a moving humanoid's graph is fed. The weapon-away sneak's locomotion (MTBehavior's
	// MTSneakLocomotionBlend, "SneakForward") and its set-off (MT_SneakLocoEnterBlend) are synced blends by Speed
	// whose slowest child plays the walk at a twentieth of its rate: under about 100 the legs all but stop while the
	// body moves on (a stand-in fed 60 gave one foot event in 15 s, its owner one a second). The owner's own graph is
	// not fed the speed it reports (MiddleHighProcessData::animationSpeed, which in a third-person sneak is the ground
	// its clips cover): on the rig, crouched with the weapon away in third person, its graph's Speed against the speed
	// it reported was 99 at 27, 122.7 at 57, 199.7 at 155 and 205 at 167, a straight line (SNEAK_BASE + SNEAK_SLOPE x
	// the reported speed). So a crouched stand-in with its weapon away is fed what its owner's graph plays at that pace,
	// and its feet keep to the ground as its owner's do: in first person, where the owner moves faster at the same
	// stick (98 after a holster mid-walk, against 57 in third person), the same line gives 154. Every other
	// locomotion's Speed is the reported speed as before: the standing weapon-away walk, run and jog pick their clip by
	// a sync variable, and the weapon-drawn walk and run, standing or crouched, blend from 80 with no slowed child (the
	// owner's own graph is fed the reported speed there: 79.6 crouched with a pistol drawn, both feet a second).
	// The line holds from the pace a stand-in sets off at (MoveSync::START) up: under it a stand-in is not set off, or is
	// slowing to a stop (it stops under MoveSync::STOP), and is fed the reported speed as before, never more, so its legs
	// do not quicken as it comes to a stand.
	inline constexpr float SNEAK_BASE = 78.6f;
	inline constexpr float SNEAK_SLOPE = 0.768f;
	constexpr float GraphSpeed(float a_speed, bool a_ownersSneak)
	{
		return a_ownersSneak && a_speed >= MoveSync::START ? SNEAK_BASE + SNEAK_SLOPE * a_speed : a_speed;
	}

	// Whether a humanoid's graph is fed its owner's sneak Speed (GraphSpeed): a friend's stand-in, out of power armor,
	// crouched with its weapon away. The line was measured only there, on a player in third person out of power armor:
	// a mirrored NPC (NpcSync's kSneaking; its owner's game feeds its graph what the engine's AI does) and a stand-in in
	// power armor (the power armor's own graph) are fed the reported speed as before.
	constexpr bool OwnersSneak(bool a_playerStandIn, bool a_inPowerArmor, bool a_humanoid, bool a_sneaking, bool a_weaponAway)
	{
		return a_playerStandIn && !a_inPowerArmor && a_humanoid && a_sneaking && a_weaponAway;
	}

	// Whether the gait's events go this frame: while moving, when the gait changed, when the graph has just
	// started moving (a moveStart enters by the sync variable, which a graph that was moving before may have
	// kept), or when the graph was found out of step and told again (a jump, a stagger or a weapon change put
	// it back in its walk). Not every frame: an event to the state the graph is in could start its cycle over.
	constexpr bool Send(bool a_moving, bool a_wasMoving, Kind a_gait, Kind a_previous, bool a_resent)
	{
		return a_moving && (a_gait != a_previous || !a_wasMoving || a_resent);
	}
}
