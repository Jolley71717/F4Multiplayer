#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

// A calming perk (Intimidation, Animal Friend, Wasteland Whisperer) used on our copy of an NPC that another game runs and
// that is in a fight there. The perk's effect script holds the NPC up, and lets it go again as soon as the game says the NPC
// entered combat (TESCombatEvent, state 1, the script's OnCombatStateChanged). In the game alone that word comes once, as the
// fight begins, long before the press. Our copy is in the same fight, but its combat update does not run (PuppetCombat.h), so
// here the word is still owed, and two places pay it right after the press:
//   - the copy's combat group has lost its targets and searches, as nobody's update tells it that they are seen. The script
//     calls an assault alarm, which gives the group our player as a target, and the group's next update (+E98DD0, ID 2238187)
//     ends the search and says state 1 for every member;
//   - our game takes the NPC over for the effect (EffectHold.h), and a combat controller's first update (+87A970, ID 2216396)
//     says state 1.
// So the calm ended within a second of the press (seen in play: a raider the host ran, and one the host's game made).
//
// That word is about the fight the NPC was in when it was pressed, so it is no news: it is kept from the scripts while the
// NPC still has the combat controller it had at the press, for REPEAT_FOR. The script's own StopCombat deletes that
// controller, and a fight begun after it is a new one, said as in the game alone.
//
// Pure, so it is tested (tests/CalmPressTests.cpp); CalmPress.cpp feeds it.
namespace CalmPressRules
{
	using Clock = std::chrono::steady_clock;

	constexpr auto        REPEAT_FOR = std::chrono::seconds(5);  // the script starts a few frames after the press; a slow script machine takes longer
	constexpr std::size_t MAX_PRESSED = 16;                      // a player presses one at a time
	constexpr std::uint32_t ENTERED = 1;                         // TESCombatEvent's state: 0 left combat, 1 entered, 2 searches

	// What was pressed, as the press finds it.
	struct Target
	{
		bool npc = false;       // an actor, not our player
		bool copy = false;      // our copy of an NPC another game runs, not a friend's stand-in
		bool fighting = false;  // it has a combat controller
	};

	constexpr bool Notes(const Target& a_target) { return a_target.npc && a_target.copy && a_target.fighting; }

	class Book
	{
	public:
		// Our player pressed a perk's option on the NPC, which fights with a_controller (an address, only compared).
		void Pressed(std::uint32_t a_npc, std::uintptr_t a_controller, Clock::time_point a_now)
		{
			if (a_npc == 0 || a_controller == 0) {
				return;
			}
			auto slot = std::ranges::find(entries, a_npc, &Entry::npc);
			if (slot == entries.end()) {
				slot = std::ranges::min_element(entries, {}, &Entry::until);  // a free one (until is the clock's start) or the oldest
			}
			*slot = { .npc = a_npc, .controller = a_controller, .until = a_now + REPEAT_FOR };
		}

		// Whether the word that an NPC's combat state is a_state now only repeats the fight it was pressed in. A word of
		// another fight, or that it has none, ends the entry.
		bool Repeats(std::uint32_t a_npc, std::uintptr_t a_controller, std::uint32_t a_state, Clock::time_point a_now)
		{
			if (a_npc == 0) {
				return false;
			}
			const auto entry = std::ranges::find(entries, a_npc, &Entry::npc);
			if (entry == entries.end()) {
				return false;
			}
			if (a_now >= entry->until || a_controller != entry->controller) {
				*entry = {};
				return false;
			}
			return a_state == ENTERED;
		}

	private:
		struct Entry
		{
			std::uint32_t     npc = 0;
			std::uintptr_t    controller = 0;
			Clock::time_point until{};
		};
		std::array<Entry, MAX_PRESSED> entries{};
	};
}
