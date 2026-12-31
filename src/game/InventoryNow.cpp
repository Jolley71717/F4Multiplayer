#include "game/InventoryNow.h"

#include "MainThread.h"

#include <algorithm>

namespace InventoryNow
{
	namespace
	{
		// 1.11.240, by Address Library ID: each one is what the console's own command calls (InventoryNow.h), with the
		// arguments it passes there.

		// TESObjectREFR::AddChange (vtable 0x0D) with the inventory's change flag: the console's additem marks it first.
		constexpr std::uint32_t INVENTORY_CHANGED = 0x20;

		// Whether a_ref wears a_object, and the number of its first worn stack among that item's stacks (+502380, ID
		// 2200933; removeitem calls it for an actor, then takes that stack).
		bool Worn(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_object, std::int32_t& a_stack)
		{
			static REL::Relocation<bool (*)(RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t*)> worn{ REL::ID(2200933) };
			return worn(a_ref, a_object, &a_stack);
		}

		// The actor's active magic effects that came from a_object dispelled (+B89CA0, ID 2226380, on the actor's
		// MagicTarget, which it is at +0x110): removeitem does it for a worn item before it takes it.
		void DispelEffectsOf(RE::Actor* a_actor, RE::TESBoundObject* a_object)
		{
			static REL::Relocation<void (*)(RE::MagicTarget*, RE::TESBoundObject*, bool)> dispel{ REL::ID(2226380) };
			dispel(static_cast<RE::MagicTarget*>(a_actor), a_object, true);
		}

		// A worn item went from an NPC with a process and 3D: removeitem tells its process after the RemoveItem (+D31670,
		// ID 2232294), never for our player.
		void WornGone(RE::Actor* a_actor)
		{
			static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor*, bool)> wornGone{ REL::ID(2232294) };
			wornGone(a_actor->currentProcess, a_actor, false);
		}

		// The inventory menus told that a_ref's inventory changed (+10832C0, ID 2249654: an InventoryUpdateData UI
		// message): both commands send it last, on top of the one the engine's RemoveItem and AddInventoryItem send.
		void TellMenus(RE::TESObjectREFR* a_ref)
		{
			static REL::Relocation<void (*)(const RE::ObjectRefHandle*, const RE::TESBoundObject*)> tell{ REL::ID(2249654) };
			const auto handle = a_ref->GetHandle();
			tell(&handle, nullptr);
		}

		// The item's instance made in a_extra from its object template, as additem's step makes it (+2550F0, ID 2189244,
		// with the console's empty filter and not the default template): whether one was made (CommonLibF4's binding
		// drops the answer, which says the item goes in one at a time).
		bool MakeInstance(RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra, const RE::INSTANCE_FILTER* a_filter)
		{
			static REL::Relocation<bool (*)(RE::TESBoundObject*, RE::ExtraDataList*, const RE::INSTANCE_FILTER*, bool)> make{ REL::ID(2189244) };
			return make(a_object, a_extra, a_filter, false);
		}

		// A loose mod's object modification (+470AF0, ID 2198795: none for anything but a loose mod's misc item), the rank
		// additem gives it with the console's filter (+434870, ID 2197525), and that rank set on the stack's extra data
		// (+27DF90, ID 2190170: an ExtraModRank, extra data 0xC9).
		RE::BGSMod::Attachment::Mod* LooseModOf(RE::TESBoundObject* a_object)
		{
			static REL::Relocation<RE::BGSMod::Attachment::Mod* (*)(RE::TESBoundObject*)> looseMod{ REL::ID(2198795) };
			return looseMod(a_object);
		}

		void SetLooseModRank(RE::ExtraDataList* a_extra, RE::BGSMod::Attachment::Mod* a_mod, const RE::INSTANCE_FILTER* a_filter)
		{
			static REL::Relocation<std::uint8_t (*)(RE::TESForm*, RE::BGSMod::Attachment::Mod*, const RE::INSTANCE_FILTER*, bool)> rankOf{ REL::ID(2197525) };
			static REL::Relocation<void (*)(RE::ExtraDataList*, std::int32_t)>                                                    setRank{ REL::ID(2190170) };
			setRank(a_extra, rankOf(nullptr, a_mod, a_filter, false));
		}

