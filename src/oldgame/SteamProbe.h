#pragma once

// A check for one run on old Fallout 4: whether the running Steam client hands the old game the interfaces the mod's messages
// go over (oldgame/SteamProbeRules.h). It is a check only. No lobby is made, no player is written to, nothing is listed or
// searched, and the log gets no account name, Steam ID or address.
namespace OldGame::SteamProbe
{
	// Each frame, main thread. Does nothing once the check is over.
	void Frame();
}
