#pragma once

#include "StoryWire.h"
#include "SavedIds.h"

#include <cstdint>
#include <string>
#include <vector>

// The built pieces that aliases of a quest mod's shared story hold in the host's game (common/AliasPieces.h), held by our copies
// of them in ours (AliasFills.h). With the plan alone: a session that shares no quest mods has none of it. Main thread, but the
// record's functions.
namespace StoryAliases
{
	// Each frame, in a session or not, after StoryShare's.
	void Frame(bool a_inSession, bool a_hosting);

	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	void OnAliasPiece(const Protocol::AliasPiece& a_msg);
	void OnWelcome();         // the server tells afresh, and is told afresh
	void OnSessionEnded();    // while the copies still stand
	void OnGameLoaded();      // the aliases our copies were in are another world's
	void CopyGoes(std::uint32_t a_copy);  // a copy of ours is about to be deleted, or to wait for it

	// A save holds none of our copies in an alias: out before it, in again after it.
	void BeforeSave();
	void AfterSave();

	// What the save holds of them all the same ('ALIP').
	[[nodiscard]] std::vector<std::uint8_t> SaveRecord();
	void                                    LoadRecord(const std::vector<std::uint8_t>& a_bytes, const SavedIds::ToOurs& a_toOurs);
	void                                    RevertRecord();

	// For net status: "aliases: told=1 ours=1 ..."
	[[nodiscard]] std::string Describe();
}
