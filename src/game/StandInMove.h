#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>

// The engine's own movement of a puppet between our updates (public issue #679). Our update puts a puppet on its path
// (Actor::SetPosition, the character controller with it), and then, before the frame is drawn, the engine moves it again:
// its movement controller (Actor+318, MovementControllerNPC) takes the desired speed we give it for its legs
// (MiddleHighProcessData::desiredSpeed) and walks it forward along its heading, whatever way its path goes. The rig's probe
// (2026-11-29, trace probe rows: found less put) saw it on every kind of move: always forward along the heading, never back
// or sideways, about 1.15 x the sender's speed x the time since our last update (+9 u a frame on average at a run), and on
// about a quarter of the frames not at all (our update ran twice before the engine moved it). So the body is drawn on its
// path plus 0 to 13 units ahead of its facing, flipping frame to frame: it went back against the way it went on 18-19% of
// the frames and reversed against the frame before on 46-48%, placed or glided alike (its speed off its 300 ms average:
// 188% placed, 298% glided, against 7% for the glided path we put it on).
//
// The engine asks for that movement through Actor::ApplyMovementDelta (TESObjectREFR vtable 0xAD): the movement delta, its
// time and the turn. Held (Mode::kHold), a puppet our update places keeps the engine's vertical part and loses the walk
// across the ground: its path is ours alone, so what is drawn is where we put it. The rig showed both (2026-11-29: asked 6.8 u
// a frame, applied 0, and the drawn path passed its bars on the flat). It showed too that this is not enough in the air: in a
// jump, with the walk held, the body dropped 6 to 29 units under the arc we put it on between two of our updates (the
// character controller falling at up to 365 u/s) and our next update lifted it back, a flicker on every frame of the jump.
// The call came once a frame there with nothing across the ground, so its vertical part (Actor::Move with the controller's
// fall) is what carried the drop: the probe's vertical columns say. All held (Mode::kAll), a puppet we place loses that too,
// and its height is the friend's alone as well, in a jump, a fall off a ledge, on stairs. The desired speed is still given for
// its legs; only the body's displacement is dropped.
//
// All held has no footing of ours: on the ground the engine's vertical part is the character controller keeping the body on
// our ground (a step of the stairs, a slope, a ledge's foot), and where our ground is not the friend's (a mod's object, a
// wall or a car wrecked in one game and not the other, a settlement piece) the body would be drawn at their height alone,
// floating or sunk. Held in the air (Mode::kAir), the vertical part is dropped only while the friend is off the ground by
// their states (PlayerState kInAir: a jump, a fall, every build sends it) and for LANDED after (Air), and let through on
// the ground, as kHold does: the jump's arc is theirs, the footing ours. LANDED covers the state the flag is read from
// (the stand-in is drawn between two states and takes the later one's flags, up to a send interval, 50 ms, ahead of what is
// drawn, so their landing is read before the body drawn on their path touches down) and a long frame of ours. Held all
// the time on the ground for up to that interval before a jump is drawn: as kAll on the flat, which the rig passed.
// A ground of ours under the friend's height (a raycast down from where it is put) is not taken: our update runs on the
// engine's actor jobs, where a Havok pick is not known to be safe, and on the ground the controller's own vertical is our
// ground already. Kept free of the game so it can be tested.
namespace StandInMove
{
	// Dev: puppetdrive engine let|hold|all|air. kAir is the default; kLet is what shipped up to 0.29: the engine moves it as it likes.
	enum class Mode : std::uint8_t
	{
		kLet,
		kHold,  // across the ground only
		kAll,   // across the ground and up or down
		kAir,   // across the ground, and up or down while its friend is in the air (Air)
	};

	[[nodiscard]] inline const char* Name(Mode a_mode)
	{
		switch (a_mode) {
		case Mode::kHold:
			return "hold";
		case Mode::kAll:
			return "all";
		case Mode::kAir:
			return "air";
		default:
			return "let";
		}
	}

	// Its friend off the ground by their states, or landed less than LANDED ago (Mode::kAir).
	inline constexpr auto LANDED = std::chrono::milliseconds(150);

