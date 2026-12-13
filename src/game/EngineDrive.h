#pragma once

#include "game/MotionDrive.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

// A live puppet moved by the engine's own movement step, the way Fallout 4 (1.11.240) moves any NPC (dev: puppetdrive move
// on; off by default, docs/DESIGN.md "Engine-driven movement"). Each actor's per-frame job (+DB9C00, ID 2234149) runs the
// movement step +C66160 -> +C66910 (ID 2229759): the movement controller (Actor+0x318, slot 7) gives a speed, a movement
// direction and a turn; +D35520 (ID 2232365) and +D355C0 (ID 2232369) write the speed and direction into the process
// (MiddleHighProcessData +0x428 and +0xC0) for the graph's channels; and Actor::ApplyMovementDelta (vtable 0xAD, +CAB070)
// turns the actor by the turn and hands the delta to Actor_Move (+C76FE0), which gives the character controller the
// velocity delta / dt (+1896010): the physics step carries the body with collision, step-up, ground and gravity, and its
// end (bhkCharacterMoveFinishEvent, Actor's sink +CAC7D0) writes where it got to. Our update's Actor::SetPosition (vtable
// 0xCA, +C60B50) is the teleport path instead: it warps the controller and zeroes its velocity, every frame.
//
// So for a puppet in this mode the movement step is ours: its step this frame is the path's velocity times the time since
// its last step, plus a bounded part of how far the engine's body is off the path (Plan), turned into the actor's own frame
// (ToLocal), and handed to the engine's ApplyMovementDelta with the turn to its path's heading. Placed (SetPosition) only
// past SNAP: further off than the body can be caught up with (a wall in our game the friend's lacks, a fall through), or
// after a stall. Kept free of the game so it can be tested.
namespace EngineDrive
{
	using Vec = MotionDrive::Vec;

	// The world step a_world in an actor's own frame for a_heading (radians, 0 along +y, a quarter turn along +x): +y ahead,
	// +x to its right, z up. Actor::ApplyMovementDelta (+CAB070) moves an actor in an unattached cell to position + M^T delta,
	// M the heading's matrix (+346FA0: rows (cos h, -sin h, 0), (sin h, cos h, 0), (0, 0, 1)); Actor_Move hands the same delta,
	// with the heading the turn was applied to first, to the character controller (+1896010). The inverse of ToWorld.
	[[nodiscard]] inline Vec ToLocal(const Vec& a_world, float a_heading)
	{
		const float c = std::cos(a_heading);
		const float s = std::sin(a_heading);
		return { a_world.x * c - a_world.y * s, a_world.x * s + a_world.y * c, a_world.z };
	}

	// An actor's own-frame step a_local in the world, as the engine moves it for a_heading (ToLocal).
	[[nodiscard]] inline Vec ToWorld(const Vec& a_local, float a_heading)
	{
		const float c = std::cos(a_heading);
		const float s = std::sin(a_heading);
		return { a_local.x * c + a_local.y * s, -a_local.x * s + a_local.y * c, a_local.z };
	}

	// The turn from heading a_from to a_to the short way round, in (-pi, pi]: the movement call's angle delta z.
	[[nodiscard]] inline float TurnBy(float a_from, float a_to)
	{
		constexpr float TWO_PI = 2.0f * std::numbers::pi_v<float>;
		if (!std::isfinite(a_from) || !std::isfinite(a_to)) {
			return 0.0f;
		}
		float turn = std::fmod(a_to - a_from, TWO_PI);
		if (turn <= -std::numbers::pi_v<float>) {
			turn += TWO_PI;
		} else if (turn > std::numbers::pi_v<float>) {
			turn -= TWO_PI;
		}
		return turn;
	}

	// The path's velocity eased toward a_path with half a_window as its time constant over a_dt (MotionDrive::Advance's
	// ease: its lag is the look-ahead window's lead), so a stamp's noise moves the body by a few percent, smoothly.
	[[nodiscard]] inline Vec Ease(const Vec& a_eased, const Vec& a_path, float a_dt, float a_window)
	{
		const float window = (std::max)(a_window, 0.001f);
		if (!(a_dt > 0.0f)) {
			return a_eased;
		}
		return a_eased + (a_path - a_eased) * (1.0f - std::exp(-a_dt / (window * 0.5f)));
	}

