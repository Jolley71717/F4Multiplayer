#pragma once

#include <cmath>
#include <cstdint>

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
// its legs; only the body's displacement is dropped. Kept free of the game so it can be tested.
namespace StandInMove
{
	// Dev: puppetdrive engine let|hold|all. kLet is what shipped: the engine moves it as it likes.
	enum class Mode : std::uint8_t
	{
		kLet,
		kHold,  // across the ground only
		kAll,   // across the ground and up or down
	};

	[[nodiscard]] inline const char* Name(Mode a_mode)
	{
		return a_mode == Mode::kAll ? "all" : a_mode == Mode::kHold ? "hold" : "let";
	}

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
	// (kHold), or none (kAll). One it is not held from gets all of it: Kept(asked, Mode::kLet).
	[[nodiscard]] inline Delta Kept(const Delta& a_asked, Mode a_mode)
	{
		switch (a_mode) {
		case Mode::kHold:
			return { 0.0f, 0.0f, a_asked.z };
		case Mode::kAll:
			return {};
		default:
			return a_asked;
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
		std::uint32_t calls = 0;

		void Add(const Delta& a_asked, const Delta& a_applied)
		{
			asked += a_asked.LengthXY();
			applied += a_applied.LengthXY();
			askedZ += a_asked.z;
			appliedZ += a_applied.z;
			++calls;
		}
	};
}
