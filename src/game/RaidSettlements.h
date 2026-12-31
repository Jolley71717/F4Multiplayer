#pragma once

// Whether a settlement is our player's, a raid of theirs on it included (RaidHold.h has the rule).
namespace RaidSettlements
{
	// The workbench's owner is our player's NPC or PlayerFaction: the way a settlement becomes the player's
	// (WorkshopScript.SetOwnedByPlayer) makes the player's NPC its owner, and losing it clears that. On a save from normal play the
	// owners matched the script's own OwnedByPlayer on all 23 workbenches (the rig, 2026-11-04). Any thread.
	[[nodiscard]] bool OwnerIsPlayer(RE::TESObjectREFR* a_bench);

	// OwnerIsPlayer, or a raid of our player's on that settlement is underway: what the session is told of it. The raids are those
	// Frame read last, the same for every thread; the main thread reads them itself where there is no reading since a load.
	[[nodiscard]] bool Owns(RE::TESObjectREFR* a_bench);

	// Reads the raids underway when that is due (RaidHold::Reading). The main thread, each frame, before anything asks.
	void Frame();

	// Another world is loaded, or about to be: what was read of the one before is forgotten.
	void OnGameLoaded();
}
