#include "game/CopyCleanup.h"

#include "game/BaseScripts.h"
#include "game/Papyrus.h"

#include <atomic>
#include <format>
#include <string_view>
#include <vector>

// Why the copy may be deleted before the queued call runs (CopyCleanupRules::Remove), from the game's code (1.11.240):
// - The VM's DispatchMethodCall (IVirtualMachine slot 0x2D, +211D030, ID 2315168 -> +2129210, ID 2315262) makes the call's
//   stack with the script object itself as its self (+2139C70), holding a count on it: the object lives until the call
//   has run, whatever happens to the reference.
// - A reference's scripts let go of it (IVMObjectBindInterface slots 7 and 8, +211E620, ID 2315188 and +211E810, ID
//   2315189) by setting each object's handle to the empty one (+20EA670, ID 2314451), taking it out of the VM's tables and
//   dropping their count; an object is destroyed (+20E8AD0) only when its last count goes. Nothing there clears its
//   variables.
// - So HandleDeletion runs on the object with its variables whole: it reads myFurnitureMarkerRefs and myDamageHelperRef
//   and calls Delete on each (native calls on those references, by their own handles), and calls nothing on self that
//   needs the copy. A deleted copy stays in memory until its cell unloads in any case (DeferredDelete.h), so most calls
//   run with it still bound.
namespace CopyCleanup
{
	namespace
	{
		std::atomic<std::uint32_t> called{ 0 };
		std::atomic<std::uint32_t> unbound{ 0 };
		std::atomic<std::uint32_t> failed{ 0 };
		std::atomic<std::uint32_t> said{ 0 };
		constexpr std::uint32_t    SAID = 16;  // calls said in the log (the first few of a run: a leave removes a settlement)

		RE::BSTSmartPointer<RE::BSScript::IVirtualMachine> VM()
		{
			const auto game = RE::GameVM::GetSingleton();
			return game ? game->GetVM() : RE::BSTSmartPointer<RE::BSScript::IVirtualMachine>{};
		}

		// The base the copy's scripts came from: a leveled actor's (a turret) original base, which its data names, not the
		// runtime base the engine made for it.
		const RE::TESForm* BaseOf(RE::TESObjectREFR& a_copy)
		{
			if (a_copy.As<RE::Actor>() && a_copy.extraList) {
				if (const auto leveled = a_copy.extraList->GetByType<RE::ExtraLeveledCreature>(); leveled && leveled->originalBase) {
					return leveled->originalBase;
				}
			}
			return a_copy.GetObjectReference();
		}

		// The copy's bound script object whose type is the bookkeeping script or extends it (CopyCleanupRules::Bound), as the
		// VM's ForEachBoundObject visits the copy's scripts.
		RE::BSTSmartPointer<RE::BSScript::Object> Bookkeeping(RE::TESObjectREFR& a_copy)
		{
			const auto vm = VM();
			if (!vm) {
				return {};
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), &a_copy);
			if (handle == handles.EmptyHandle()) {
				return {};
			}
			RE::BSTSmartPointer<RE::BSScript::Object>                                                 found;
			std::vector<std::string_view>                                                             chain;
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				chain.clear();
				for (auto type = a_object ? a_object->type.get() : nullptr; type; type = type->GetParent()) {
					const char* name = type->GetName();
					if (name) {
						chain.emplace_back(name);
					}
				}
				if (CopyCleanupRules::Bound(chain)) {
					found = RE::BSTSmartPointer<RE::BSScript::Object>{ a_object };
					return Papyrus::BOUND_DONE;
				}
				return Papyrus::BOUND_NEXT;
			} };
			vm->ForEachBoundObject(handle, visit);
			return found;
		}
	}

	bool Engine::Looked(RE::TESObjectREFR& a_copy)
	{
		const auto base = BaseOf(a_copy);
		const auto names = BaseScripts::Of(base);
		if (!names) {
			return false;
		}
		const auto vm = VM();
		return CopyCleanupRules::Looked(*names, [&](const std::string& a_name) {
			// A type the VM has linked: its parents, as Has reads them. One not loaded yet has no object bound either.
			RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
			if (!vm || !vm->GetScriptObjectTypeNoLoad(RE::BSFixedString{ a_name }, type) || !type) {
				return false;
			}
			for (auto parent = type->GetParent(); parent; parent = parent->GetParent()) {
				const char* name = parent->GetName();
				if (name && ScriptNames::Same(name, CopyCleanupRules::SCRIPT)) {
					return true;
				}
			}
			return false;
		});
	}

	int Engine::Call(RE::TESObjectREFR& a_copy)
	{
		const auto object = Bookkeeping(a_copy);
		if (!object) {
			return 0;
		}
		if (!Papyrus::CallOn(object, CopyCleanupRules::FUNCTION, [](RE::BSScrapArray<RE::BSScript::Variable>&) {})) {
			REX::WARN("WorkshopSync: copy {:08X}: the VM would not queue its {}.{}: its markers stay", a_copy.GetFormID(), CopyCleanupRules::SCRIPT, CopyCleanupRules::FUNCTION);
			return -1;
		}
		if (said.fetch_add(1) < SAID) {
			const auto base = BaseOf(a_copy);
			REX::INFO("WorkshopSync: copy {:08X} (base {:08X}) goes: its {}.{} queued first, as the game's scrap calls it, so the markers its scripts placed go too",
				a_copy.GetFormID(), base ? base->GetFormID() : 0, CopyCleanupRules::SCRIPT, CopyCleanupRules::FUNCTION);
		}
		return 1;
	}

	void Count(CopyCleanupRules::Outcome a_outcome)
	{
		switch (a_outcome) {
		case CopyCleanupRules::Outcome::kQueued:
			++called;
			break;
		case CopyCleanupRules::Outcome::kNotBound:
			++unbound;
			break;
		case CopyCleanupRules::Outcome::kFailed:
			++failed;
			break;
		case CopyCleanupRules::Outcome::kNone:
			break;
		}
	}

	std::string Status()
	{
		return std::format("called={} unbound={} failed={}", called.load(), unbound.load(), failed.load());
	}
}
