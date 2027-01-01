#pragma once

#include "Protocol.h"
#include "game/LootScope.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

// Copies of an item another game has, made in ours: with its mods (its instance), its count, condition and name, as a
// dropped item's copy is (Drops) and a lent frame's pieces are (FrameLoans). And the other way: an item of ours as the
// wire carries it. Main thread only.
namespace ItemCopies
{
	// The mod is here (a form of that ID, an attachment mod).
	[[nodiscard]] bool ModHere(std::uint32_t a_mod);

	// What kind of item a form is: LootScope::Item::kOther for anything an inventory doesn't hold (an NPC, a projectile,
	// an explosion, a hazard, an activator, a container, furniture).
	[[nodiscard]] LootScope::Item KindOf(const RE::TESForm* a_form);

	// The FeaturedItem keyword: bobbleheads and magazines, and a few guns (DropBook::Collected).
	[[nodiscard]] bool Featured(const RE::TESForm* a_form);

	// Our game's form of that ID, only if it is an item an inventory holds (KindOf). Whatever another game names as an
	// item is made or moved here as one only through this, never as anything else a modified game could name.
	[[nodiscard]] RE::TESBoundObject* InventoryObject(std::uint32_t a_formId);

	// Whether our game can make that very item: its base is an inventory item here (InventoryObject) and every mod on it
	// is here.
	[[nodiscard]] bool Placeable(const Protocol::DroppedItem& a_item);

	// A copy's instance extra with those of the mods that are here, and the instance data the engine makes of it. Applied
	// with the engine's own TESBoundObject::ApplyMods (+457420, ID 2198325), as the engine does for an extra that has mods,
	// whether it names a template combination or not (+24A680, ID 2189042). CommonLibF4's CreateBaseInstanceData asks for
	// one, and so lost the mods of every piece whose record has no object template once its owner had loaded a save.
	// No instance when none of the mods is here.
	struct Built
	{
		std::unique_ptr<RE::BGSObjectInstanceExtra> instance;
		RE::BSTSmartPointer<RE::TBO_InstanceData>   data;
		std::size_t                                 attached = 0;  // how many of the mods went on
	};
	[[nodiscard]] Built BuildWith(const RE::TESBoundObject& a_object, std::uint16_t a_templateIndex, const std::vector<Protocol::ItemMod>& a_mods);

	// The extra data our copy is made with: the item's instance (its mods, as Equipment::Give builds a stand-in's), its
	// count, condition and name.
	RE::BSTSmartPointer<RE::ExtraDataList> ExtraFor(const Protocol::DroppedItem& a_item, RE::TESBoundObject* a_object);

	// A stack of ours (its base, and its extra data, none for a plain one) as the wire carries an item: its template
	// combination and mods, its condition and a name the player gave it, a count of 1. None when it has more mods than
	// the wire carries.
	[[nodiscard]] std::optional<Protocol::DroppedItem> ItemOf(const RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra);

	// a_count of the item taken out of a_from's inventory: from the stack that is that item (its mods and name), never
	// another of its base, which may be the holder's own (DropBook::PickStack). False, and nothing taken, when none is.
	// a_before runs just before the removal. The caller judges the change (OwnGear).
	bool TakeOut(RE::TESObjectREFR* a_from, const Protocol::DroppedItem& a_item, std::int32_t a_count, const std::function<void()>& a_before = {});
}
