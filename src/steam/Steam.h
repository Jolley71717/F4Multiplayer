#pragma once

#include "steam/SteamApi.h"

// Steam lobbies, invites and "Join Game", on top of the game's own Steam connection.
// Main thread only, except where noted.
namespace Steam
{
	// The game is old Fallout 4, a_version (docs/OLDGEN.md). Its Steam library is asked another way (OldLibrary.h). Every
	// connection goes through Steam's relays only, which is set and read back each time, or there is no Steam. Our lobby is
	// marked with the version, and one marked otherwise isn't joined.
	// Before anything else here.
	void UseForOldGame(std::string_view a_version);

	// Every frame: finishes setting up once the game has started Steam, then handles lobby events.
	void Frame();

	// Steam is running in this game and has everything we need.
	[[nodiscard]] bool Available();

	// Why not, for the log ("" when it is).
	[[nodiscard]] std::string Unavailable();

	// A friend's invite or Join Game came while we host, and was turned down (we can't be in two sessions). Once.
	[[nodiscard]] bool TakeRefusedJoin();

	// The lobby the player asked to join couldn't be entered: it is gone, full or closed, or Steam didn't answer. Returned once.
	[[nodiscard]] bool TakeFailedJoin();

	// The lobby the player asked to join is another game version's, this one, and was left (UseForOldGame only). Once.
	[[nodiscard]] std::optional<std::string> TakeOtherGame();

	// UseForOldGame: sets every connection made from now on to go through Steam's relays only, and reads that back.
	[[nodiscard]] bool HoldRelayOnly();

	[[nodiscard]] SteamApi::SteamId LocalId();
	[[nodiscard]] std::string       PersonaName();
	// A friend's Steam name ("" when Steam doesn't know them).
	[[nodiscard]] std::string NameOf(SteamApi::SteamId a_id);

	// Hosting keeps a friends-only lobby open, so friends can join from the Steam overlay or friends
	// list, and accepts connections from its members and from Steam friends.
	// a_forceRelay: bForceSteamRelay (net/RelayRule.h).
	void StartHosting(std::size_t a_maxPlayers, bool a_forceRelay);
	void StopHosting();

	// The host the player chose to join (accepted an invite or clicked "Join Game"). Returned once.
	[[nodiscard]] std::optional<SteamApi::SteamId> TakeJoinTarget();

	// Right before each connection to a host: sets whether it goes through Steam's relays only (net/RelayRule.h). False: it
	// must, and Steam couldn't be set to it, so it isn't to be made.
	[[nodiscard]] bool Reach(SteamApi::SteamId a_host, bool a_forceRelay);

	// A developer command's (`steam buffer`): how many KB Steam lets wait for one player, or its own default again (none), so
	// that it refuses messages in an ordinary world (steam/SendQueue.h). What it reads back, or what went wrong.
	std::string SetSendBuffer(std::optional<std::int32_t> a_kilobytes);

	// A developer command's (`steam rate`): how many KB a second Steam sends to one player, or its own default again (none), so
	// that what it lets wait stays there long enough to be full.
	std::string SetSendRate(std::optional<std::int32_t> a_kilobytes);

	// Opens the Steam overlay's invite dialog for the current lobby.
	bool OpenInviteDialog();

	// Joins a host's lobby by lobby ID, or a host directly by their Steam ID.
	void Join(SteamApi::SteamId a_id);

	// Leaves the lobby we joined (not our own: StopHosting does that), when the player leaves a
	// friend's session from the menu.
	void Leave();

	// We are hosting and our friends-only lobby is open (so "Join Game" and invites work).
	[[nodiscard]] bool LobbyOpen();

	// Steam friends who are hosting a Fallout 4 co-op game right now: the lobby their rich presence
	// advertises (or the lobby Steam says they're in). For the menu's "join a friend" page.
	struct JoinableFriend
	{
		SteamApi::SteamId id = 0;
		SteamApi::SteamId lobby = 0;
		std::string       name;
	};
	struct FriendScan
	{
		std::size_t                 friends = 0;  // Steam friends
		std::size_t                 online = 0;
		std::size_t                 inGame = 0;   // in Fallout 4, as far as Steam tells us
		std::vector<JoinableFriend> hosting;
	};
	[[nodiscard]] FriendScan                  ScanFriends();
	[[nodiscard]] std::vector<JoinableFriend> JoinableFriends();  // ScanFriends().hosting

	// Steam hands out a friend's rich presence only once it's been asked for: this asks for every
	// online friend's and returns how many were asked. The answers come in over the next moment, each
	// counted in PresenceUpdates(), after which ScanFriends sees a host's lobby.
	std::size_t                 RefreshFriends();
	[[nodiscard]] std::uint32_t PresenceUpdates();

	// Dev: one line per Steam friend (state, game, lobby, "connect" presence).
	[[nodiscard]] std::string DescribeFriends();

	[[nodiscard]] std::string Describe();

	// Developer test: sends a message to our own Steam ID, or reports what arrived.
	std::string SelfTest(bool a_send);
}
