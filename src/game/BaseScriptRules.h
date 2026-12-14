#pragma once

#include "game/ScriptNames.h"

#include <span>
#include <string_view>

// Which copies of a workshop piece start their scripts, judged from the scripts its base carries in its data
// (BaseScripts reads them). Kept free of the game so the rule can be tested.
namespace BaseScriptRules
{
	// The settlement's bookkeeping script on a workshop piece (Fallout4.esm's WorkshopObjectScript): it counts the piece
	// in its settlement's resources, assigns settlers to it and answers the workshop's events for it, in the lists of the
	// game's own WorkshopParentScript. It makes nothing of the piece itself work: a bed, a crop, a pump, a generator or a
	// light works by the engine. A script that extends it adds what it does on top, so only the script itself, by name.
	inline constexpr std::string_view BOOKKEEPING = "WorkshopObjectScript";

	// Whether a base whose attached scripts are a_names carries a_script, by name (the VM ignores case).
	template <class Names>
	[[nodiscard]] constexpr bool Carries(const Names& a_names, std::string_view a_script)
	{
		for (const auto& name : a_names) {
			if (ScriptNames::Same(name, a_script)) {
				return true;
			}
		}
		return false;
	}

	// Whether a copy of a piece is made with its scripts not started: its base carries at least one script, and every one
	// is the bookkeeping script. Any other script makes the piece do something by script (a trap fires, a weapon rack
	// takes a weapon, a door or a gate opens, a mod's object works): that copy starts its scripts as before. A base with no
	// scripts has nothing to start.
	template <class Names>
	[[nodiscard]] constexpr bool OnlyBookkeeping(const Names& a_names)
	{
		bool any = false;
		for (const auto& name : a_names) {
			if (!ScriptNames::Same(name, BOOKKEEPING)) {
				return false;
			}
			any = true;
		}
		return any;
	}
}
