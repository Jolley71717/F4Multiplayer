#pragma once

#include "Server.h"
#include "oldgame/OldGameRules.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// The server an old Fallout 4 (1.10.163) runs in its own game for friends who come through Steam. No game needed, so the tests
// start it as the game does.
namespace OldGameRules
{
	// Its sessions are the old game's alone, so they are kept apart from the current game's files in the same folder, one for all
	// characters. SessionFile::Save writes beside it and swaps it in, with the one before as the backup.
	inline constexpr std::string_view SESSION_FILE = "F4Multiplayer.oldgame.session";
	inline constexpr std::string_view BAN_FILE = "F4Multiplayer.bans";  // one list for all this PC hosts, as on the current game

	struct Hosting
	{
		std::uint16_t                        port = 7779;
		std::size_t                          maxPlayers = 4;
		std::string                          password;
		std::uint64_t                        identity = 0;  // our own game's (Server::Options::hostIdentity)
		std::optional<std::filesystem::path> folder;        // none: nothing is kept
		bool                                 saveSession = true;
	};

	[[nodiscard]] inline Server::Options HostOptions(Hosting a_hosting)
	{
		Server::Options options;
		options.port = a_hosting.port;
		options.maxPlayers = a_hosting.maxPlayers;
		options.password = std::move(a_hosting.password);
		// Only our own game comes over UDP, so the port is on 127.0.0.1 and Windows has no firewall question to ask. Nobody is
		// asked about by hand: there is no page for it here, and over Steam only the lobby's members and our Steam friends get
		// this far. One who comes without the lobby has seen no mark of its game version, so the server's own check of it counts.
		options.udpLoopbackOnly = true;
		options.approveJoins = false;
		options.hostIdentity = a_hosting.identity;
		options.saveSession = a_hosting.saveSession;
		if (a_hosting.folder) {
			options.sessionFile = (*a_hosting.folder / SESSION_FILE).string();
			options.banFile = (*a_hosting.folder / BAN_FILE).string();
		}
		return options;
	}
}
