#pragma once

#include "Protocol.h"

#include <cstdint>
#include <functional>
#include <string>

// StorageGate.h's engine: our player's moves at a container of shared storage are asked about where the engine is about to make
// them, in the quick list (a hook of ours) and in the container menu (Equipment's MoveItemHook). With shared storage off, or at a
// container without a rule and outside the pile, the engine's move runs untouched and nothing of the container is read.
namespace StorageGuard
{
	// Main thread: what the session says (Storage).
	void SetSharing(bool a_on);
	void SetGear(bool a_on);  // weapons and armor in the pile; nothing turns it on yet
	void OnAccess(const Protocol::StorageAccessRight& a_right);
	void SetKept(std::uint32_t a_container, bool a_kept);
	void ForgetKept();
	void Clear();

	// Makes a move at a_container (a_run, the engine's own), or doesn't: false, nothing moved, and the player is told why. On the
	// thread the engine makes the move on, never inside RemoveItem, whose callers count on it. a_what: the item it moves, asked for only
	// if the move is to be noted. Null (or none given): not known, and all the container's weapons and armor are read.
	bool Through(RE::TESObjectREFR* a_container, const std::function<void()>& a_run, const std::function<const RE::TESForm*()>& a_what = {});

	// The engine moved something (WorldSync's ContainerWatcher, on whatever thread): part of the move this thread is making, if it is.
	void OnChanged(std::uint32_t a_from, std::uint32_t a_to, std::uint32_t a_item, std::int32_t a_count);

	void Install();  // the quick list's take, what a companion told to loot a container finds there, and the weapons a fighting NPC finds
	void Frame();    // main thread: says what the noted moves were

	[[nodiscard]] std::string Describe();
}
