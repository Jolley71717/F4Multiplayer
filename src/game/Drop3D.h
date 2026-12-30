#pragma once

#include "game/Drop3DJournal.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace RE
{
	class NiAVObject;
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

	// a_root's nodes' addresses, depth first, into a_out (at most its size; a_capped: there were more, or deeper than kept).
	// Main thread only: the engine changes the tree only there or in its jobs, which do not run while a frame of ours does.
	// Addresses only: what they name is read for the walk and nothing else.
	std::size_t Nodes(RE::NiAVObject* a_root, std::span<std::uintptr_t> a_out, bool& a_capped);

	// a_ref's 3D is about to be dropped or swapped by work the engine queues (a disable, a switch into a power armor frame, an
	// update of its model): its nodes, every one, are held until HOLD_FRAMES of our frames have passed, so that none is freed
	// in the engine's task drain. The root alone is not enough: a worn part is detached by a task of its own and freed there
	// (HeldTree.h), so a stand-in's tree is also held each frame while our gear work or rebuild may have one queued
	// (DeferredDelete::HoldTree). That drain (DynamicJobList's step +BD7240) first lets go of the scene walk's own references to
	// its nodes (+4C18D0) and runs the queued tasks (+C35690) before it waits for the walk (+16884A0): a node whose last
	// reference a task drops there is freed while the walk (+4C1A30 -> +4E5E70) may still read it. Our frames run after that
	// wait, so the hold ends where nothing walks it. Note holds too. Main thread only (else not held).
	void Hold(RE::TESObjectREFR* a_ref);

	// Once a frame of ours, main thread: lets go of the nodes held HOLD_FRAMES frames ago.
	void Frame();
	constexpr std::uint32_t HOLD_FRAMES = 2;

	// For the crash report only: read on the crashing thread, never locked.
	const Journal& ForCrash();

	// The nodes held now.
	std::size_t Held();

	// Counts, for net status.
	std::string Describe();
}
