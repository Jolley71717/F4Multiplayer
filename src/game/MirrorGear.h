#pragma once

#include "Protocol.h"
#include "game/ActorMods.h"
#include "game/CompanionGear.h"
#include "game/RolledGear.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// What our game keeps about the gear of each NPC a friend's game runs, by its session ID (NpcSync). A plugin's NPC keeps
// its ID, and all of this with it. A spawn's ID may name another creature once the spawn is over: nothing of the old
// one's may be told of the new one, whose copy would be dressed as the old, given its parts, or refused an item the old
// one's copy was given. Kept free of the game so it can be tested.
namespace MirrorGear
{
	struct Known
	{
		std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> gear;       // what its owner reported it wearing
		std::unordered_map<std::uint32_t, std::uint32_t>              frame;      // the frame base its owner's copy is in (0 out)
		std::unordered_map<std::uint32_t, Protocol::NpcEquipment>     rolled;     // its owner's last report that says its rolled gear
		RolledGear::Book                                              dressings;  // gives up on a copy the engine keeps undoing
		RolledGear::Given                                             given;      // what the dressings gave our copy
		std::unordered_map<std::uint32_t, ActorMods::Work>            mods;       // its own mods (a robot's parts)
		std::unordered_set<std::uint32_t>                             noScript;   // seen with no script object to give them by
		std::unordered_map<std::uint32_t, CompanionGear::Loan>        loans;      // what our copy of a friend's companion is lent
		std::unordered_map<std::uint32_t, std::string>                names;      // the name a player gave it, as the session has it (NpcNameRules.h)
		std::unordered_map<std::uint32_t, int>                        redresses;  // lent copies dressed again

		// A spawn is over, or a new one has come under its ID. A loan not given back yet stays: its copy still has it on.
		void Forget(std::uint32_t a_id)
		{
			gear.erase(a_id);
			frame.erase(a_id);
			rolled.erase(a_id);
			dressings.Renew(a_id);
			given.Died(a_id);
			mods.erase(a_id);
			names.erase(a_id);
			noScript.erase(a_id);
			if (const auto loan = loans.find(a_id); loan != loans.end() && loan->second.Empty()) {
				loans.erase(loan);
			}
			redresses.erase(a_id);
		}

		// Whether anything is kept of a_id.
		[[nodiscard]] bool Knows(std::uint32_t a_id) const
		{
			return gear.contains(a_id) || frame.contains(a_id) || rolled.contains(a_id) || !dressings.May(a_id) || given.Has(a_id) || mods.contains(a_id) || noScript.contains(a_id) ||
			       loans.contains(a_id) || names.contains(a_id) || redresses.contains(a_id);
		}
	};
}