	struct Air
	{
		std::chrono::steady_clock::time_point until{};

		// Each of our updates: whether the state it is drawn from says its friend is in the air.
		void Saw(bool a_inAir, std::chrono::steady_clock::time_point a_now)
		{
			if (a_inAir) {
				until = a_now + LANDED;
			}
		}

		[[nodiscard]] bool Airborne(std::chrono::steady_clock::time_point a_now) const { return a_now < until; }
	};

	struct Delta
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;

		[[nodiscard]] float LengthXY() const { return std::sqrt(x * x + y * y); }
	};

	// Whether the engine's walk is taken from a puppet: held, and its last update was ours and put it somewhere (not held for
	// furniture, not its own AI's turn in power armor, not a dead mirror's ragdoll: those the engine moves as it likes).
	[[nodiscard]] inline bool Holds(Mode a_mode, bool a_placedByUs, bool a_aiAllowed)
	{
		return a_mode != Mode::kLet && a_placedByUs && !a_aiAllowed;
	}

	// The mode a puppet is held in: a_mode, or all held (kAll) while it rides an actor for its friend (StandInRide.h: a
	// vertibird). A rider is put at its spot in the vehicle every update, and that spot's height is its height: there is no
	// ground of ours under a flying bird for the engine's vertical part to keep it on, and its friend's states never say they
	// are in the air (a seated player is not), so held in the air (kAir) let the character controller's fall drop it under
	// its seat between two of our updates on every frame of the flight, the jump's flicker above. Let through (kLet, the dev
	// switch) stays let through.
	[[nodiscard]] inline Mode ModeFor(Mode a_mode, bool a_riding)
	{
		return a_riding && a_mode != Mode::kLet ? Mode::kAll : a_mode;
	}

	// The delta the engine is let apply to a puppet it is held from (Holds) in a_mode: all of it (kLet), only its vertical part
	// (kHold, and kAir on the ground), or none (kAll, and kAir with a_airborne: Air::Airborne). One it is not held from gets all
	// of it: Kept(asked, Mode::kLet).
	[[nodiscard]] inline Delta Kept(const Delta& a_asked, Mode a_mode, bool a_airborne = false)
	{
		switch (a_mode) {
		case Mode::kHold:
			return { 0.0f, 0.0f, a_asked.z };
		case Mode::kAll:
			return {};
		case Mode::kAir:
			return a_airborne ? Delta{} : Delta{ 0.0f, 0.0f, a_asked.z };
		default:
			return a_asked;
		}
	}

	// Whether the movement call puts back the speed and direction our update fed a puppet's process for its legs
	// (GraphChannels.h), after the engine's motion feedback writes over them: only when its last update fed them (it drove its
	// legs: not a dead mirror, its own AI's turn, furniture, lying down, no target yet), and only while it still is one of
	// ours to drive (its AI not let run since, not held for furniture since, not died since: a dead mirror ragdolls on the
	// engine's own movement).
	[[nodiscard]] inline bool FeedsBack(bool a_fedByUpdate, bool a_aiAllowed, bool a_held, bool a_dead)
	{
		return a_fedByUpdate && !a_aiAllowed && !a_held && !a_dead;
	}

	// The height the character controller's step leaves a puppet at (Puppets' MoveFinishHook). Held or not, none of a jump's
	// drop goes through the movement call (the rig, engine air, all and hold: asked and applied 0.00 up or down on every row, and the body
	// still dropped 3 to 5 units between two of our updates 7 ms apart while its friend rose). The drop is the controller's
	// own: our update puts the body and its controller (Actor::SetPosition with the controller), but not the controller's
	// velocity or state, so a controller off the ground (Havok's in-air state) keeps falling, gaining speed from the gravity
	// of each physics step, and the step's end hands the actor the place it fell to. In 1.11.240: the controller's
	// bhkCharacterMoveFinishEvent reaches Actor's sink (0x140CAC7D0, Actor+0x150, slot 1 of its vtable at 0x142569100), which
	// passes the event to 0x140E1C7F0, which copies the event's x, y and z (its first 12 bytes, nothing more), keeps the actor's
	// own z instead only for an actor on one engine list (0x1431EE440, its controller's flag 0x20000 clear), and gives that to
	// TESObjectREFR::SetLocationOnReference (0x140513DB0), which writes data.location and the 3D. Nothing else in the sink
	// reads the event. Its state-change sink (0x140CACDE0) only performs the fall and land actions on the graph.
	//
	// So for a puppet whose height is ours, the event's z is replaced by the actor's own (where our update put it), the way
	// the engine's own list does it: the controller's fall is not let onto the body. Ours: a puppet the engine is held from
	// (Holds), in kAll always, in kAir while its friend is in the air (Air), and, held on the ground (kHold, kAir), when the
	// controller is off the ground (Falling: a rim, a ledge's edge our capsule slips off while its friend stands on it) and
	// would take the body down under where we put it; a step up (stairs, a curb) or a controller on the ground following a
	// slope is the footing on our ground, let through as before. The controller's velocity and state are not touched: what
	// it does inside Havok is the engine's; only its write onto the actor is changed.
	//
	// The rig (Vault 111's platform, PR 911): with that, the write dropped the body on 25 rows of a jump course instead of 184,
	// and z back-steps went from 10.3% to 6.3%, reversals from 11.1% to 5.3%, still over the bars (2%, 1%). What is still
	// let through is the controller's write on the ground: at a take-off before its friend's states say "in the air", on a
	// landing once the air window has run out, on a curb, a hop or stairs, it can take the body down while its friend goes up
	// (its footing snapping onto our ground under the path's rising height) or up while they come down (its capsule stepping
	// up onto what they come down onto), and a step their way can overshoot the path by more than the next update's put
	// moves it, so the drawn height turns back. Either is a back-step on the drawn height. So while its friend's path goes up
	// or down faster than VERTICAL_FROM (Climbing: its height over VERTICAL_WINDOW around the step), the height is ours on
	// the ground too, both ways; with the path level (standing, a gentle slope walked, a curb's foot) the footing is the
	// controller's as before. The trace's finLift, finRise and finAgainst columns, and jitter.awk's split of the back-steps
	// into the put's own and the engine's between updates, say how much this takes and what is left. Dev: puppetdrive height
	// ours|fall|engine (fall: the air and the falls off the ground only, as PR 911 first had it).
	//
	// Up or down faster than this (units a second), the height is its friend's path's. 30: half a unit a frame at 60 fps, what
	// the rig's V line counts as going up or down; a run up a 15% slope is about 60.
	inline constexpr float VERTICAL_FROM = 30.0f;
	// The span its path's vertical speed is read over, centred on the step (seconds).
	inline constexpr float VERTICAL_WINDOW = 0.05f;

	// Whether its friend's path goes up or down at a_pathRise units a second (below 0 down) fast enough to be theirs.
	[[nodiscard]] inline bool Climbing(float a_pathRise)
	{
		return a_pathRise > VERTICAL_FROM || a_pathRise < -VERTICAL_FROM;
	}

	// Whether a step from a_was to a_step goes against a path going up or down at a_pathRise (the probe counts them).
	[[nodiscard]] inline bool Against(float a_pathRise, float a_was, float a_step)
	{
		return Climbing(a_pathRise) && (a_pathRise > 0.0f ? a_step < a_was : a_step > a_was);
	}

	// How much of the height a puppet's update put it at is ours (Puppets::SetHeight; puppetdrive height).
	enum class Height : std::uint8_t
	{
		kOurs,    // in the air, falls off the ground, and while its friend's path goes up or down (the default)
		kFall,    // in the air and falls off the ground only (PR 911's first version)
		kEngine,  // none: the controller's, as before PR 911
	};

	[[nodiscard]] inline const char* Name(Height a_height)
	{
		switch (a_height) {
		case Height::kFall:
			return "fall";
		case Height::kEngine:
			return "engine";
		default:
			return "ours";
		}
	}

	// Off the ground in Havok's character states (hknpCharacterState: 1 jumping, 2 in the air), as the sink's own fall check
	// reads it. -1: no controller.
	[[nodiscard]] inline bool Falling(std::int32_t a_controllerState)
	{
		return a_controllerState == 1 || a_controllerState == 2;
	}

	// Whether the controller's step leaves a puppet at the height it was (true) or at the one the step brought it to.
	// a_held: Holds (the engine's walk is held from it: its last update was ours and put it, not its own AI's turn, not held
	// for furniture), and not a dead mirror; a_airborne: Air::Airborne; a_was: its height as the step ended, before its write;
	// a_step: the height the controller's step brought it to; a_pathRise: how fast its friend's path goes up there (units a
	// second, below 0 down: MotionDrive::VerticalSpeed over VERTICAL_WINDOW); a_height: what of it is ours.
	[[nodiscard]] inline bool KeepsHeight(Mode a_mode, bool a_held, bool a_airborne, std::int32_t a_controllerState, float a_was, float a_step, float a_pathRise = 0.0f,
		Height a_height = Height::kOurs)
	{
		if (!a_held || a_mode == Mode::kLet || a_height == Height::kEngine) {
			return false;
		}
		if (a_mode == Mode::kAll || (a_mode == Mode::kAir && a_airborne)) {
			return true;
		}
		if (Falling(a_controllerState) && a_step < a_was) {
			return true;
		}
		return a_height == Height::kOurs && Climbing(a_pathRise);
	}

	// For the probe: the controller's step ends (bhkCharacterMoveFinishEvent) on a puppet since our last update: how many,
	// how many kept their height, the last one's height before its write, the height its step brought it to and the height
	// after, the most a step would have taken it down under where it was (units, 0 none), and the controller's state then;
	// the most one would have taken it up, the last one's path rise, and how many went against that path's way.
	struct Finish
	{
		std::uint32_t calls = 0;
		std::uint32_t kept = 0;
		float         was = 0.0f;
		float         step = 0.0f;
		float         after = 0.0f;
		float         drop = 0.0f;
		std::int32_t  state = -1;
		float         lift = 0.0f;     // the most a step would have taken it up over where it was (units, 0 none)
		float         rise = 0.0f;     // the last one's path rise (units a second: KeepsHeight's a_pathRise)
		std::uint32_t against = 0;     // the steps against the way its friend's path went (Against), kept or not
		// Where its 3D's root was as the last one's write was done: its world and local heights (NaN: no 3D, or not read). The
		// write moves only the actor's place (SetLocationOnReference), not its 3D: these say whether the 3D follows it there.
		float         drawnZ = std::numeric_limits<float>::quiet_NaN();
		float         localZ = std::numeric_limits<float>::quiet_NaN();

		void Add(float a_was, float a_step, float a_after, bool a_kept, std::int32_t a_state, float a_pathRise = 0.0f)
		{
			++calls;
			kept += a_kept ? 1u : 0u;
			was = a_was;
			step = a_step;
			after = a_after;
			drop = (std::max)(drop, a_was - a_step);
			lift = (std::max)(lift, a_step - a_was);
			state = a_state;
			rise = a_pathRise;
			against += Against(a_pathRise, a_was, a_step) ? 1u : 0u;
		}
	};

	// The engine's code the height hook relies on, as 1.11.240 has it, checked byte for byte before it is hooked: anything
	// else (another version, another plugin's patch) and the sink is left as it is.
	namespace FinishCode
	{
		// The sink's first 31 bytes (0x140CAC7D0): push rbx, rdi, r14; sub rsp,0B0h; lea rdi,[rcx-150h] (the actor);
		// mov rbx,rcx; mov rax,[rdi]; mov rcx,rdi; mov r14,rdx (the event, kept in r14 to the end).
		inline constexpr std::array<std::uint8_t, 31> SINK_HEAD{ 0x40, 0x53, 0x57, 0x41, 0x56, 0x48, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00, 0x48, 0x8D, 0xB9, 0xB0,
			0xFE, 0xFF, 0xFF, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0x07, 0x48, 0x8B, 0xCF, 0x4C, 0x8B, 0xF2 };
		// Its one use of the event, in its middle at +0x19C (0x140CAC96C): mov rdx,r14; mov rcx,rdi; then at +0x1A2
		// (0x140CAC972) the call to the write-back, E8 and its rel32, which must reach the write-back. All 11 bytes are
		// checked, the call's target too: a game update that moves the call, or a patch over it, leaves the sink alone.
		inline constexpr std::size_t                  SITE_AT = 0x19C;
		inline constexpr std::array<std::uint8_t, 7>  SITE{ 0x49, 0x8B, 0xD6, 0x48, 0x8B, 0xCF, 0xE8 };
		inline constexpr std::size_t                  SITE_SIZE = SITE.size() + 4;
		inline constexpr std::size_t                  CALL_AT = SITE_AT + SITE.size() - 1;  // the E8
		static_assert(CALL_AT == 0x1A2);
		// The write-back's first 29 bytes (0x140E1C7F0): push rbx; sub rsp,30h; movss xmm0,[rdx]; mov rbx,rcx;
		// movss xmm1,[rdx+4]; movss [rsp+20h],xmm0; movss xmm0,[rdx+8]: x, y and z read, and the event no more.
		inline constexpr std::array<std::uint8_t, 29> WRITE_BACK_HEAD{ 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0xF3, 0x0F, 0x10, 0x02, 0x48, 0x8B, 0xD9, 0xF3, 0x0F,
			0x10, 0x4A, 0x04, 0xF3, 0x0F, 0x11, 0x44, 0x24, 0x20, 0xF3, 0x0F, 0x10, 0x42, 0x08 };

		// Whether the code read is as above: a_head the sink's first bytes, a_site the bytes at a_siteAddress (the sink plus
		// SITE_AT), whose call must reach a_writeBack, and a_writeBackHead that function's first bytes.
		[[nodiscard]] inline bool AsRead(std::span<const std::uint8_t> a_head, std::span<const std::uint8_t> a_site, std::uintptr_t a_siteAddress,
			std::uintptr_t a_writeBack, std::span<const std::uint8_t> a_writeBackHead)
		{
			if (a_head.size() < SINK_HEAD.size() || a_site.size() < SITE_SIZE || a_writeBackHead.size() < WRITE_BACK_HEAD.size()) {
				return false;
			}
			if (!std::equal(SINK_HEAD.begin(), SINK_HEAD.end(), a_head.begin()) || !std::equal(SITE.begin(), SITE.end(), a_site.begin()) ||
				!std::equal(WRITE_BACK_HEAD.begin(), WRITE_BACK_HEAD.end(), a_writeBackHead.begin())) {
				return false;
			}
			std::int32_t rel = 0;
			std::memcpy(&rel, a_site.data() + SITE.size(), sizeof(rel));
			const auto next = a_siteAddress + SITE_SIZE;
			return next + static_cast<std::intptr_t>(rel) == a_writeBack;
		}
	}

	// For the probe and the dev output: what the engine asked to move a puppet by since our last update, and what of it was
	// applied: across the ground, and up or down.
	struct Tally
	{
		float         asked = 0.0f;  // units across the ground, summed
		float         applied = 0.0f;
		float         askedZ = 0.0f;  // units up (down below 0), summed
		float         appliedZ = 0.0f;
		float         askedX = 0.0f;  // the asked steps summed as vectors (units, in its own frame): the way the engine walked it (GraphChannels::LocalWayOf)
		float         askedY = 0.0f;
		std::uint32_t calls = 0;

		void Add(const Delta& a_asked, const Delta& a_applied)
		{
			asked += a_asked.LengthXY();
			applied += a_applied.LengthXY();
			askedZ += a_asked.z;
			appliedZ += a_applied.z;
			askedX += a_asked.x;
			askedY += a_asked.y;
			++calls;
		}
	};
}
