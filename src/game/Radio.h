#pragma once

#include <string>
#include <string_view>

// The radio's side of the game: which stations are heard here, which song each one plays and where in it (common/RadioRules.h
// has the rules). So far it only measures and tries, for the dev channel: nothing here runs in a player's game.
namespace Radio
{
	// Dev: radio [all] | radio on|off | radio stations | radio hold [stationHex] | radio release <stationHex> |
	// radio play <soundHex> <secondsLeft> [stationHex] | radio line <infoHex> <response> <voiceTypeHex> <fromSeconds> [stationHex] |
	// radio seek|seekall <seconds> [stationHex] |
	// radio watch <seconds> | radio watch stop (docs/DEV-CHANNEL.md). Main thread.
	[[nodiscard]] std::string Command(std::string_view a_args);

	// Before a load: whatever is held is forgotten.
	void BeforeLoad();

	// Once a frame, while the dev channel is on: a watch's look at the stations. Main thread.
	void DevFrame();
}
