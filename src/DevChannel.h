#pragma once

#include "DevCommands.h"

#include <filesystem>
#include <string>
#include <string_view>

// Developer control channel: a line-based text protocol on 127.0.0.1 that lets local
// test tools query game state and run console commands.
//
// Safety:
//   - disabled unless bDevChannel = true in F4Multiplayer.ini
//   - bound to the loopback interface only
//   - every connection must first send "auth <token>"; the token is regenerated each
//     launch and written to Documents/My Games/Fallout4/F4SE/F4Multiplayer_dev.token,
//     which only the current Windows user can read
namespace DevChannel
{
	// Starts the listener on a background thread if enabled in the config.
	void Start();

	// The same with other commands in place of all of DevCommands' (old Fallout 4's core, a test build only).
	struct Commands
	{
		DevCommands::Handler (*find)(std::string_view a_name) = nullptr;
		std::string (*help)() = nullptr;
	};
	void Start(const Commands& a_commands);

	// A dev file next to the token (Documents/My Games/Fallout4/F4SE/<name>), or empty without a Documents folder.
	[[nodiscard]] std::filesystem::path DevFile(std::string_view a_name);
}
