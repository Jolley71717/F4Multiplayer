#pragma once

#include "game/PingGestures.h"

#include <cstdint>
#include <string>
#include <string_view>

// Friends on the compass: a colored shape per player in the same cell or worldspace, drawn into
// the HUD's compass widget (Scaleform), clamped to the edge when they're behind you, with an arrow
// when they are above or below you (PingGestures::LevelOf); and each player's ping
// (Party, PingRules), a ring in their color.
namespace Compass
{
	// Works out where each friend is; the markers (and the HUD messages) are written from inside the HUD's
	// own update, which this hooks the first time the HUD is up. Every frame.
	void Frame();

	// What a player's marker looks like ("pink diamond"), in the player's language, for the player list.
	[[nodiscard]] std::string MarkerName(std::uint32_t a_playerId);

	// The same marker's color (0xRRGGBB) and shape (0 circle, 1 square, 2 diamond, 3 triangle), for the multiplayer menu to draw it.
	[[nodiscard]] std::uint32_t MarkerColor(std::uint32_t a_playerId);
	[[nodiscard]] int           MarkerShape(std::uint32_t a_playerId);

	// The arrow for a friend at that place (their state's cell or worldspace, and height): above or below our player, none
	// for one who is not in our interior or our land. One memory for the compass and the Pip-Boy's maps (FriendMap), so they
	// agree. Main thread.
	[[nodiscard]] PingGestures::Level FriendArrow(std::uint32_t a_playerId, std::uint32_t a_cell, std::uint32_t a_worldspace, float a_z);

	[[nodiscard]] std::string Describe();

	// Whether a menu's updates have stopped while the HUD's go on: the power armor HUD, let go when the player gets out of
	// the armor, leaves the count of markers it showed as it was, and the HUD would be touched every frame for them. Told
	// each frame how many updates each has had; stopped after FRAMES frames in a row with the HUD's moving and its not
	// (a frame it just missed is not one). Free of the game, so it is tested.
	struct Stopped
	{
		static constexpr std::uint32_t FRAMES = 3;

		std::uint32_t hudSeen = 0;
		std::uint32_t menuSeen = 0;
		std::uint32_t still = 0;

		bool Frame(std::uint32_t a_hudAdvances, std::uint32_t a_menuAdvances)
		{
			if (a_menuAdvances != menuSeen) {
				still = 0;
			} else if (a_hudAdvances != hudSeen) {
				++still;
			}
			hudSeen = a_hudAdvances;
			menuSeen = a_menuAdvances;
			return still >= FRAMES;
		}
	};
}
