#pragma once

#include "game/MotionDrive.h"

#include <algorithm>
#include <chrono>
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
// So for a puppet in this mode the engine's movement step runs as it is (the controller, its writes to the process, its
// checks), and only what it hands the movement call is ours: its step this frame is the path's velocity times the time since
// its last step, plus a bounded part of how far the engine's body is off the path (Plan), turned into the actor's own frame
// (ToLocal), with the turn to its path's heading. Placed (SetPosition) only
// past SNAP: further off than the body can be caught up with (a wall in our game the friend's lacks, a fall through); and
// a jump (Arrival: a travel, a teleport, a new space, a fresh body that far off) before the engine's step runs, its
// character controller with it; at most once each SNAP_GAP but for a new space, or a jump of its friend's after a far,
// fresh or space snap (MaySnap). A stall (no step of ours for maxFrame: one long frame, a hitch) is no reason to place it:
// its step is maxFrame's (the time clamped), and what it fell behind is caught up with; nor is it a jump, which only its
// friend's game makes (Arrival: their states jumped). Live sessions logged a hitch putting every engine-driven puppet on its
// path at 0 u off, hundreds of times an hour, each warping the controller to rest; the graph's legs went out of step with it.
// Kept free of the game so it can be tested.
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
		float maxFrame = 0.25f;     // s: a longer gap since its last step is a stall: its step is maxFrame's, never placed
		float hitchLead = 1.0f;     // s: the most of a gap the path's velocity is taken to account for in the far checks
		float moving = 50.0f;       // u/s: faster than this a step never goes back against the velocity
		float noticed = 4.0f;       // u: off its path by at least this, the step counts as a correction
		float jump = 256.0f;        // u: further off than this either way, it jumped (Arrival; MotionDrive::Tuning::snap)
	};

	inline constexpr Tuning DEFAULT{};

	// A puppet is put on its path at most once in this long (MaySnap): in between it is caught up with (Plan, catchUpMax). A
	// new space (kSpace) is put there whenever it comes, and a jump of its friend's (kJump: a travel, a teleport, a party
	// teleport within one worldspace) whenever it comes after a snap of another cause: caught up with, it would run thousands
	// of units at catchUpMax. A jump within SNAP_GAP of a jump waits: a placement that did not take (its target past the
	// loaded cells, the body pushed back) is not made again each frame, the per-frame controller warp the gap is for.
	inline constexpr float SNAP_GAP = 1.0f;  // s

	enum class Snap : std::uint8_t
	{
		kNone,
		kStall,  // no step for maxFrame (no longer a snap: Step::stalled; kept for the counts' names)
		kFar,    // off its path across the ground by more than snapXY
		kFarUp,  // ... or up or down by more than snapZ
		kJump,   // off its path by more than Tuning::jump either way: its friend jumped (Arrival)
		kSpace,  // in another space than it was driven in (an interior cell, or the worldspace outdoors)
		kFresh,  // a body the engine has not moved for us yet: its 3D and character controller came in, or were built again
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
		case Snap::kJump:
			return "jump";
		case Snap::kSpace:
			return "space";
		case Snap::kFresh:
			return "fresh";
		default:
			return "none";
		}
	}

	// The path's run over a_dt (s), the time since the body's last step: its velocity times the gap, no more than hitchLead,
	// across the ground alone unless a_vertical. After a long frame a body that was on its path is that far behind it, not stuck.
	[[nodiscard]] inline Vec Lead(const Vec& a_velocity, float a_dt, bool a_vertical, const Tuning& a_tuning = DEFAULT)
	{
		Vec lead = a_velocity * (a_dt > 0.0f ? (std::min)(a_dt, a_tuning.hitchLead) : 0.0f);
		if (!a_vertical) {
			lead.z = 0.0f;
		}
		return lead;
	}

	// How far a body a_off off its path is beyond what the path's run a_lead and what earlier long frames left it behind
	// (a_owed, Owed) account for, across the ground and up or down: the nearest of the offset, the offset less the run, and
	// the offset less both, each way (a body ahead of its path is judged by the offset; one that something moved onto where
	// the run alone puts it is not judged by an owed it no longer has).
	struct Far
	{
		float xy = 0.0f;
		float z = 0.0f;
	};

	[[nodiscard]] inline Far Beyond(const Vec& a_off, const Vec& a_lead, const Vec& a_owed = {})
	{
		const Vec run = a_off - a_lead;
		const Vec owed = run - a_owed;
		return { (std::min)({ a_off.LengthXY(), run.LengthXY(), owed.LengthXY() }), (std::min)({ std::abs(a_off.z), std::abs(run.z), std::abs(owed.z) }) };
	}

	// A jump, checked before Plan and before the engine's movement step runs (MoveStepHook). The engine's step moves the body
	// its character controller has, not the reference: the controller's step (+1896010, ID 2278207, called by Actor_Move
	// +C76FE0) moves the controller from the controller's own position, and Actor_Move's move-finish event then writes where
	// it got to into the reference (+CAC7D0 -> +E1C7F0). So a body that jumped is put on its path, reference and character
	// controller both, as our update puts it with the mode off (Actor::SetPosition(pos, true), +C60B50, ID 2229706: the
	// controller warped by +1894C50 and its velocity zeroed), with the controller's cached step cleared as the engine clears
	// it after a warp of its own (+1894D10, ID 2278188), and no movement call that frame; after a jump or a new space the
	// drive starts again at rest (Jumped).
	// Jumped: in another space (a_sameSpace false); further off its path than Tuning::jump either way with its friend's game
	// having jumped since the step last looked (a_friendJumped: their states jumped, MotionPath::Leaps: a travel, a teleport,
	// a load); or a body the engine has not moved for us yet (a_sameBody false: the character controller is new since its
	// last step, its 3D came in or was built again, and +C5F600, ID 2229704, made it wherever the reference stood then,
	// +CBFDB0) further off than snapXY or snapZ beyond what its path's run over the gap and what earlier long frames left it
	// behind account for (Beyond: a_lead, Lead; a_owed, Owed). A body that far off with no jump of its friend's is no jump: a
	// long frame of ours leaves a body that was on its path the path's run over it behind (272 u after 0.72 s at 400 u/s,
	// which the offset alone took for a jump), and Plan judges that as any far body, past what the run accounts for and at
	// most once each SNAP_GAP. A fresh body nearer than that is Plan's to catch up with: a snap warps the controller and zeroes
	// its velocity (a live session's fresh snaps were at 0 u off). kNone: Plan decides.
	[[nodiscard]] inline Snap Arrival(const Vec& a_found, const Vec& a_target, const Vec& a_lead, const Vec& a_owed, bool a_sameSpace, bool a_sameBody, bool a_friendJumped,
		const Tuning& a_tuning = DEFAULT)
	{
		if (!a_sameSpace) {
			return Snap::kSpace;
		}
		const Vec   off = a_target - a_found;
		const float across = off.LengthXY();
		const float up = std::abs(off.z);
		if (!std::isfinite(across) || !std::isfinite(up) || (a_friendJumped && (across > a_tuning.jump || up > a_tuning.jump))) {
			return a_sameBody ? Snap::kJump : Snap::kFresh;
		}
		if (const auto far = Beyond(off, a_lead, a_owed); !a_sameBody && (far.xy > a_tuning.snapXY || far.z > a_tuning.snapZ)) {
			return Snap::kFresh;
		}
		return Snap::kNone;
	}

	// Whether a snap of this cause may be made a_since seconds after the puppet's last snap (infinite for none yet), whose
	// cause was a_last: a new space always (it comes once a crossing: its space is taken as the drive's by the update after);
	// a jump unless the last was a jump too, less than SNAP_GAP ago (a placement that did not take is not made each frame);
	// any other only SNAP_GAP after the last of any cause.
	[[nodiscard]] constexpr bool MaySnap(Snap a_snap, float a_since, Snap a_last)
	{
		const bool apart = !(a_since < SNAP_GAP);
		switch (a_snap) {
		case Snap::kNone:
			return false;
		case Snap::kSpace:
			return true;
		case Snap::kJump:
			return apart || a_last != Snap::kJump;
		default:
			return apart;
		}
	}

	// A jump or a new space: the drive starts again at rest where it is put, not with the velocity it had on the other side
	// (a run toward a door, the moment before a teleport), which would carry the body on past its friend. A fresh body
	// (kFresh) is no jump: it is put where its friend is going and starts from their path's velocity, or each new stand-in
	// stopped and started again.
	[[nodiscard]] constexpr bool Jumped(Snap a_snap)
	{
		return a_snap == Snap::kJump || a_snap == Snap::kSpace;
	}

	struct Step
	{
		Vec   delta;              // the world step the engine is asked to move the body by this frame
		Vec   velocity;            // delta over the frame's time: the way and speed the body is driven (its legs')
		float error = 0.0f;        // how far the body was off its path across the ground before the step
		float errorZ = 0.0f;       // ... and up or down
		Snap  snap = Snap::kNone;  // not kNone: put it on its path instead
		bool  corrected = false;   // it was off by at least Tuning::noticed
		bool  stalled = false;     // no step for maxFrame: stepped by maxFrame's time (never placed for it)
		Vec   owed;                // what the body is left behind its path by the stalls' clamped steps, for the next frame (Owed)
	};

	// What of the path's run the body is still behind by after a frame's step: a_owed from the frames before, plus the run over
	// a_dt that a step clamped to maxFrame did not cover (a stall's, up to hitchLead: the far checks' Lead), less what the
	// step's catch-up can cover (catchUpMax over its time). The far checks of the frames after a long frame discount it as
	// the stall's own frame discounts its lead: a body on its path is the clamp's leftover behind it for a second or so
	// (0.72 s at 400 u/s: 188 u, 128 after the stall's catch-up), still tracking. None once caught up, after a snap, or with
	// no step of ours (our update puts it on its path).
	[[nodiscard]] inline Vec Owed(const Vec& a_owed, const Vec& a_velocity, float a_dt, bool a_vertical, const Tuning& a_tuning = DEFAULT)
	{
		if (!(a_dt > 0.0f)) {
			return a_owed;  // a second step in one frame: no time went by
		}
		const float stepped = (std::min)(a_dt, a_tuning.maxFrame);
		Vec         owed = a_owed + a_velocity * (std::max)((std::min)(a_dt, a_tuning.hitchLead) - stepped, 0.0f);
		if (!a_vertical) {
			owed.z = 0.0f;
		}
		const float length = owed.Length();
		const float covered = a_tuning.catchUpMax * stepped;
		if (!(length > covered) || !std::isfinite(length)) {
			return {};
		}
		return owed * ((length - covered) / length);
	}

	// One frame of a puppet the engine moves: a_found where the engine's body is (where the last physics step left it,
	// with no step of ours still to come: this runs in the movement step, before the physics step it feeds), a_target
	// where its path is now, a_velocity the path's (eased) velocity, a_dt the time since its last step (wall time: the
	// path is on it). With a_vertical (swimming: the controller in its swim state keeps the step's height, +1896010)
	// the step goes up and down too; else only across the ground, the character controller keeping it on our ground and
	// letting it fall (it drops a step's height in any other state). The step is the velocity's plus (1 - e^(-dt/catchUp))
	// of what it is off its path, no more than catchUpMax a second; running, it slows rather than stepping back. After a
	// stall (a_dt past maxFrame) the step is maxFrame's, not the stall's: the path's place already holds what it went on by.
	// a_maySnap false (a snap within SNAP_GAP, MaySnap): far off, it is caught up with all the same; a NaN, which cannot be,
	// is given no step until it may be placed (placed each frame, a placement that did not take was made again every frame).
	// Far off is off both the path and where the path's velocity over the gap (up to hitchLead) and what earlier stalls'
	// clamped steps left it behind (a_owed, Owed) account for: after a hitch a running body that was on its path is a hitch's
	// run behind it, not stuck, and the frames after are what the clamp left behind until it is caught up.
	[[nodiscard]] inline Step Plan(const Vec& a_found, const Vec& a_target, const Vec& a_velocity, float a_dt, bool a_vertical, const Tuning& a_tuning = DEFAULT,
		bool a_maySnap = true, const Vec& a_owed = {})
	{
		Step out;
		Vec  off = a_target - a_found;
		out.error = off.LengthXY();
		out.errorZ = std::abs(off.z);
		if (!std::isfinite(out.error) || !std::isfinite(out.errorZ)) {
			out.snap = a_maySnap ? Snap::kFar : Snap::kNone;
			return out;
		}
		const auto [farXY, farZ] = Beyond(off, Lead(a_velocity, a_dt, a_vertical, a_tuning), a_owed);
		const Vec  owed = Owed(a_owed, a_velocity, a_dt, a_vertical, a_tuning);
		if (a_dt > a_tuning.maxFrame) {
			out.stalled = true;
			a_dt = a_tuning.maxFrame;
		}
		if (a_maySnap && farXY > a_tuning.snapXY) {
			out.snap = Snap::kFar;
			return out;  // put on its path: nothing owed
		}
		if (a_maySnap && farZ > a_tuning.snapZ) {
			out.snap = Snap::kFarUp;
			return out;
		}
		out.owed = owed;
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

	// One frame of a puppet the engine moves, as MoveStepHook decides it: Arrival, then Plan, each snap as MaySnap allows it.
	// a_found, a_target, a_velocity, a_dt, a_vertical, a_owed: Plan's (a_owed the step before's Step::owed); a_sameSpace,
	// a_sameBody, a_friendJumped: Arrival's, judged past the same run as Plan's far checks; a_since and a_last: the time since
	// its last snap and that snap's cause (MaySnap).
	struct Choice
	{
		Step step;
		bool waited = false;  // a snap's cause was found within SNAP_GAP of the last: caught up with instead
	};

	[[nodiscard]] inline Choice Choose(const Vec& a_found, const Vec& a_target, const Vec& a_velocity, float a_dt, bool a_vertical, const Vec& a_owed, bool a_sameSpace,
		bool a_sameBody, bool a_friendJumped, float a_since, Snap a_last, const Tuning& a_tuning = DEFAULT)
	{
		Choice     out;
		const auto arrival = Arrival(a_found, a_target, Lead(a_velocity, a_dt, a_vertical, a_tuning), a_owed, a_sameSpace, a_sameBody, a_friendJumped, a_tuning);
		if (arrival != Snap::kNone && MaySnap(arrival, a_since, a_last)) {
			const Vec off = a_target - a_found;
			out.step.snap = arrival;
			out.step.error = off.LengthXY();
			out.step.errorZ = std::abs(off.z);
			return out;
		}
		const bool maySnap = MaySnap(Snap::kFar, a_since, a_last);
		out.step = Plan(a_found, a_target, a_velocity, a_dt, a_vertical, a_tuning, maySnap, a_owed);
		const bool far = out.step.error > a_tuning.snapXY || out.step.errorZ > a_tuning.snapZ;
		out.waited = arrival != Snap::kNone || (!maySnap && far);
		return out;
	}

	// Whether a puppet's step this frame is the engine's (true) or our update puts it on its path as before (false): only
	// a live puppet our update drives (a target, not held for furniture, not lying down, not its own AI's turn, not a dead
	// mirror, not to be placed by its sender), already gliding in the space it is in, that the engine's step would move
	// (Stilled), and with its friend on the ground or in water: in the air the character controller drops a step's height
	// (+1896010 keeps it only swimming or flying), so a jump's arc is placed as today. Not while its graph drives it
	// (Actor+0x43C bit 8, +C67430: the movement step asks the movement call nothing then).
	struct Facts
	{
		bool live = false;          // a target, not held, not down, not the AI's turn, not dead
		bool gliding = false;       // the glide drive, not a placed state
		bool started = false;       // its glide started (MotionDrive::State::started); a new space since is Arrival's snap
		bool stilled = false;       // the engine's step moves it by none of the movement controller's step (Stilled)
		bool airborne = false;      // in the air (Airborne: JumpTell's verdict, or a take-off)
		bool animationDriven = false;
		bool again = false;         // it was already moved by the engine's step, or snapped, this frame (a second caller of +C66160)
		// It has its 3D and a character controller. A fresh stand-in has neither for a second or so: Actor_Move (+C76FE0)
		// returns at once with no loaded 3D, so the engine's step would move nothing while our update put it nowhere.
		bool body = true;
	};

	enum class Who : std::uint8_t
	{
		kEngine,   // the engine's movement step, with our step
		kOurs,     // our update places it (not one to drive, or not yet)
		kAir,      // ... its friend in the air
		kGraph,    // ... its graph drives it
		kStill,    // ... the engine's step holds it still (knocked down, getting up, reanimating, sitting)
		kAgain,    // the engine's step with its movement call skipped: it already took ours this frame
		kNoBody,   // ... no 3D or character controller yet: the engine's step would move nothing
	};

	[[nodiscard]] inline Who Decide(const Facts& a_facts)
	{
		if (!a_facts.live || !a_facts.gliding || !a_facts.started) {
			return Who::kOurs;
		}
		if (!a_facts.body) {
			return Who::kNoBody;
		}
		if (a_facts.again) {
			return Who::kAgain;
		}
		if (a_facts.stilled) {
			return Who::kStill;
		}
		if (a_facts.airborne) {
			return Who::kAir;
		}
		if (a_facts.animationDriven) {
			return Who::kGraph;
		}
		return Who::kEngine;
	}

	// Whether the engine's movement step (+C66910) holds the actor still this frame rather than moving it by its movement
	// controller's step: its own branch with a process asks the controller nothing and moves it by none (+D0F6C0 with a zero
	// move, the movement call with a zero delta) while +C74250 (ID 2229912: ragdolled, knocked or getting up) says so, while
	// reanimating (ActorState +0x0C bit 0, Actor+0x134), or knocked down (knockState 6, Actor+0x130 & 0x1E00000 == 0xC00000);
	// and it skips the step while sitting (ActorState::DoGetSitSleepState 3, vtable +0x120 of Actor+0x128). Taken wider here,
	// so the original step runs: any knock state, any sit or sleep state, any life state but alive.
	[[nodiscard]] constexpr bool Stilled(bool a_knockedOrUp, bool a_reanimating, std::uint32_t a_knockState, std::uint32_t a_lifeState, std::int32_t a_sitSleepState)
	{
		return a_knockedOrUp || a_reanimating || a_knockState != 0 || a_lifeState != 0 || a_sitSleepState != 0;
	}

	// Off the ground for the engine-driven mode: JumpTell's verdict (a jump or fall told its graph by its friend's height,
	// not landed), or a take-off it has not called yet. JumpTell calls a jump only once its friend has risen 32 u (about
	// 0.1 s in); till then the controller keeps the body on the ground, and the placed path then lifted it 32 u in one
	// frame. So its friend's state in the air (kInAir) with their path more than TAKE_OFF above the body is a take-off too,
	// held while the state stays in the air (placed, the body is on the path and the gap gone), for TAKE_OFF_HOLD at most:
	// a real jump is JumpTell's by then, while running up stairs the path is often that far above the body as the state
	// flickers, and each such hold would place it and hand it back. Spent, it is not taken again before the state has left
	// the air. A flicker of the state on flat ground has no gap, and a step off a ledge has the path below the body: both
	// stay the engine's (its gravity drops the body; JumpTell calls the fall at 32 u).
	inline constexpr float TAKE_OFF = 4.0f;
	inline constexpr float TAKE_OFF_HOLD = 0.2f;  // s

	struct TakeOff  // per puppet
	{
		bool                     up = false;
		bool                     spent = false;
		MotionDrive::Clock::time_point since{};
	};

	[[nodiscard]] inline bool Airborne(TakeOff& a_takeOff, bool a_told, bool a_inAir, float a_pathAbove, MotionDrive::Clock::time_point a_now)
	{
		if (!a_inAir) {
			a_takeOff = {};
			return a_told;
		}
		if (!a_takeOff.up && !a_takeOff.spent && a_pathAbove > TAKE_OFF) {
			a_takeOff.up = true;
			a_takeOff.since = a_now;
		}
		if (a_takeOff.up && std::chrono::duration<float>(a_now - a_takeOff.since).count() > TAKE_OFF_HOLD) {
			a_takeOff.up = false;
			a_takeOff.spent = true;
		}
		return a_told || a_takeOff.up;
	}

	// A placed frame after one the engine moved (a jump, its graph driving it, a snap): the glide goes on from where the
	// engine left the body (a_found), not from where its step was aimed. A body a slope, a crowd or a wall held back would
	// else jump the difference, into the wall if there is one.
	inline void HandBack(MotionDrive::State& a_drive, const Vec& a_found)
	{
		a_drive.position = a_found;
	}

	// Swimming as the engine has it: ActorState's move mode bit 0x400 (+CEB320's test in +CA5F90, ID 2230399, and Actor::Update
	// +C648A0). Our update copies the friend's move mode; for a puppet the engine moves, the swim bit is the one the engine's
	// own call set (+CA5F90 sets it and performs the swim start or stop action only when it changes): kept per puppet as
	// "the engine started its swim", so a switch of the mode either way finds the bit as the engine last left it.
	inline constexpr std::uint16_t SWIM_BIT = 0x400;

	// The move mode a puppet the engine moves is given: its friend's, with the swim bit as the engine's own call left it
	// (a_engineSwim). A friend already swimming as the mode is switched on comes in with the bit clear, so it is asked a start.
	[[nodiscard]] constexpr std::uint16_t MoveModeOf(std::uint16_t a_friends, bool a_engineSwim)
	{
		return static_cast<std::uint16_t>((a_friends & ~SWIM_BIT) | (a_engineSwim ? SWIM_BIT : 0));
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

	// a_friendSwims: what was sent (false as the mode is switched off: the engine's swim is given back with a stop);
	// a_engineSwim: whether the engine started its swim and has not stopped it.
	[[nodiscard]] constexpr SwimAsk SwimAskFor(bool a_friendSwims, bool a_engineSwim)
	{
		return a_friendSwims == a_engineSwim ? SwimAsk::kNothing : a_friendSwims ? SwimAsk::kStart : SwimAsk::kStop;
	}

	// The character controller's wanted state as Actor::Update (+C648A0) sets it about the swim: 5 (the swim state) as the
	// swim starts, or while swimming and found on the ground, unless in power armor; 0 (on the ground) as it stops, unless
	// in the air (2); else left as it is (-1). And, whether or not a stop ran: not swimming, in the swim state (so not in the
	// air), back to the ground; still wanting the swim state (a_wanted 5), the ground, or in the air the air state (as
	// Actor::Update leaving the water gives 2 first), so a stop in the air leaves no 5 for the
	// controller to take as it lands. +CA5F90 clears the bit before the stop action and leaves it cleared if the action is
	// refused (a_performed false), so no stop is asked again; Actor::Update takes a non-swimmer out of the swim state on a
	// later frame (+C656F2: in the air first, then 0), but no puppet runs it, and left in it the body floats on land with
	// no gravity.
	inline constexpr std::int32_t STATE_ON_GROUND = 0;
	inline constexpr std::int32_t STATE_IN_AIR = 2;
	inline constexpr std::int32_t STATE_SWIM = 5;

	[[nodiscard]] constexpr std::int32_t WantStateFor(SwimAsk a_ask, bool a_performed, bool a_friendSwims, std::int32_t a_current, std::int32_t a_wanted, bool a_inPowerArmor)
	{
		if (a_ask == SwimAsk::kStart) {
			return a_inPowerArmor ? -1 : STATE_SWIM;  // as the engine does, whatever +CA5F90 returned
		}
		const bool stopping = a_ask == SwimAsk::kStop && a_performed;
		if (stopping || !a_friendSwims) {
			if (a_current == STATE_SWIM) {
				return STATE_ON_GROUND;
			}
			if (a_wanted == STATE_SWIM) {
				return a_current == STATE_ON_GROUND ? STATE_ON_GROUND : STATE_IN_AIR;
			}
			if (stopping) {
				return a_current != STATE_IN_AIR ? STATE_ON_GROUND : -1;
			}
			return -1;
		}
		if (a_ask == SwimAsk::kNothing && !a_inPowerArmor && a_current == STATE_ON_GROUND) {
			return STATE_SWIM;
		}
		return -1;
	}

	// What the mode did (puppetdrive status), for all puppets and for each, from the last puppetdrive move on or off. Each
	// counts what it says: moved, a frame the engine's movement call took our step over a frame's time (a second step in one
	// frame, dt 0, is still: it moves nothing); notTaken, our step set and the engine's step asking no movement call; the
	// placed frames by why; snaps by cause; the worst error of the frames moved (across the ground and up or down) and of
	// the snaps apart; and swim starts and stops, performed or refused by the engine's action.
	struct Counts
	{
		std::uint64_t moved = 0;
		std::uint64_t still = 0;
		std::uint64_t notTaken = 0;
		std::uint64_t again = 0;
		std::uint64_t fromLoop = 0;  // calls of the movement step from the loop over the high actors (+DA9EE0)
		std::uint64_t corrected = 0;
		std::uint64_t snapStall = 0;  // (no longer counted: a stall is not placed; see stalled)
		std::uint64_t stalled = 0;    // steps after a stall, their time clamped to Tuning::maxFrame
		std::uint64_t snapsWaited = 0;  // frames far off within SNAP_GAP of its last snap (caught up with instead)
		std::uint64_t snapFar = 0;
		std::uint64_t snapFarUp = 0;
		std::uint64_t snapJump = 0;   // Arrival's: further off than Tuning::jump
		std::uint64_t snapSpace = 0;  // ... in another space
		std::uint64_t snapFresh = 0;  // ... a body the engine has not moved for us yet
		std::uint64_t placedAir = 0;
		std::uint64_t placedGraph = 0;
		std::uint64_t placedStill = 0;
		std::uint64_t placedNoBody = 0;
		float         maxError = 0.0f;
		float         maxErrorZ = 0.0f;
		float         maxSnapError = 0.0f;
		float         maxSnapErrorZ = 0.0f;
		std::uint32_t swimStarts = 0;
		std::uint32_t swimStartsRefused = 0;
		std::uint32_t swimStops = 0;
		std::uint32_t swimStopsRefused = 0;

		void Placed(Who a_who)
		{
			switch (a_who) {
			case Who::kAir:
				++placedAir;
				break;
			case Who::kGraph:
				++placedGraph;
				break;
			case Who::kStill:
				++placedStill;
				break;
			case Who::kAgain:
				++again;
				break;
			case Who::kNoBody:
				++placedNoBody;
				break;
			default:
				break;
			}
		}

		void Snapped(const Step& a_step)
		{
			switch (a_step.snap) {
			case Snap::kNone:
				return;
			case Snap::kStall:
				++snapStall;
				break;
			case Snap::kFarUp:
				++snapFarUp;
				break;
			case Snap::kJump:
				++snapJump;
				break;
			case Snap::kSpace:
				++snapSpace;
				break;
			case Snap::kFresh:
				++snapFresh;
				break;
			default:
				++snapFar;
				break;
			}
			if (std::isfinite(a_step.error)) {
				maxSnapError = (std::max)(maxSnapError, a_step.error);
			}
			if (std::isfinite(a_step.errorZ)) {
				maxSnapErrorZ = (std::max)(maxSnapErrorZ, a_step.errorZ);
			}
		}

		// The engine's movement call took a_step, a_dt after the step before (or did not: a_taken false).
		void Took(const Step& a_step, float a_dt, bool a_taken)
		{
			if (!a_taken) {
				++notTaken;
				return;
			}
			if (!(a_dt > 0.0f)) {
				++still;
				return;
			}
			++moved;
			corrected += a_step.corrected;
			stalled += a_step.stalled;
			maxError = (std::max)(maxError, a_step.error);
			maxErrorZ = (std::max)(maxErrorZ, a_step.errorZ);
		}

		void Swam(bool a_start, bool a_performed)
		{
			if (a_start) {
				a_performed ? ++swimStarts : ++swimStartsRefused;
			} else {
				a_performed ? ++swimStops : ++swimStopsRefused;
			}
		}

		[[nodiscard]] std::uint64_t Snaps() const { return snapStall + snapFar + snapFarUp + snapJump + snapSpace + snapFresh; }
		[[nodiscard]] bool          Any() const { return moved + still + notTaken + again + fromLoop + stalled + snapsWaited + Snaps() + placedAir + placedGraph + placedStill + placedNoBody + swimStarts + swimStartsRefused + swimStops + swimStopsRefused != 0; }
	};
}
