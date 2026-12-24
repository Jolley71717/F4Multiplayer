#include "game/BaseScripts.h"

#include "game/Papyrus.h"

#include <cstddef>
#include <mutex>

namespace BaseScripts
{
	namespace
	{
		// The head of the VM's attached-script entry (BSScript::BoundScript, intrusively counted), as +20E4D50 (ID 2314384)
		// reads it: its count at +0x00, its script's name at +0x08. Mirrored in tools/engine-audit/types/F4MPTypes.h.
		struct BoundScriptHead
		{
			std::uint32_t     refCount;  // 00
			std::uint32_t     pad04;     // 04
			RE::BSFixedString name;      // 08
		};
		static_assert(offsetof(BoundScriptHead, name) == 0x08);
		static_assert(sizeof(BoundScriptHead) == 0x10);

		// BSScript::ObjectBindPolicy as +20E4D50 reads it. CommonLibF4's members for it are off by 8 (its lock at 0x20 and
		// its table at 0x50, in a class it asserts is 0x50 long): the VM at +0x08 (its handle policy asked through it, vtable
		// slot 0x33), the table's spin lock at +0x18 (the owning thread, then the count at +0x1C), and the table at +0x20: a
		// hash map from an object handle to its scripts (capacity +0x2C, sentinel +0x38, entries +0x48; each entry 0x20, the
		// handle, then the count at +0x08 and one script or an array of them at +0x10, the next entry at +0x18). The removal
		// +20E37B0 (ID 2314369) walks the same table. Mirrored in tools/engine-audit/types/F4MPTypes.h.
		struct BindPolicyHead
		{
			void*                                                                 vtable;           // 00
			RE::BSScript::IVirtualMachine*                                        vm;               // 08
			std::byte                                                             pad10[0x8];       // 10
			RE::BSSpinLock                                                        attachedLock;     // 18
			RE::BSTHashMap<std::size_t, RE::BSTSmallSharedArray<BoundScriptHead*>> attachedScripts;  // 20
		};
		static_assert(offsetof(BindPolicyHead, vm) == 0x08);
		static_assert(offsetof(BindPolicyHead, attachedLock) == 0x18);
		static_assert(offsetof(BindPolicyHead, attachedScripts) == 0x20);
		static_assert(sizeof(RE::BSTSmallSharedArray<BoundScriptHead*>) == 0x10);
		static_assert(sizeof(BindPolicyHead) == 0x50);

		RE::BSTSmartPointer<RE::BSScript::IVirtualMachine> VM()
		{
			const auto game = RE::GameVM::GetSingleton();
			return game ? game->GetVM() : RE::BSTSmartPointer<RE::BSScript::IVirtualMachine>{};
		}

		// A named state of a script type, as the engine's function lookup reads it (+20EEDE0, ID 2314534): its functions are
		// (word >> 9) bytes past it, the whole rest of the word. CommonLibF4's NamedStateInfo cuts that offset to 9 bits.
		// Mirrored in tools/engine-audit/types/F4MPTypes.h.
		struct NamedState
		{
			RE::BSFixedString name;       // 00
			std::uint32_t     functions;  // 08 how many (the low 9 bits), and how far past this they are
			std::uint32_t     pad0C;      // 0C
		};
		static_assert(offsetof(NamedState, functions) == 0x08);
		static_assert(sizeof(NamedState) == sizeof(RE::BSScript::ObjectTypeInfo::NamedStateInfo));

		// Whether a_type itself, not a parent of it, has a function named a_event, in the empty state or a named one. Only a
		// linked type has its tables (+20EEDE0).
		bool HasFunction(const RE::BSScript::ObjectTypeInfo& a_type, std::string_view a_event)
		{
			if (!a_type.IsLinked() || !a_type.data) {
				return false;
			}
			const auto named = [&](const RE::BSTSmartPointer<RE::BSScript::IFunction>& a_function) {
				const char* name = a_function ? a_function->GetName().c_str() : nullptr;
				return name && ScriptNames::Same(name, a_event);
			};
			const auto members = a_type.GetMemberFuncIter();
			for (std::uint32_t i = 0; i < a_type.GetNumMemberFuncs(); ++i) {
				if (named(members[i].func)) {
					return true;
				}
			}
			const auto states = reinterpret_cast<const NamedState*>(a_type.GetNamedStateIter());
			for (std::uint32_t i = 0; i < a_type.GetNumNamedStates(); ++i) {
				const auto functions = reinterpret_cast<const RE::BSTSmartPointer<RE::BSScript::IFunction>*>(
					reinterpret_cast<std::uintptr_t>(&states[i]) + (states[i].functions >> 9));
				for (std::uint32_t j = 0; j < (states[i].functions & 0x1FF); ++j) {
					if (named(functions[j])) {
						return true;
					}
				}
			}
			return false;
		}

