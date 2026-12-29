#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace RE
{
	class Actor;
}

// An actor's eyes held shut, for a kiss (Kiss.cpp), by the blink the game itself makes.
//
// Each drawn face has a BSFaceGenAnimationData with a blink that goes through stages by a timer. The face's step (+6D1630, ID
// 2209139, called for each drawn frame by the head's node, +6E8F00 ID 2209487) runs the blink (+6D0D40, ID 2209126) and lays its
// value over the two eyelid morphs last, after speech and expressions. Going down the lids are at 1 - timer / fBlinkDownTime,
// and with the timer run out all the way shut. So the stage and the timer written again each frame hold the lids where we want.
//
// Nobody is left with their eyes shut: a blink no longer written goes on by itself, down and up again, in less than half a
// second. Nothing of it is saved. A dead one's lids are another matter (stages 4 and 5) and are never touched.
namespace Eyelids
{
	// The stages, by the game's own names for them (+6D21C0, ID 2209142).
	enum class Stage : std::int32_t
	{
		kPreBlink = 0,  // open, until the next one
		kDown = 1,
		kUp = 2,
		kLookingDown = 3,
		kDead = 4,
		kPreDead = 5,
	};
	inline constexpr float DOWN_LASTS = 0.2f;  // seconds, the game's setting fBlinkDownTime
	inline constexpr float UP_LASTS = 0.17f;   // fBlinkUpTime

	struct Blink
	{
		Stage stage = Stage::kPreBlink;
		float left = 0.0f;  // of the stage, in seconds
	};
	constexpr float Part(float a_part) { return a_part > 0.0f ? std::min(a_part, 1.0f) : 0.0f; }  // 0 for what is no number
	// a_part of the way shut, to be written each frame. The step takes its frame's time off before it looks.
	constexpr Blink Held(float a_part) { return { Stage::kDown, (1.0f - Part(a_part)) * DOWN_LASTS }; }
	// From there they open, as from a blink.
	constexpr Blink Opening(float a_part) { return { Stage::kUp, Part(a_part) * UP_LASTS }; }
	constexpr bool  Living(Stage a_stage) { return a_stage >= Stage::kPreBlink && a_stage <= Stage::kLookingDown; }

	// Main thread. False: the actor has no such face, or a dead one.
	bool Hold(RE::Actor* a_actor, float a_part);
	bool Open(RE::Actor* a_actor, float a_part);
	// How far shut the left one was last drawn, 0 to 1, or none without such a face.
	std::optional<float> Drawn(RE::Actor* a_actor);
}
