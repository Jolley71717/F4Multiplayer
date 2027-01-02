#pragma once

#include "Protocol.h"

#include "game/RaidHold.h"
#include "game/SavedIds.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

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

	// Whether that quest is a raid of our player's underway, by what Frame read last; no while a save loads. Any thread.
	[[nodiscard]] bool Underway(std::uint32_t a_quest);

	// Our player's raids as Frame read them last, those agreed and not begun too. None: not read since a load. Any thread.
	[[nodiscard]] std::optional<std::vector<RaidHold::Raid>> Raids();

	// Reads the raids underway when that is due (RaidHold::Reading). The main thread, each frame, before anything asks.
	void Frame();

	// Another world is loaded, or about to be: what was read of the one before is forgotten.
	void OnGameLoaded();

	// Our player's raids as the server is told them, those over with dead among them (RaidDeaths::Record::Told). Main thread.
	[[nodiscard]] std::vector<Protocol::SettlementRaid> Told();

	// An actor of our world falls or died: judged as the raids are next read, at once if DiedInOurs asks. Any thread.
	void NoteDeath(std::uint32_t a_refId);
	// Whether it died in a raid of our player's, however long ago (RaidDeaths.h). Main thread.
	[[nodiscard]] bool DiedInOurs(std::uint32_t a_refId);

	// Who died in our raids goes with our save ('RAID').
	[[nodiscard]] std::vector<std::uint8_t> SaveRecord();
	void                                    LoadRecord(std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs);
	void                                    RevertRecord();
}
