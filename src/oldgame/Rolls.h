#pragma once

#include <cstdint>
#include <span>
#include <vector>

// The same enemy at a leveled spot on old Fallout 4, the game's side. What is decided is in oldgame/RollRules.h. This is the one
// part of the core that patches the game's code, at two calls inside the leveled actor's resolver. Off, with a reason in the log,
// unless every address it needs is there (oldgame/Parts.h) and both calls lead where they were read to.
//
// The game builds an enemy on whatever thread loads it. All else here is on the main thread between frames.
namespace OldGame::Rolls
{
	// As the plugin loads, before the game runs any of it. False: nothing was patched, and the part stays off.
	bool Install();

	void Welcomed(std::uint64_t a_session);
	void Left();
	void Hear(std::span<const std::uint8_t> a_data);

	// One frame in the world, a_enemies for whether shared enemies are on.
	void Frame(bool a_enemies);

	// What is to be sent, reliably and in order.
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOut();
}
