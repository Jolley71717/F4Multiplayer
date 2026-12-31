#pragma once

#include "game/BaseScriptRules.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The scripts a base form carries in its data (its VMAD), read as the game's VM holds them for binding, with no
// reference of it bound. A form's load (TESForm::Load, +312FC0, ID 2193137) puts its VMAD's scripts in the object bind
// policy's attached-scripts table under the form's handle (+20E3F80, ID 2314375). The VM binds a reference's scripts
// (TESInitScriptEvent -> +10EB930, ID 2251324 -> +10B8940 -> +20E4D50, ID 2314384) from that table, under the reference's
// own handle and its parent's (IObjectHandlePolicy::GetParentHandle, slot 9: its base form's handle), merged. So the
// base's entry is what every reference of it gets, whatever any reference holds now. Main thread; the table is read
// under its own lock.
namespace BaseScripts
{
	// The names of the scripts a_base carries, or nullopt when the table has no entry for it (a base with no scripts in its
	// data, or no VM yet).
	[[nodiscard]] std::optional<std::vector<std::string>> Of(const RE::TESForm* a_base);

	// Whether a_base carries a_script, or a script that extends it (the VM's linked types).
	[[nodiscard]] bool Has(const RE::TESForm* a_base, std::string_view a_script);

	// Whether a script of a_ref's acts on a_event itself (BaseScriptRules::Handles): one bound to it now, or one its base
	// carries. A weapon rack's script handles OnItemAdded, whichever plugin it comes from.
	[[nodiscard]] bool Handles(const RE::TESObjectREFR& a_ref, std::string_view a_event);
}
