#pragma once

#include "Protocol.h"

#include <string>
#include <string_view>
#include <vector>

// The play-along bots' dev commands and hotkeys (PlayAlongPlan.h says what they decide; docs/PLAY-ALONG.md how a session
// runs): dev channel only (bDevChannel), never a player's feature. Main thread only.
//  - follow <player N | off>: the friend bot after a friend, as play-along keeps it (FriendBot::Follow).
//  - assist on|off: with follow, fight what the leader fights.
//  - patrol <course> | record | save | ...: a course of points walked in a loop with the virtual pad, for the movement
//    comparison; the courses live in F4Multiplayer-patrol.txt next to the plugin's ini.
//  - mark [note]: "MARK n by player p" in this game's log with where everyone is, the running quests' stages and the
//    session, and the same mark asked of every other game in the session (Protocol::DevMark).
namespace PlayAlong
{
	std::string FollowCommand(std::string_view a_args);
	std::string AssistCommand(std::string_view a_args);
	std::string PatrolCommand(std::string_view a_args);
	std::string MarkCommand(std::string_view a_args);

	// The hotkeys (iKeyMark, iKeyMoveMode; Hotkeys reads them only with the dev channel on).
	void MarkKey();
	// Switches the stand-ins' engine movement mode (the dev command `puppetdrive move on|off`, called by its name, so this
	// builds and runs on a branch without it: the HUD says what the command answered) and says so on the HUD.
	void MoveModeKey();

	// Each frame, after the dev commands' (a patrol's leg).
	void Frame();

	// Another player's game wrote a mark: with the dev channel on, this game writes the same mark to its log.
	void OnRemoteMark(const Protocol::DevMark& a_mark);

	// The marks to send (Session sends them while in a session).
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();
}
