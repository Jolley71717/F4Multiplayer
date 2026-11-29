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
// time and the turn. Held (Mode::kHold), a puppet our update places keeps the engine's vertical part (its fall and its
// footing on the ground) and loses the walk across the ground: its path is ours alone, so what is drawn is where we put it.
// The desired speed is still given for its legs; only the body's displacement is dropped (that the legs play on is for the
// rig to show). Not proven in a game: that the walk comes through this call (the probe's engine columns say). Kept free of
// the game so it can be tested.
namespace StandInMove
{
	// Dev: puppetdrive engine let|hold. kLet is what shipped: the engine moves it as it likes.
	enum class Mode : std::uint8_t
	{
		kLet,
		kHold,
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
		return a_mode == Mode::kHold && a_placedByUs && !a_aiAllowed;
	}

	// The delta the engine is let apply: all of it, or held, only its vertical part.
	[[nodiscard]] inline Delta Kept(const Delta& a_asked, bool a_hold)
	{
		return a_hold ? Delta{ 0.0f, 0.0f, a_asked.z } : a_asked;
	}

	// For the probe and the dev output: what the engine asked to move a puppet by across the ground since our last update, and
	// what of it was applied.
	struct Tally
	{
		float         asked = 0.0f;  // units across the ground, summed
		float         applied = 0.0f;
		std::uint32_t calls = 0;

		void Add(const Delta& a_asked, const Delta& a_applied)
		{
			asked += a_asked.LengthXY();
			applied += a_applied.LengthXY();
			++calls;
		}
	};
}
