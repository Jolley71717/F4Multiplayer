#pragma once

#include "Protocol.h"
#include "game/LootSync.h"
#include "game/PileStacks.h"

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

// StorageGate.h's engine: our player's moves at a container of shared storage are asked about where the engine is about to make
// them, in the quick list (a hook of ours) and in the container menu (Equipment's MoveItemHook). With shared storage off, or at a
// container without a rule and outside the pile, the engine's move runs untouched and nothing of the container is read.
namespace StorageGuard
{
	// Main thread: what the session says (Storage).
	void SetSharing(bool a_on);
	void SetGear(bool a_on);  // weapons and armor in the pile; Storage::SetGear
	void OnAccess(const Protocol::StorageAccessRight& a_right);
	void SetKept(std::uint32_t a_container, bool a_kept);
	void ForgetKept();
	void Clear();

	// Makes a move at a_container (a_run, the engine's own), or doesn't: false, nothing moved, and the player is told why. On the
	// thread the engine makes the move on, never inside RemoveItem, whose callers count on it. a_what: the item it moves, asked for only
	// if the move is to be noted. Null (or none given): not known, and all the container's weapons and armor are read.
	bool Through(RE::TESObjectREFR* a_container, const std::function<void()>& a_run, const std::function<const RE::TESForm*()>& a_what = {});

	// The engine moved something (WorldSync's ContainerWatcher, on whatever thread): part of the move this thread is making, if it is.
	// True: a weapon or armor at a container of the pile, which we tell of by its kind (Take): never by its base.
	[[nodiscard]] bool OnChanged(std::uint32_t a_from, std::uint32_t a_to, std::uint32_t a_item, std::int32_t a_count);

	// Main thread: what the moves since the last call were, by our own numbers (GearMoves.h), and the containers where something moved
	// that nobody can tell: to be looked at again (Storage::GearUnknown).
	struct Taken
	{
		std::vector<LootSync::Move> moves;
		std::set<std::uint32_t>     again;
	};
	// a_by: whose move one is, of who has the thing now or had it before.
	[[nodiscard]] Taken Take(const std::function<PileStacks::By(std::uint32_t)>& a_by);
	// Any thread: whether something moved there that Take hasn't told of yet, or is moving.
	[[nodiscard]] bool MovedAt(std::uint32_t a_container);
	// Main thread, the host's game: a container it keeps was read for a listing (a_changed: a friend's change was made in it), so what
	// moves there next is told from what it holds now.
	void Look(std::uint32_t a_container, bool a_changed);
	void OnLoad();  // another world's containers, or weapons and armor only now in the pile

	void Install();  // the quick list's take, what a companion told to loot a container finds there, and the weapons a fighting NPC finds

	[[nodiscard]] std::string Describe();
}
