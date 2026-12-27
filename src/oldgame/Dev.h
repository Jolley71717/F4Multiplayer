#pragma once

#include "DevCommands.h"

#include <string>
#include <string_view>

// TEST BUILD ONLY, never merged: the dev channel (DevChannel.h) on old Fallout 4, with the current game's virtual pad
// (game/VirtualPad.h) and two commands of its own. Only with bDevChannel = true, which is off by default. Without it nothing
// here runs and the game's XInput imports are left alone.
namespace OldGame::Dev
{
	// At plugin load, after the settings are read, with the dev channel on: the pad's import hooks and the listener.
	void Start();

	// Once the game's data is there, and then each frame on the main thread: the game runs on behind other windows, the pad is
	// read there and the desktop's keyboard and mouse are not.
	void Background();

	// Each frame in the world or at the main menu, on the main thread: steps a walkto and an aimat.
	void Frame();

	[[nodiscard]] DevCommands::Handler Find(std::string_view a_name);
	[[nodiscard]] std::string          Help();
}