	struct Tuning  // starting values; the rig tunes them
	{
		float catchUp = 0.2f;       // s: the time constant what the body is off its path is caught up with
		float catchUpMax = 240.0f;  // u/s: the most that adds to its speed (a little over a walk)
		float snapXY = 128.0f;      // u: further off across the ground than this, it is put on its path
		float snapZ = 160.0f;       // u: ... or up or down (a fall through, a floor of the friend's we lack)
		float maxFrame = 0.25f;     // s: a longer gap since its last step is a stall: put there (MotionDrive::Tuning::maxFrame)
		float moving = 50.0f;       // u/s: faster than this a step never goes back against the velocity
		float noticed = 4.0f;       // u: off its path by at least this, the step counts as a correction
	};

	inline constexpr Tuning DEFAULT{};

	enum class Snap : std::uint8_t
	{
		kNone,
		kStall,  // no step for maxFrame
		kFar,    // off its path across the ground by more than snapXY
		kFarUp,  // ... or up or down by more than snapZ
	};

	[[nodiscard]] inline const char* Name(Snap a_snap)
	{
		switch (a_snap) {
		case Snap::kStall:
			return "stall";
		case Snap::kFar:
			return "far";
		case Snap::kFarUp:
			return "farUp";
		default:
			return "none";
		}
	}

	struct Step
	{
		Vec   delta;               // the world step the engine is asked to move the body by this frame
		Vec   velocity;            // delta over the frame's time: the way and speed the body is driven (its legs')
		float error = 0.0f;        // how far the body was off its path across the ground before the step
		float errorZ = 0.0f;       // ... and up or down
		Snap  snap = Snap::kNone;  // not kNone: put it on its path instead
		bool  corrected = false;   // it was off by at least Tuning::noticed
	};

	// One frame of a puppet the engine moves: a_found where the engine's body is (where the last physics step left it,
	// with no step of ours still to come: this runs in the movement step, before the physics step it feeds), a_target
	// where its path is now, a_velocity the path's (eased) velocity, a_dt the time since its last step (wall time: the
	// path is on it). With a_vertical (swimming: the controller in its swim state keeps the step's height, +1896010)
	// the step goes up and down too; else only across the ground, the character controller keeping it on our ground and
	// letting it fall (it drops a step's height in any other state). The step is the velocity's plus (1 - e^(-dt/catchUp))
	// of what it is off its path, no more than catchUpMax a second; running, it slows rather than stepping back.
	[[nodiscard]] inline Step Plan(const Vec& a_found, const Vec& a_target, const Vec& a_velocity, float a_dt, bool a_vertical, const Tuning& a_tuning = DEFAULT)
	{
		Step out;
		Vec  off = a_target - a_found;
		out.error = off.LengthXY();
		out.errorZ = std::abs(off.z);
		if (!std::isfinite(out.error) || !std::isfinite(out.errorZ)) {
			out.snap = Snap::kFar;
			return out;
		}
		if (a_dt > a_tuning.maxFrame) {
			out.snap = Snap::kStall;
			return out;
		}
		if (out.error > a_tuning.snapXY) {
			out.snap = Snap::kFar;
			return out;
		}
		if (out.errorZ > a_tuning.snapZ) {
			out.snap = Snap::kFarUp;
			return out;
		}
		out.corrected = (a_vertical ? off.Length() : out.error) >= a_tuning.noticed;
		if (!(a_dt > 0.0f)) {
			return out;  // a second step in one frame: nothing more to move
		}
		Vec velocity = a_velocity;
		if (!a_vertical) {
			velocity.z = 0.0f;
			off.z = 0.0f;
		}
		Vec         correction = off * (1.0f - std::exp(-a_dt / (std::max)(a_tuning.catchUp, 0.001f)));
		const float cap = a_tuning.catchUpMax * a_dt;
		if (const float length = correction.Length(); length > cap) {
			correction = correction * (cap / length);
		}
		Vec delta = velocity * a_dt + correction;
		if (const float speed = velocity.Length(); speed > a_tuning.moving) {
			const float along = delta.Dot(velocity) / speed;
			if (along < 0.0f) {
				delta = delta - velocity * (along / speed);
			}
		}
		if (!a_vertical) {
			delta.z = 0.0f;
		}
		out.delta = delta;
		out.velocity = delta * (1.0f / a_dt);
		return out;
	}

