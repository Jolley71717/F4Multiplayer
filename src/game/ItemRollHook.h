#pragma once

#include <string>

// Leveled items rolled the same in every game: a chest's contents, an NPC's inventory, its outfit and its death items
// (docs/SHARED-ROLLS.md, "Leveled items"; the pure part is ItemRoll.h).
//
// The engine rolls them itself, with its own lists. Hooks at the calls that start a holder's roll (1.11.240) arm a
// context on that thread for the holder, and while one is armed:
// - the float draws of the engine's random generator (its eight float wrappers' calls of generate_canonical) come from
//   the holder's stream, seeded by the session, the holder's plugin key, what is rolled and the respawn epoch;
// - each leveled list the roll reads starts from a seed of its own (its key and how many times the roll read it);
// - the level the lists are read at is the session's (sNpcLevel), through the holder's zone, not each game's player's,
//   and so is the player's level the list code reads beside it (its cap at the player's level and its epic loot).
// Only plugins' references are seeded (a runtime reference has no key every game shares) and only in a session; any
// call not as 1.11.240 has it leaves every roll the engine's own, said in the log. Off with bSharedRolls = false.
namespace ItemRollHook
{
	// At plugin load, after RollHook::Install: about 140 bytes of trampoline (one 14-byte stub per hook).
	void Install();

	// Main thread, once a frame in a session: the respawn epoch from the session's days (the host's, a_hosting: ours).
	void Frame(bool a_hosting);

	// The session ended: the engine's own rolls again.
	void Clear();

	// net status: itemRolls= (hooked, off, unhooked) itemRollsSeeded= itemDraws= itemLists= itemLevels= itemPickLevels=
	// itemUseAllLevels= (the player's level read as the session's, by site) itemRollsUnkeyed=
	// itemRollsNoLevel= (a roll left to the engine: the session's level not come yet) itemEpoch=
	[[nodiscard]] std::string Describe();
}
