#pragma once

#include <string>
#include <string_view>

// The radio's side of the game: which stations are heard here, which song each one plays and where in it (common/RadioRules.h
// has the rules). So far it only measures, for the dev channel: nothing here runs in a player's game.
namespace Radio
{
	// Dev: radio [all] | radio on|off | radio play <soundHex> <secondsLeft> [stationHex] | radio seek|seekall <seconds> [stationHex] |
	// radio watch <seconds> | radio watch stop (docs/DEV-CHANNEL.md). Main thread.
	[[nodiscard]] std::string Command(std::string_view a_args);

	// Once a frame, while the dev channel is on: a watch's look at the stations. Main thread.
	void DevFrame();
}
