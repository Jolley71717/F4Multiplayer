#pragma once

#include <cstdint>

// What the crosshair and the use key do with a friend's stand-in on old Fallout 4. A stand-in is a settler to the game, which
// offers to talk to it, and to pick its pockets while sneaking. As on the current game (InstallActivationHooks in
// game/Puppets.cpp), two entries of the NPC base form's virtual table go through us: its Activate, which does nothing for a
// stand-in, and its activate text, which for a stand-in is the name alone. Every other NPC goes on to the game's own.
namespace OldGame::Activate
{
	// The stand-in a_id, placed from a_base. Main thread. The table is written once, at the first one.
	void Add(std::uint32_t a_id, RE::TESForm& a_base);

	void Remove(std::uint32_t a_id);
	void Clear();
}
