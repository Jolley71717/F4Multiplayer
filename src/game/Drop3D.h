#pragma once

#include "game/Drop3DJournal.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace RE
{
	class TESObjectREFR;
}

// Every 3D a friend's stand-in, frame copy or light has the engine drop or rebuild, said in the log with the thread, the
// root, its parent and its node count, and kept in the journal the crash report looks in (Drop3DJournal.h).
namespace Drop3D
{
	using Journal = Drop3DJournal::Journal<>;

	// a_ref is about to be disabled, or asked to build its 3D again (a_what). a_player: whose. a_sinceRebuild: how long ago a
	// rebuild of ours was asked for it, if one was. Main thread, or the load's thread in the flush before a save or load (said so).
	void Note(Drop3DJournal::What a_what, RE::TESObjectREFR* a_ref, std::uint32_t a_player, std::optional<std::chrono::steady_clock::duration> a_sinceRebuild = std::nullopt);

	// For the crash report only: read on the crashing thread, never locked.
	const Journal& ForCrash();

	// Counts, for net status.
	std::string Describe();
}
