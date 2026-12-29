#pragma once

#include <optional>

// The arrow by a friend's marker (GitHub #511), over it when they are above our player, under it when below: how much
// higher they are, as the shared rule wants it (PingGestures::LevelOf, on at LEVEL_ON metres, off under LEVEL_OFF). Free
// of the game, so it is unit tested.
namespace HeightArrow
{
	inline constexpr float UNITS_TO_METERS = 0.0142875f;  // Fallout 4's units

	// In metres, from the two heights in the game's units; none when they are not in our interior or our land.
	constexpr std::optional<float> Above(bool a_together, float a_ourZ, float a_theirZ)
	{
		return a_together ? std::optional{ (a_theirZ - a_ourZ) * UNITS_TO_METERS } : std::nullopt;
	}
}
