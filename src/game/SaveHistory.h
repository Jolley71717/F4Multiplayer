#pragma once

#include "game/RecordHistory.h"
#include "game/WentBack.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// Our co-save records of the items shared between players, kept outside the saves too (RecordHistory: why), one file for each
// character in the folder of the sessions. main.cpp hands over the records as it writes and reads them. A character without a name and
// with ID 0 (coc from the main menu) has none: every such character has that ID.
namespace SaveHistory
{
	using ToOurs = std::function<std::optional<std::uint32_t>(std::uint32_t)>;

	// The co-save being written, or the one being read, holds this record. On the save's or load's thread.
	void Holds(std::uint32_t a_type, std::uint32_t a_version, std::span<const std::uint8_t> a_bytes);
	// F4SE's revert, before a load and a new game; and as a co-save begins to be written.
	void Begin();
	// The co-save is written.
	void Saved();
	// The co-save is read. a_toOurs: F4SE's, from the save's load order to the game's.
	void Read(const ToOurs& a_toOurs);

	// The load of the save a_name begins (F4SE's kPreLoadGame): when it was written.
	void OnBeforeLoad(std::string_view a_name);

	// The saves in the game's folder as they lie there now, each with its file's time. Of every character.
	[[nodiscard]] std::vector<WentBack::Save> Files();
	// The one of this name (with or without ".fos", or a folder before it), if it is there.
	[[nodiscard]] std::optional<WentBack::Save> File(std::string_view a_name);

	// The load is done (main thread), before anything uses the records. A save that said nothing of ours has those its world
	// had last put back, each through a_restore.
	void AfterLoad(const std::function<void(const RecordHistory::Record&, const ToOurs&)>& a_restore);
}
