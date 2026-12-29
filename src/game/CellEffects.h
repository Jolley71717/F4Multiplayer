#pragma once

#include <string>

// Debris, effects and explosions in a cell that isn't loaded are left out (CellEffect.h says why: the engine hung them on
// the cell's node, or searched its physics world, without asking whether it has one, so a quest stage that cripples a
// robot somewhere else crashed the game). This
// patches the engine (1.11.240, by Address Library ID) and asks CellEffect's rules.
namespace CellEffects
{
	// At plugin load: the two calls of the debris's constructor, the effect's attach and an explosion's two passes go through
	// hooks of ours, once each is checked to be 1.11.240's. One that isn't (another version, another plugin's patch) is left alone, logged. Whether
	// all are in.
	bool Install();

	// For `net status`: which hooks are in, and how many debris pieces, effects and explosions were left out.
	[[nodiscard]] std::string Describe();
}