		// Whether an NPC may wear what came in (+BB3320, ID 2227201), and its redress (Actor::RedressIfNeeded +CA5B70, ID
		// 2230394): additem redresses an NPC, never our player, when anything it added is such an item.
		bool MayWear(RE::Actor* a_actor, RE::TESBoundObject* a_object)
		{
			static REL::Relocation<bool (*)(RE::Actor*, RE::TESBoundObject*)> mayWear{ REL::ID(2227201) };
			return mayWear(a_actor, a_object);
		}

		void Redress(RE::Actor* a_actor)
		{
			static REL::Relocation<void (*)(RE::Actor*, bool)> redress{ REL::ID(2230394) };
			redress(a_actor, false);
		}

		// The actor a_ref is (both commands ask its form type, kACHR), and whether it is our player.
		RE::Actor* ActorOf(RE::TESObjectREFR* a_ref)
		{
			return a_ref->GetFormType() == RE::ENUM_FORM_ID::kACHR ? static_cast<RE::Actor*>(a_ref) : nullptr;
		}

		bool IsPlayer(RE::Actor* a_actor)
		{
			return a_actor == RE::PlayerCharacter::GetSingleton();
		}
	}

	std::int32_t Add(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_object, std::int32_t a_count)
	{
		MainThread::Assert("InventoryNow::Add");
		if (!a_ref || !a_object || a_count <= 0) {
			return 0;
		}
		// additem's per-item step (+522E30, ID 2201336), for an item named outright: no leveled list, no owner or health on
		// the stack, no name. Its message context (+D80440) is off for both messages and sounds in a console additem: none.
		a_ref->AddChange(INVENTORY_CHANGED);
		const RE::INSTANCE_FILTER filter{};  // the console's: all zero
		const auto                looseMod = LooseModOf(a_object);
		for (auto left = a_count; left > 0;) {
			RE::BSTSmartPointer<RE::ExtraDataList> extra{ new RE::ExtraDataList() };
			const auto                             n = MakeInstance(a_object, extra.get(), &filter) ? 1 : left;  // each its own instance
			if (looseMod) {
				SetLooseModRank(extra.get(), looseMod, &filter);
			}
			// (The console's step puts the weapon's NPC ammo in here, for all but a dead actor: left out, InventoryNow.h.)
			a_ref->AddInventoryItem(a_object, extra, static_cast<std::uint32_t>(n), nullptr, nullptr, nullptr);
			left -= n;
		}
		if (const auto actor = ActorOf(a_ref); actor && !IsPlayer(actor) && MayWear(actor, a_object)) {
			Redress(actor);
		}
		TellMenus(a_ref);
		return a_count;
	}

	std::int32_t Remove(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_object, std::int32_t a_count)
	{
		MainThread::Assert("InventoryNow::Remove");
		if (!a_ref || !a_object || a_count <= 0) {
			return 0;
		}
		// No more than it holds: removeitem reads an actor's count first (GetItemCount), and the engine's RemoveItem takes
		// no more than there is from anything else.
		const auto have = static_cast<std::int64_t>(a_ref->GetInventoryObjectCount(a_object));
		const auto n = static_cast<std::int32_t>((std::min)(have, static_cast<std::int64_t>(a_count)));
		if (n <= 0) {
			return 0;
		}
		RE::TESObjectREFR::RemoveItemData data{ a_object, n };  // reason none, to nowhere: the console's
		const auto                        actor = ActorOf(a_ref);
		if (!actor) {
			a_ref->RemoveItem(data);  // TESObjectREFR vtable 0x6D, +500BA0, ID 2200919
			TellMenus(a_ref);
			return n;
		}
		std::int32_t stack = 0;  // the first stack, unless one is worn
		const bool   worn = Worn(actor, a_object, stack);
		if (worn) {
			actor->SetEquipStateLocked(a_object, false);  // vtable 0x72 (Actor's +C8F9B0, ID 2230112)
			DispelEffectsOf(actor, a_object);
		}
		data.stackData.push_back(static_cast<std::uint32_t>(stack));
		actor->RemoveItem(data);  // vtable 0x6D: Actor's +C9ACD0 (ID 2230239), the engine's own after it
		if (worn && !IsPlayer(actor) && actor->currentProcess && actor->Get3D()) {
			WornGone(actor);
		}
		TellMenus(a_ref);
		return n;
	}
}
