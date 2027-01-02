#pragma once

#include <cstdint>
#include <string>

// A calming perk's hold-up on our copy of a fighting NPC lasts (CalmPressRules.h says what ended it). This patches the
// engine (1.11.240, by Address Library ID) at the press and at the send of the combat event.
namespace CalmPress
{
	// At plugin load. Both hooks go in or neither. Whether they are in.
	bool Install();

	// An effect our player's perk or cast put on an NPC began (EffectWatch, on the event's thread).
	void EffectBegan(std::uint32_t a_npc, std::uint32_t a_effect);

	// Each frame in a session, on the main thread: a word kept back is said once its effect is over and the fight is not.
	void Frame();

	// The session is left, or another world was loaded: the NPCs noted were of it.
	void Reset();

	// For `net status`: whether the hooks are in, the presses noted, the words kept from the scripts and those said later.
	[[nodiscard]] std::string Describe();
}
