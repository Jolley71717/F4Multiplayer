#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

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
// That word is about the fight the NPC was in when it was pressed. It is kept back while an effect of our player's that began
// on the NPC since the press is on it, while it still has the combat controller it had at the press, and for KEEP_FOR at
// most. Then either the script's StopCombat has deleted that controller: the fight is over, and one begun after it is a new
// one, said as in the game alone. Or the effect is gone and the fight goes on (the perk's roll failed): a word kept back is
// said then, once, so a script that waits for it (another mod's, a quest alias's) hears it after all.
//
// Pure, so it is tested (tests/CalmPressTests.cpp); CalmPress.cpp feeds it.
namespace CalmPressRules
{
	using Clock = std::chrono::steady_clock;

	constexpr auto          KEEP_FOR = std::chrono::seconds(5);   // the script stops the fight within a second; a slow script machine takes longer
	constexpr auto          EFFECT_SEEN = std::chrono::seconds(1);  // an effect told as begun is on the NPC by then, or never was
	constexpr std::size_t   MAX_PRESSED = 16;                     // a player presses one at a time
	constexpr std::size_t   MAX_EFFECTS = 8;
	constexpr std::uint32_t ENTERED = 1;  // TESCombatEvent's state: 0 left combat, 1 entered, 2 searches

	// What was pressed, as the press finds it.
	struct Target
	{
		bool npc = false;       // an actor, not our player
		bool copy = false;      // our copy of an NPC another game runs, not a friend's stand-in
		bool fighting = false;  // it has a combat controller
	};

	constexpr bool Notes(const Target& a_target) { return a_target.npc && a_target.copy && a_target.fighting; }

	// A pressed NPC, as the game has it this frame.
	struct Facts
	{
		std::uintptr_t controller = 0;    // its combat controller's address, 0 for none or an NPC that is gone
		bool           effectOn = false;  // one of Pressed::effects is on it and active
	};

	struct Pressed
	{
		std::uint32_t              npc = 0;         // 0: a free place
		std::uintptr_t             controller = 0;  // only compared
		Clock::time_point          at{};
		Clock::time_point          beganAt{};  // the last effect's begin
		std::vector<std::uint32_t> effects;
		bool                       seen = false;  // one of them was on it
		bool                       owed = false;  // a word was kept back
	};

	class Book
	{
	public:
		// Our player pressed a perk's option on the NPC, which fights with a_controller.
		void Press(std::uint32_t a_npc, std::uintptr_t a_controller, Clock::time_point a_now)
		{
			if (a_npc == 0 || a_controller == 0) {
				return;
			}
			auto slot = std::ranges::find(places, a_npc, &Pressed::npc);
			bool owed = false;
			if (slot != places.end()) {
				owed = slot->owed && slot->controller == a_controller;
			} else if (slot = std::ranges::find(places, 0u, &Pressed::npc); slot == places.end()) {
				slot = std::ranges::min_element(places, {}, &Pressed::at);
			}
			*slot = { .npc = a_npc, .controller = a_controller, .at = a_now, .owed = owed };
		}

		// An effect of our player's began on an NPC. Nothing when it was not pressed.
		void EffectBegan(std::uint32_t a_npc, std::uint32_t a_effect, Clock::time_point a_now)
		{
			const auto entry = Find(a_npc);
			if (!entry || a_effect == 0) {
				return;
			}
			entry->beganAt = a_now;
			if (!std::ranges::contains(entry->effects, a_effect) && entry->effects.size() < MAX_EFFECTS) {
				entry->effects.push_back(a_effect);
			}
		}

		// Whether the word that an NPC's combat state is a_state now is kept back. Another fight's, or that it has none,
		// ends the entry.
		bool Keeps(std::uint32_t a_npc, std::uintptr_t a_controller, std::uint32_t a_state, Clock::time_point a_now)
		{
			const auto entry = Find(a_npc);
			if (!entry) {
				return false;
			}
			if (a_controller != entry->controller) {
				*entry = {};
				return false;
			}
			if (a_state != ENTERED || entry->effects.empty() || a_now - entry->at >= KEEP_FOR) {
				return false;
			}
			entry->owed = true;
			return true;
		}

		// Each frame, for each pressed NPC: whether the word kept back is said now. The entry ends when its time is up, its
		// fight is over or its effect is.
		bool Settle(std::uint32_t a_npc, const Facts& a_facts, Clock::time_point a_now)
		{
			const auto entry = Find(a_npc);
			if (!entry) {
				return false;
			}
			entry->seen |= a_facts.effectOn;
			const bool sameFight = a_facts.controller == entry->controller;
			const bool effectOver = !entry->effects.empty() && !a_facts.effectOn && (entry->seen || a_now - entry->beganAt >= EFFECT_SEEN);
			if (sameFight && !effectOver && a_now - entry->at < KEEP_FOR) {
				return false;
			}
			const bool say = sameFight && entry->owed;
			*entry = {};
			return say;
		}

		[[nodiscard]] std::vector<Pressed> All() const
		{
			std::vector<Pressed> all;
			std::ranges::copy_if(places, std::back_inserter(all), [](const Pressed& a_place) { return a_place.npc != 0; });
			return all;
		}

		[[nodiscard]] bool Empty() const
		{
			return std::ranges::all_of(places, [](const Pressed& a_place) { return a_place.npc == 0; });
		}

	private:
		Pressed* Find(std::uint32_t a_npc)
		{
			const auto entry = a_npc == 0 ? places.end() : std::ranges::find(places, a_npc, &Pressed::npc);
			return entry == places.end() ? nullptr : &*entry;
		}

		std::array<Pressed, MAX_PRESSED> places{};
	};
}
