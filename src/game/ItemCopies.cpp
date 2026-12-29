#include "game/ItemCopies.h"

#include "game/DropBook.h"
#include "game/StandInGear.h"

#include <algorithm>
#include <cmath>

namespace ItemCopies
{
	bool ModHere(std::uint32_t a_mod)
	{
		return RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(a_mod) != nullptr;
	}

	bool Featured(const RE::TESForm* a_form)
	{
		constexpr std::uint32_t FEATURED_ITEM_KEYWORD = 0x001B3FAC;  // bobbleheads and magazines
		const auto              keywords = a_form ? a_form->As<RE::BGSKeywordForm>() : nullptr;
		return keywords && keywords->HasKeywordID(FEATURED_ITEM_KEYWORD);
	}

	LootScope::Item KindOf(const RE::TESForm* a_form)
	{
		using Item = LootScope::Item;
		using Type = RE::ENUM_FORM_ID;
		switch (a_form ? a_form->GetFormType() : Type::kNONE) {
		case Type::kKEYM:
			return Item::kKey;
		case Type::kNOTE:
			return Item::kNote;
		case Type::kBOOK:
			return Item::kBook;
		case Type::kWEAP:
			return Item::kWeapon;
		case Type::kARMO:
			return Item::kArmor;
		case Type::kMISC:
			return Item::kMisc;
		case Type::kAMMO:
			return Item::kAmmo;
		case Type::kALCH:
			return Item::kAid;
		case Type::kINGR:
			return Item::kIngredient;
		case Type::kCMPO:
			return Item::kComponent;
		default:
			return Item::kOther;
		}
	}

	RE::TESBoundObject* InventoryObject(std::uint32_t a_formId)
	{
		const auto form = RE::TESForm::GetFormByID(a_formId);
		return form && LootScope::IsInventory(KindOf(form)) ? form->As<RE::TESBoundObject>() : nullptr;
	}

	bool Placeable(const Protocol::DroppedItem& a_item)
	{
		return InventoryObject(a_item.base) && std::ranges::all_of(a_item.mods, [](const Protocol::ItemMod& a_mod) { return ModHere(a_mod.mod); });
	}

	Built BuildWith(const RE::TESBoundObject& a_object, std::uint16_t a_templateIndex, const std::vector<Protocol::ItemMod>& a_mods)
	{
		Built built;
		built.instance.reset(new RE::BGSObjectInstanceExtra());
		built.instance->itemIndex = a_templateIndex;
		for (const auto& entry : a_mods) {
			if (const auto mod = RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(entry.mod)) {
				built.instance->AddMod(*mod, entry.index, entry.rank, false);
				++built.attached;
			}
		}
		if (built.attached == 0 || !built.instance->values) {
			return {};
		}
		a_object.ApplyMods(built.data, built.instance.get());
		return built;
	}

	RE::BSTSmartPointer<RE::ExtraDataList> ExtraFor(const Protocol::DroppedItem& a_item, RE::TESBoundObject* a_object)
	{
		RE::BSTSmartPointer<RE::ExtraDataList> extra{ new RE::ExtraDataList() };
		const auto type = a_object->GetFormType();
		const bool gear = type == RE::ENUM_FORM_ID::kWEAP || type == RE::ENUM_FORM_ID::kARMO;
		if (gear && a_item.mods.empty() && !a_object->objectTemplate.items.empty()) {
			// A plain one (its owner's had no mods): its base's default combination, as Equipment::Give does, so the
			// engine doesn't roll one for our level.
			RE::BGSMod::Template::Items::CreateInstanceDataForObjectAndExtra(*a_object, *extra, nullptr, true);
		} else if (gear) {
			// With no template combination named too (StandInGear::NO_TEMPLATE): the mods count without one.
			if (auto built = BuildWith(*a_object, a_item.templateIndex, a_item.mods); built.instance) {
				extra->AddExtra(built.instance.release());  // the list owns it from here
				if (built.data) {
					extra->AddExtra(new RE::ExtraInstanceData(a_object, built.data));
				}
			}
		}
		if (a_item.count > 1) {
			extra->SetCount(static_cast<std::int16_t>(a_item.count));
		}
		if (a_item.health >= 0.0f) {
			extra->SetHealthPerc(a_item.health);
		}
		if (!a_item.name.empty()) {
			extra->SetOverrideName(a_item.name.c_str());
		}
		return extra;
	}

