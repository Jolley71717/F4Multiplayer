#pragma once

#include <string>

// A calming perk's hold-up on our copy of a fighting NPC lasts (CalmPressRules.h says what ended it). This patches the
// engine (1.11.240, by Address Library ID) at the press and at the send of the combat event.
namespace CalmPress
{
	// At plugin load. Both hooks go in or neither. Whether they are in.
	bool Install();

	// For `net status`: whether the hooks are in, the presses noted and the repeated words kept from the scripts.
	[[nodiscard]] std::string Describe();
}
