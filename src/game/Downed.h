#pragma once

#include "Protocol.h"

// Downed and revive: in a session with friends, a lethal hit knocks the player down instead of
// killing them (the game's "essential" state, held down until helped). A friend who stays next
// to them for 2 s helps them up; after 45 s, when they give up, or once every friend is down or dead
// too, they die as usual. The host's session rules can change those times and limit it (SetRules).
// Main thread only.
namespace Downed
{
	// At load: the player camera's push of its current state onto its return stack keeps where a transition goes, not the
	// transition itself (DownRules::Camera::Pushed): a down, a knock-down or the death camera started in the camera's way
	// back from a down looped it. False when no call to the push was hooked (the way back's net still undoes a loop).
	bool Install();

	// The session's rules (HostRules): out of a session (a_session 0), the defaults. The revive count is the session's: kept
	// through a welcome back into the same one (DownRules::Self::SetRules).
	void SetRules(const Protocol::SessionRules& a_rules, std::uint64_t a_session);

	// Call every frame. a_withFriends: in a session with at least one other player.
	void Frame(bool a_withFriends);

	// On the ground: down, or helped and getting up.
	[[nodiscard]] bool IsDown();

	// The game's data is in (kGameDataReady): the magic effects' tests for an essential actor are marked (DownRules::EssentialAnswer).
	void OnDataReady();

	// No save may be made now: on the ground, or bled out and not yet loaded (DownRules::Self::HoldsSaves). Any thread
	// (the save gate, AutoSave, asks it inside the engine's SaveGame); as of the last frame's, help-up's or load's change.
	[[nodiscard]] bool HoldsSaves();

	// The session lets downed players crawl (bDownedCrawl).
	[[nodiscard]] bool CrawlRule();

	// Down and still waiting for help: what friends are told (status `downed`), so they stop helping once one has.
	[[nodiscard]] bool WaitsForHelp();

	// The game's own down of a player a script keeps essential (DiMA's memories): the game stands them up again by itself. Not
	// down for friends, and not dead either, which the game's IsDead says of it.
	[[nodiscard]] bool DownForScript();

	// Die now instead of waiting for help.
	void GiveUp();

	// A friend helped us up (playerId = the friend).
	void ApplyRevive(const Protocol::Revive& a_revive);

	// The server's word: everybody is down, and our player starts again with the group (SessionRules::groupRestart).
	void StartAgain(const Protocol::GroupDown& a_msg);

	// A friend's downed state, from their status.
	void SetFriendDown(std::uint32_t a_id, bool a_down);
	void OnPlayerLeft(std::uint32_t a_id);

	// The essential flag we set must never be written into a save.
	void OnBeforeSave();

	// The save is written: still down, the flags go back on at once. Main thread (a save's message comes there).
	void OnAfterSave();

	// A save was loaded: whatever state we were in belongs to the old game.
	void OnGameLoaded();

	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// Forgets friends and pending messages (the next Frame without friends clears the rest).
	void Reset();

	// Dev (`rules cut on|off`), for this run: a get-up's camera goes from the bleed-out camera to its view at once, with no
	// transition. A down that the engine begins while that transition runs has its first frame's camera far from the
	// player (it begins it off the main thread); with this on there is no transition for it to begin in. Off at start:
	// it costs the glide back up to the view on every get-up.
	void SetHelpUpCut(bool a_on);

	[[nodiscard]] std::string Describe();
}
