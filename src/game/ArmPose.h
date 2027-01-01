#pragma once

#include <cstdint>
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

	// Our player's animation update, hooked for what is laid over it (an arm here, CrawlPose's crawl). Once; main thread.
	void HookPlayer(RE::Actor* a_player);

	// The animation of this actor was just stepped. Any thread that steps one; nothing while no arm is held.
	void AfterAnimation(RE::Actor* a_actor);
}