		bool TypeHandles(const RE::BSScript::ObjectTypeInfo* a_type, std::string_view a_event)
		{
			return BaseScriptRules::Handles(
				a_type, a_event, [](const auto* a_of) { return a_of->GetParent(); },
				[](const auto* a_of) {
					const char* name = a_of->GetName();
					return std::string_view{ name ? name : "" };
				},
				[](const auto* a_of, std::string_view a_name) { return HasFunction(*a_of, a_name); });
		}
	}

	std::optional<std::vector<std::string>> Of(const RE::TESForm* a_base)
	{
		const auto vm = VM();
		if (!vm || !a_base) {
			return std::nullopt;
		}
		// The key the form's load stored its scripts under: its VMAD is read at TESForm::Load (+312FC0, ID 2193137, for
		// every form with one) into the bind policy's table (+20E3F80, ID 2314375) under GetHandleForObject(its form type,
		// the form) (IObjectHandlePolicy slot 7), the same handle GetParentHandle gives for a reference of it.
		const auto& handles = vm->GetObjectHandlePolicy();
		const auto  handle = handles.GetHandleForObject(static_cast<std::uint32_t>(a_base->GetFormType()), a_base);
		if (handle == handles.EmptyHandle()) {
			return std::nullopt;
		}
		auto&                    policy = reinterpret_cast<BindPolicyHead&>(vm->GetObjectBindPolicy());
		std::vector<std::string> names;
		bool                     found = false;
		{
			std::scoped_lock l{ policy.attachedLock };
			if (const auto it = policy.attachedScripts.find(handle); it != policy.attachedScripts.end()) {
				found = true;
				for (const auto script : it->second) {
					const char* name = script ? script->name.c_str() : nullptr;
					if (name && *name) {
						names.emplace_back(name);
					}
				}
			}
		}
		if (!found) {
			return std::nullopt;
		}
		return names;
	}

	bool Has(const RE::TESForm* a_base, std::string_view a_script)
	{
		const auto names = Of(a_base);
		if (!names) {
			return false;
		}
		if (BaseScriptRules::Carries(*names, a_script)) {
			return true;
		}
		// One that extends it (a grenade bouquet's TrapGrenadeBouquet extends TrapBase): its type's parents, as the VM has
		// linked them. A type the VM hasn't loaded yet is judged by its own name only (above).
		const auto vm = VM();
		if (!vm) {
			return false;
		}
		for (const auto& name : *names) {
			RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
			if (!vm->GetScriptObjectTypeNoLoad(RE::BSFixedString{ name }, type) || !type) {
				continue;
			}
			for (auto parent = type->GetParent(); parent; parent = parent->GetParent()) {
				const char* parentName = parent->GetName();
				if (parentName && ScriptNames::Same(parentName, a_script)) {
					return true;
				}
			}
		}
		return false;
	}

	bool Handles(const RE::TESObjectREFR& a_ref, std::string_view a_event)
	{
		const auto vm = VM();
		if (!vm) {
			return false;
		}
		bool        handles = false;
		const auto& policy = vm->GetObjectHandlePolicy();
		const auto  handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), &a_ref);
		if (handle != policy.EmptyHandle()) {
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				handles = handles || (a_object && TypeHandles(a_object->type.get(), a_event));
				return handles ? Papyrus::BOUND_DONE : Papyrus::BOUND_NEXT;
			} };
			vm->ForEachBoundObject(handle, visit);
		}
		if (handles) {
			return true;
		}
		// A reference whose scripts aren't bound yet: its base's, by the types the VM has loaded.
		for (const auto& name : Of(a_ref.GetObjectReference()).value_or(std::vector<std::string>{})) {
			RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
			if (vm->GetScriptObjectTypeNoLoad(RE::BSFixedString{ name }, type) && type && TypeHandles(type.get(), a_event)) {
				return true;
			}
		}
		return false;
	}
}
