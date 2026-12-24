#pragma once

#include <cstdint>

// A friend's loot put into our world there and then: what the console's additem and removeitem do, made in the call
// instead of queued. The console runs a queued command in Main::OnIdle's walk of its queue (Console_RunQueuedCommands
// +1036880, ID 2248538; each line through Script_CompileAndRun +5B2690, ID 2204287), after all of the plugin's frame work
// and the frame's game update: anything after the call that read the holder's counts (LootSync's own bookkeeping, the
// next change to the same holder in the batch, an InventoryStacks::MoveAll or a copy deleted in the same frame) saw it
// as it was before. Read from disk in 1.11.240 (addresses and Address Library IDs in InventoryNow.cpp):
// - removeitem (the command's handler +5BDB80, ID 2204386): an actor gives up no more than it holds; an equipped stack
//   of the item is unlocked, the item's magic effects on the actor are dispelled and the removal takes that stack; a
//   living NPC's process is told after (the engine's own RemoveItem unequips the last of an equipped stack itself). Any
//   other reference: the engine's RemoveItem (TESObjectREFR vtable 0x6D). Then the inventory menus are told.
// - additem (+5BD760, ID 2204385, its per-item step +522E30, ID 2201336): a fresh extra data list per stack, the item's
//   instance (its template's mods, as the console makes them) one at a time for an item that has one, a loose mod's
//   rank, then AddInventoryItem (+502C70, ID 2200949). An NPC that may wear what came in is redressed. Then the
//   inventory menus are told.
// The container-changed events these raise come in the call, on this thread, where the console's came in its walk.
// One step of the console's additem is left out on purpose: for a weapon going into anything but a dead actor it also
// puts in the weapon's NPC ammo (its instance's npcAddAmmoList). A friend's put of a gun carried only the gun: their copy
// got no ammo with it, and ours gets none either.
// Main thread only, and the caller judges the change first (Equipment::MayChange): neither is ever our player.
namespace InventoryNow
{
	// a_count of a_object put into a_ref, as the console's additem. What went in (0: nothing, never a negative).
	std::int32_t Add(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_object, std::int32_t a_count);

	// a_count of a_object taken out of a_ref, as the console's removeitem: no more than it holds. What came out (0:
	// nothing, never a negative).
	std::int32_t Remove(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_object, std::int32_t a_count);
}