	// Whether a puppet's step this frame is the engine's (true) or our update puts it on its path as before (false): only
	// a live puppet our update drives (a target, not held for furniture, not lying down, not its own AI's turn, not a dead
	// mirror, not to be placed by its sender), already gliding in the space it is in, and with its friend on the ground
	// or in water: in the air the character controller drops a step's height (+1896010 keeps it only swimming or flying),
	// so a jump's arc is placed as today. Not while its graph drives it (Actor+0x43C bit 8, +C67430: the movement step
	// asks the movement call nothing then).
	struct Facts
	{
		bool live = false;          // a target, not held, not down, not the AI's turn, not dead
		bool gliding = false;       // the glide drive, not a placed state
		bool started = false;       // its glide started (MotionDrive::State::started) in the space it is in now
		bool airborne = false;      // its friend in the air by their states, or just landed (StandInMove::Air)
		bool animationDriven = false;
	};

	enum class Who : std::uint8_t
	{
		kEngine,   // the engine's movement step, with our step
		kOurs,     // our update places it (not one to drive, or not yet)
		kAir,      // ... its friend in the air
		kGraph,    // ... its graph drives it
	};

	[[nodiscard]] inline Who Decide(const Facts& a_facts)
	{
		if (!a_facts.live || !a_facts.gliding || !a_facts.started) {
			return Who::kOurs;
		}
		if (a_facts.airborne) {
			return Who::kAir;
		}
		if (a_facts.animationDriven) {
			return Who::kGraph;
		}
		return Who::kEngine;
	}

	// Swimming as the engine has it: ActorState's move mode bit 0x400 (+CEB320's test in +CA5F90, ID 2230399, and Actor::Update
	// +C648A0). Our update copies the friend's move mode; for a puppet the engine moves, the swim bit is left to +CA5F90, which
	// sets it and performs the swim start or stop action only when it changes, so it is masked out of the copy.
	inline constexpr std::uint16_t SWIM_BIT = 0x400;

	// The move mode a puppet the engine moves is given: its friend's, but its own swim bit (+CA5F90 sets it).
	[[nodiscard]] constexpr std::uint16_t MoveModeOf(std::uint16_t a_friends, std::uint16_t a_own)
	{
		return static_cast<std::uint16_t>((a_friends & ~SWIM_BIT) | (a_own & SWIM_BIT));
	}

	// Whether the friend swims by what was sent: a player's kSwimming flag, or the swim bit of the move mode (a mirrored NPC's
	// state has no swim flag).
	[[nodiscard]] constexpr bool Swims(bool a_swimmingFlag, std::uint16_t a_moveMode)
	{
		return a_swimmingFlag || (a_moveMode & SWIM_BIT) != 0;
	}

	// What the swim asks of the engine this update: nothing, a start or a stop (+CA5F90(actor, true|false)).
	enum class SwimAsk : std::uint8_t
	{
		kNothing,
		kStart,
		kStop,
	};

	[[nodiscard]] constexpr SwimAsk SwimAskFor(bool a_friendSwims, bool a_swimming)
	{
		return a_friendSwims == a_swimming ? SwimAsk::kNothing : a_friendSwims ? SwimAsk::kStart : SwimAsk::kStop;
	}

	// The character controller's wanted state as Actor::Update (+C648A0) sets it about the swim: 5 (the swim state) as the
	// swim starts, or while swimming and found on the ground, unless in power armor; 0 (on the ground) as it stops, unless in
	// the air (2); else left as it is (-1).
	inline constexpr std::int32_t STATE_ON_GROUND = 0;
	inline constexpr std::int32_t STATE_IN_AIR = 2;
	inline constexpr std::int32_t STATE_SWIM = 5;

	[[nodiscard]] constexpr std::int32_t WantStateFor(SwimAsk a_ask, bool a_swimming, std::int32_t a_current, bool a_inPowerArmor)
	{
		switch (a_ask) {
		case SwimAsk::kStart:
			return a_inPowerArmor ? -1 : STATE_SWIM;
		case SwimAsk::kStop:
			return a_current != STATE_IN_AIR ? STATE_ON_GROUND : -1;
		default:
			return a_swimming && !a_inPowerArmor && a_current == STATE_ON_GROUND ? STATE_SWIM : -1;
		}
	}
}
