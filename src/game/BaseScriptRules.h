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

	// The native type every script on a reference extends. It declares every event with an empty body, so a script's own
	// handlers are those its type and its parents below this one have.
	inline constexpr std::string_view REFERENCE = "ObjectReference";

	// Whether a script of type a_type acts on a_event itself: it, or a parent of it below the native type, has a handler
	// for it, in any state. a_parent(type): its parent (null: none). a_name(type). a_has(type, event).
	template <class Type, class Parent, class Name, class Has>
	[[nodiscard]] constexpr bool Handles(Type a_type, std::string_view a_event, Parent&& a_parent, Name&& a_name, Has&& a_has)
	{
		for (auto type = a_type; type && !ScriptNames::Same(a_name(type), REFERENCE); type = a_parent(type)) {
			if (a_has(type, a_event)) {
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

// What a press of a built activator runs, judged from the scripts its base carries, for sharing the press (BuiltUse). A
// press is pressed again in the builder's game by the presser's stand-in, so it must act only on the piece, its linked
// refs or the world, never on whoever pressed it. A copy isn't blocked, so the presser's own game already ran the copy's
// scripts for its own player.
namespace BaseScriptRules
{
	// The scripts whose OnActivate (read in the game's script sources) acts only on the piece or the world, or does
	// nothing at all for anyone but the player, so pressing them again with a stand-in gives that stand-in nothing and
	// shows nothing. Any script not here, a mod's included, may act on whoever pressed it, so a press of its piece is each
	// player's own (sending nothing is the safe side).
	inline constexpr std::string_view WORLD_ONLY[] = {
		"Default1StateActivator",             // plays an animation on itself (a bell, a speaker, the Vault gear door)
		"Default2StateActivator",             // toggles its own open state (a display case)
		"WorkshopSendEventOnActivateScript",  // sends a story event at its location (a bell calls the settlers)
		"WorkshopLightboxScript",             // cycles its own colour (a lightbox, a cycling bulb)
		"WorkshopPoweredSpeakerScript",       // no OnActivate (the speaker's tone is its terminal's)
		"NukaColaMachineScript",              // plays its open or close animation, nothing more (an empty machine)
		"DefaultBlockActivationOnLoad",       // only traces (a logic gate, which blocks its own activation)
		"WorkshopObjectScript",               // the bookkeeping script, which acts only when the player presses
		"DLC05:DLC05WorkshopElevatorScript",  // no OnActivate (the car blocks its own activation)
		"DefaultSetPlayerOnElevator",         // no OnActivate (trigger enter and leave only)
		"DLC05:DLC05WorkshopJunkMortar",      // no OnActivate (it fires on power)
		"DLC04:DLC04_AnimatronicControlOTScript",  // plays an animation, and only when the player presses
		"DLC05:DLC05WorkshopElevatorButtonScript",  // sends its elevator to a floor (a part the car's script places, BuiltWant::kPart)
	};

	// Whether a press of an activator whose base carries a_names may act on whoever pressed it, which is so when some script on it isn't
	// one of WORLD_ONLY. A base with no scripts acts by the engine alone.
	template <class Names>
	[[nodiscard]] constexpr bool MayActOnPresser(const Names& a_names)
	{
		for (const auto& name : a_names) {
			if (!ScriptNames::Find(WORLD_ONLY, name)) {
				return true;
			}
		}
		return false;
	}
}
