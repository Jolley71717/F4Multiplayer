#pragma once

#include "game/HeadReach.h"

#include <cstdint>
#include <optional>
#include <string>

namespace RE
{
	class Actor;
}

// Holds an actor's hand at a place in the world, over whatever animation plays (ArmReach.h has the arithmetic). The animation
// graph writes each bone's local turn within the actor's animation update (+130E630 ID 2256660, +13998F0 ID 2258070: into the
// bone's node when it has one, else into the skeleton's flattened tree); the two joints are turned right after it, before the
// world places are worked out from them. The next step writes them afresh, so nothing is left to undo. For two
// friends' hands (Together.cpp) and the dev command `armpose`.
//
// A head is held the same way, by the bones from the lower spine up (HeadReach.h), for Kiss.cpp. An actor may have both: the
// spine goes first, as the arms hang from it.
namespace ArmPose
{
	// Main thread. The hand goes to this place until Release, or until the actor dies or has no 3D.
	// a_weight: how far there from where the animation has it (1: all the way). Asked again each frame, it goes on from the last.
	std::string Hold(RE::Actor* a_actor, bool a_left, float a_x, float a_y, float a_z, float a_weight = 1.0f);
	std::string Release(RE::Actor* a_actor);
	// The same by form ID, for an actor that may be gone: another may get its ID.
	void Forget(std::uint32_t a_actor);
	// For each arm held: how far the hand is from the place asked for, and how far the engine's own hand was from where we put
	// it a frame before (near 0: the pose holds).
	std::string Describe();

	// Main thread. The head goes to a_goal, a_weight of the way, until ForgetHead, or until the actor dies or has no 3D. No goal:
	// nothing is turned, and HeadOf tells where the animation has it. Past 32 heads one more isn't held. Asked again each frame, it goes on from the last. Why not
	// otherwise, or none.
	const char* HoldHead(RE::Actor* a_actor, const std::optional<HeadReach::Goal>& a_goal, const HeadReach::Settings& a_settings, float a_weight);
	void        ForgetHead(std::uint32_t a_actor);
	struct Head
	{
		std::optional<HeadReach::Bone> animated;       // as the animation has it, in the world: none until it was stepped once
		float                          off = -1.0f;    // of the mouth from the goal, had it gone all the way
		float                          slip = -1.0f;   // the engine's own mouth from where it was put a frame before (near 0: it holds)
		float                          worst = 0.0f;   // of the slips
		std::uint32_t                  frames = 0;     // turned
		const char*                    why = "not held";
	};
	[[nodiscard]] Head HeadOf(std::uint32_t a_actor);
	// Main thread. The HEAD bone in the world as it was last drawn, held or not.
	[[nodiscard]] std::optional<HeadReach::Bone> HeadDrawn(RE::Actor* a_actor);

	// The animation of this actor was just stepped. Any thread that steps one; nothing while no arm and no head is held.
	void AfterAnimation(RE::Actor* a_actor);
}
