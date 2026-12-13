#pragma once

#include "game/GearClass.h"

// The game side of GearClass: reads a base form's facts through the engine's own default objects (never a form id or
// an editor id), classes it, and keeps the class by base form id. Safe on the engine's job threads: it reads only base
// forms and default objects, never an inventory.
namespace GearFacts
{
	// The default objects the facts need, looked up again and the cache emptied (kGameDataReady); and the cache emptied
	// after a load or a new game (kPostLoadGame, kNewGame). Classes are kept by base form id, never for a runtime one.
	void OnDataReady();
	void OnLoad();

	// What a base form records, read now (never cached).
	[[nodiscard]] GearClass::ItemFacts Read(const RE::TESForm* a_form);

	// Its class: from the cache, or read and kept.
	[[nodiscard]] GearClass::Class Of(const RE::TESForm* a_form);

	// A fusion core, as the engine counts one (PowerArmor::IsPowerArmorBattery, +987DF0): an AMMO, MISC or ALCH with
	// the battery keyword.
	[[nodiscard]] bool IsFusionCore(const RE::TESForm* a_form);

	// A form type an engine battery can be (AMMO, MISC, ALCH): what a friend's kit may name as its core.
	[[nodiscard]] bool BatteryType(const RE::TESForm* a_form);

	// Shadow mode: a caller's own answer to a question beside the class's. Logged once per form and question where
	// they differ (at most a budget of lines a session); nothing else changes.
	void Shadow(const RE::TESForm* a_form, GearClass::Question a_question, bool a_old);
	void ShadowLoot(const RE::TESForm* a_form, const LootScope::ItemFacts& a_old);

	// Dev commands: `gearclass <formid>` (the facts and the class) and `gearclass dump` (every ARMO, WEAP, AMMO, MISC
	// and ALCH with its class, to gearclass.tsv beside the dev token).
	std::string Command(std::string_view a_args);
}
