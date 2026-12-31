#pragma once

#include "game/Papyrus.h"

#include <string>
#include <string_view>

// A quest's own scripts, read through the VM. Main thread; nothing is made in the VM.
namespace QuestScripts
{
	// The quest's script object of type a_script or one extending it (WorkshopAttackScript: MinRadiantOwned11's
	// WorkshopSynthAttackScript; REScript: MinRadiantOwned01Script and 04Script, through MinRecruitQuestScript), as the
	// VM's ForEachBoundObject visits the quest's scripts: FindBoundObject by name misses one whose type extends the name.
	inline RE::BSTSmartPointer<RE::BSScript::Object> ScriptOf(RE::TESQuest* a_quest, std::string_view a_script)
	{
		const std::string wanted{ a_script };
		const auto game = RE::GameVM::GetSingleton();
		const auto vm = game ? game->GetVM() : nullptr;
		if (!vm || !a_quest) {
			return {};
		}
		const auto& handles = vm->GetObjectHandlePolicy();
		const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), a_quest);
		if (handle == handles.EmptyHandle()) {
			return {};
		}
		RE::BSTSmartPointer<RE::BSScript::Object>                                                 found;
		const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
			for (auto type = a_object ? a_object->type.get() : nullptr; type; type = type->GetParent()) {
				const char* name = type->GetName();
				if (name && _stricmp(name, wanted.c_str()) == 0) {
					found = RE::BSTSmartPointer<RE::BSScript::Object>{ a_object };
					return Papyrus::BOUND_DONE;
				}
			}
			return Papyrus::BOUND_NEXT;
		} };
		vm->ForEachBoundObject(handle, visit);
		return found;
	}

	// The reference in the alias of the quest that a script's ReferenceAlias property names (a_property), or null: the
	// property's script object is matched to the quest's own aliases by its VM handle. Nothing is made in the VM.
	inline RE::NiPointer<RE::TESObjectREFR> AliasRefOf(RE::TESQuest* a_quest, RE::BSScript::Object& a_script, std::string_view a_property)
	{
		const auto game = RE::GameVM::GetSingleton();
		const auto vm = game ? game->GetVM() : nullptr;
		const auto property = Papyrus::Variable(a_script, a_property);
		if (!vm || !a_quest || !property || !property->is<RE::BSScript::Object>()) {
			return {};
		}
		const auto object = RE::BSScript::get<RE::BSScript::Object>(*property);
		if (!object) {
			return {};
		}
		const auto& handles = vm->GetObjectHandlePolicy();
		for (const auto entry : a_quest->aliases) {
			const char* type = entry && entry->aliasID != 0xFFFFFFFF ? entry->QType().c_str() : nullptr;
			const auto  alias = type && std::string_view{ type } == RE::BGSRefAlias::TYPE ? static_cast<RE::BGSRefAlias*>(entry) : nullptr;
			if (alias && handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::BGSRefAlias>(), alias) == object->handle) {
				return a_quest->GetAliasedRef(alias->aliasID).get();
			}
		}
		return {};
	}
}