	std::optional<Protocol::DroppedItem> ItemOf(const RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra)
	{
		if (!a_object) {
			return std::nullopt;
		}
		Protocol::DroppedItem item;
		item.base = a_object->GetFormID();
		item.count = 1;
		item.templateIndex = StandInGear::NO_TEMPLATE;
		if (!a_extra) {
			return item;
		}
		if (const auto instance = a_extra->GetByType<RE::BGSObjectInstanceExtra>(); instance && instance->values) {
			item.templateIndex = instance->itemIndex;
			for (const auto& data : instance->GetIndexData()) {
				if (data.disabled || data.objectID == 0) {
					continue;
				}
				if (item.mods.size() >= Protocol::MAX_ITEM_MODS) {
					return std::nullopt;  // more than the wire carries: not that item
				}
				item.mods.push_back({ data.objectID, data.index, data.rank });
			}
		}
		if (a_extra->HasType(RE::EXTRA_DATA_TYPE::kHealth)) {
			if (const auto health = a_extra->GetHealthPerc(); std::isfinite(health)) {
				item.health = std::clamp(health, 0.0f, 1.0f);
			}
		}
		if (const auto text = a_extra->GetByType<RE::ExtraTextDisplayData>();
			text && text->ownerInstance.get() == RE::ExtraTextDisplayData::DisplayDataType::kCustomName && !text->displayName.empty()) {
			item.name = Protocol::Utf8Prefix(text->displayName.c_str(), Protocol::MAX_ITEM_NAME_LENGTH);
		}
		return item;
	}

	// The stacks of a_from's items of a_object, as DropBook::PickStack reads them (stack numbers as RemoveItem takes them).
	static std::vector<DropBook::StackInfo> StacksOf(RE::TESObjectREFR* a_from, const RE::TESBoundObject* a_object)
	{
		std::vector<DropBook::StackInfo> out;
		const auto                       list = a_from ? a_from->inventoryList : nullptr;
		if (!list || !a_object) {
			return out;
		}
		RE::BSAutoReadLock l{ list->rwLock };
		for (auto& item : list->data) {
			if (item.object != a_object) {
				continue;
			}
			for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
				DropBook::StackInfo info{ .count = stack->count };
				const auto          extra = stack->extra.get();
				const auto          instance = extra ? extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
				if (instance && instance->values) {
					info.instanced = true;
					for (const auto& data : instance->GetIndexData()) {
						if (!data.disabled && data.objectID != 0) {
							info.mods.push_back(data.objectID);
						}
					}
				}
				std::ranges::sort(info.mods);
				const auto text = extra ? extra->GetByType<RE::ExtraTextDisplayData>() : nullptr;
				if (text && !text->displayName.empty()) {
					info.name = text->displayName.c_str();
				}
				out.push_back(std::move(info));
			}
			break;  // one entry per base
		}
		return out;
	}

	bool TakeOut(RE::TESObjectREFR* a_from, const Protocol::DroppedItem& a_item, std::int32_t a_count, const std::function<void()>& a_before)
	{
		const auto form = RE::TESForm::GetFormByID(a_item.base);
		const auto object = form ? form->As<RE::TESBoundObject>() : nullptr;
		if (!a_from || !object) {
			return false;
		}
		const auto pick = DropBook::PickStack(StacksOf(a_from, object), a_item, a_count);
		if (pick.kind == DropBook::StackPick::Kind::kNone) {
			return false;
		}
		RE::TESObjectREFR::RemoveItemData data{ object, a_count };
		if (pick.kind == DropBook::StackPick::Kind::kStack) {
			data.stackData.push_back(pick.index);
		}
		if (a_before) {
			a_before();
		}
		a_from->RemoveItem(data);
		return true;
	}
}
