#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>

// The engine's own movement of a puppet between our updates (public issue #679). Our update puts a puppet on its path
// (Actor::SetPosition, the character controller with it), and then, before our next update, the engine moves it again (in
// each actor's job, +DB9C00, the engine's movement step +C66910 comes first and our update, Actor::Update, last: so this is
// the next frame's step; EngineDrive.h has the order, and a mode that lets that step move the body with our step instead):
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

	// Whether a puppet's height is ours alone, with no footing on our ground (Mode::kAir): its friend is off the ground by their
	// states, or what puts it says so (Puppets::Motion::ownHeight: a driver on the seat of the vehicle shown here). Let through
	// there, the character controller's fall pulled the seated body down between two of our updates and the next lifted it back.
	[[nodiscard]] constexpr bool OwnsHeight(bool a_inAir, bool a_ownHeight) { return a_inAir || a_ownHeight; }

	// Whether the engine is kept from writing where a puppet's body got to in a step of the physics (Puppets::ControllerPlaceHook): one
	// whose height is given to it (a driver on their seat), while our update is what puts it somewhere.
	[[nodiscard]] constexpr bool KeepsPlace(bool a_ownHeight, bool a_placedByUs, bool a_aiAllowed, bool a_held) { return a_ownHeight && a_placedByUs && !a_aiAllowed && !a_held; }

	struct Air
	{
		std::chrono::steady_clock::time_point until{};

		// Each of our updates: whether its height is ours alone (OwnsHeight).
		void Saw(bool a_owns, std::chrono::steady_clock::time_point a_now)
		{
			if (a_owns) {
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
