#pragma once

#include "game/LootScope.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

// What an item is, from what its base form records: one kind and a set of traits. The facts are read through the
// engine's own default objects (GearFacts.cpp), never by form id or editor id, so a mod's gear is classed as the game
// classes it. Kept free of the game so it can be tested over recorded facts (tests/GearClassTests.cpp).
//
// Policies stay with their callers: the class only answers what an item is. One caller decides by it so far, the
// frame lending's fusion core test (FrameLoans); the others still run their own tests, and GearFacts logs where they
// and the class disagree (shadow mode).
namespace GearClass
{
	// The base form's type, as far as the class cares.
	enum class FormType : std::uint8_t
	{
		kOther,
		kArmor,       // ARMO
		kWeapon,      // WEAP
		kAmmo,        // AMMO
		kMisc,        // MISC
		kAid,         // ALCH
		kBook,        // BOOK
		kNote,        // NOTE (holotapes)
		kKey,         // KEYM
		kIngredient,  // INGR
		kComponent,   // CMPO
		kFurniture,   // FURN
	};

	// The engine's weapon types (WEAPON_TYPE) the class reads.
	inline constexpr std::int8_t WEAPON_GUN = 9;
	inline constexpr std::int8_t WEAPON_GRENADE = 10;
	inline constexpr std::int8_t WEAPON_MINE = 11;

	// The FX slot (61) in an armor's biped slots, where bit 0 is slot 30.
	inline constexpr std::uint32_t FX_SLOT = 1u << (61 - 30);

	// What the adapter reads of a base form. Every role comes from the engine's default objects.
	struct ItemFacts
	{
		FormType      type = FormType::kOther;
		std::uint32_t id = 0;          // for the log only: never a rule
		bool          runtime = false;  // made by this game at runtime (FF......)
		bool          playable = true;  // ARMO only (its record's non-playable flag clear, +262590); not read for other types
		bool          enchanted = false;  // the record's own enchantment (ARMO, WEAP)
		std::uint32_t bipedSlots = 0;     // ARMO: slots 30-61, bit 0 is 30
		bool          paRaceAddon = false;  // ARMO: an addon for the power armor race (PowerArmor::GetPowerArmorRace)
		bool          kwPowerArmor = false;  // PowerArmorArmorKeyword_DO (PowerArmor::GetArmorKeyword, ArmorTypePower)
		bool          kwFrame = false;       // PowerArmorFrameKeyword_DO (PowerArmor::GetFrameKeyword)
		bool          defaultFrame = false;  // the form PowerArmorDefaultFrameArmor_DO names (PowerArmor::GetDefaultFrame)
		bool          battery = false;       // PowerArmor::IsPowerArmorBattery: PowerArmorBatteryKeyword_DO on an AMMO, MISC or ALCH
		bool          kwFeatured = false;    // FeaturedItem_DO
		bool          kwFurniturePA = false;  // FURN: PowerArmorKeyword_DO (PowerArmor::GetFurnitureKeyword)
		bool          pipboy = false;         // the form PipboyCleanObject_DO or PipboyDustyObject_DO names
		std::int8_t   weaponType = -1;        // WEAP: WEAPON_TYPE; -1 when not a weapon
	};

	enum class Kind : std::uint8_t
	{
		kNotItem,
		// worn
		kClothing,         // playable armor that is not power armor
		kPipboy,
		kPowerArmorPiece,  // the power armor keyword, playable, not a frame item
		kFrameItem,        // the frame as an item, worn while in one
		kBodyEffect,       // non-playable, or in the FX slot, and not the Pip-Boy or a frame item: skins, FX, tokens
		// held
		kGun,
		kMelee,
		kThrowable,
		// carried
		kAmmo,
		kFusionCore,  // an AMMO, MISC or ALCH with the battery keyword: what the engine counts a core by
		kAid,
		kBook,
		kNote,
		kKey,
		kMisc,
		kIngredient,
		kComponent,
		// placed
		kFrameFurniture,
	};

	enum Trait : std::uint16_t
	{
		kRuntime = 1 << 0,
		kNonPlayable = 1 << 1,  // armor only
		kFeatured = 1 << 2,
		kEnchanted = 1 << 3,
		kFrameWearable = 1 << 4,  // shows on a power armor frame: a piece, or armor with a power armor race addon
		kFxSlot = 1 << 5,
	};

	struct Class
	{
		Kind          kind = Kind::kNotItem;
		FormType      type = FormType::kOther;
		std::uint16_t traits = 0;
		std::uint32_t bipedSlots = 0;
		std::int8_t   weaponType = -1;

		[[nodiscard]] constexpr bool Has(Trait a_trait) const { return (traits & a_trait) != 0; }
	};

	// A form type an engine battery can be (+987DF0, ID 2219422, PowerArmor::IsPowerArmorBattery: MISC, AMMO, ALCH).
	constexpr bool BatteryType(FormType a_type)
	{
		return a_type == FormType::kAmmo || a_type == FormType::kMisc || a_type == FormType::kAid;
	}

	constexpr Kind ArmorKind(const ItemFacts& a_facts)
	{
		// The Pip-Boy and frame items are named before the playable test: both are non-playable (measured).
		if (a_facts.pipboy) {
			return Kind::kPipboy;
		}
		if (a_facts.kwFrame || a_facts.defaultFrame) {
			return Kind::kFrameItem;
		}
		const bool fx = (a_facts.bipedSlots & FX_SLOT) != 0;
		if (a_facts.kwPowerArmor && a_facts.playable && !fx) {
			return Kind::kPowerArmorPiece;
		}
		if (!a_facts.playable || fx) {
			return Kind::kBodyEffect;  // the 2 non-playable FX armors with ArmorTypePower among them (PowerArmorCoreGlow)
		}
		return Kind::kClothing;
	}

	constexpr Kind WeaponKind(std::int8_t a_type)
	{
		return a_type == WEAPON_GRENADE || a_type == WEAPON_MINE ? Kind::kThrowable : a_type == WEAPON_GUN ? Kind::kGun : Kind::kMelee;
	}

	constexpr Class Classify(const ItemFacts& a_facts)
	{
		Class out;
		out.type = a_facts.type;
		out.bipedSlots = a_facts.type == FormType::kArmor ? a_facts.bipedSlots : 0;
		out.weaponType = a_facts.type == FormType::kWeapon ? a_facts.weaponType : -1;
		switch (a_facts.type) {
		case FormType::kFurniture:
			out.kind = a_facts.kwFurniturePA ? Kind::kFrameFurniture : Kind::kNotItem;
			break;
		case FormType::kArmor:
			out.kind = ArmorKind(a_facts);
			break;
		case FormType::kWeapon:
			out.kind = WeaponKind(a_facts.weaponType);
			break;
		case FormType::kAmmo:
			out.kind = a_facts.battery ? Kind::kFusionCore : Kind::kAmmo;
			break;
		case FormType::kMisc:
			out.kind = a_facts.battery ? Kind::kFusionCore : Kind::kMisc;
			break;
		case FormType::kAid:
			out.kind = a_facts.battery ? Kind::kFusionCore : Kind::kAid;
			break;
		case FormType::kBook:
			out.kind = Kind::kBook;
			break;
		case FormType::kNote:
			out.kind = Kind::kNote;
			break;
		case FormType::kKey:
			out.kind = Kind::kKey;
			break;
		case FormType::kIngredient:
			out.kind = Kind::kIngredient;
			break;
		case FormType::kComponent:
			out.kind = Kind::kComponent;
			break;
		case FormType::kOther:
			out.kind = Kind::kNotItem;
			break;
		}
		std::uint16_t traits = 0;
		traits |= a_facts.runtime ? kRuntime : 0;
		traits |= a_facts.type == FormType::kArmor && !a_facts.playable ? kNonPlayable : 0;
		traits |= a_facts.kwFeatured ? kFeatured : 0;
		traits |= a_facts.enchanted ? kEnchanted : 0;
		traits |= out.kind == Kind::kPowerArmorPiece || (out.kind == Kind::kClothing && a_facts.paRaceAddon) ? kFrameWearable : 0;
		traits |= (out.bipedSlots & FX_SLOT) != 0 ? kFxSlot : 0;
		out.traits = traits;
		return out;
	}

	// The LootScope facts of a class: its kind by form type (a fusion core is still ammo, misc or aid there), and the
	// featured keyword (bobbleheads and magazines, and Grognak's axe, the Cryolator, the Silver Shroud and Creation Club
	// gear that carry it: personal loot by design).
	constexpr LootScope::ItemFacts ToLoot(const Class& a_class)
	{
		using Item = LootScope::Item;
		LootScope::ItemFacts out;
		switch (a_class.type) {
		case FormType::kKey:
			out.kind = Item::kKey;
			break;
		case FormType::kNote:
			out.kind = Item::kNote;
			break;
		case FormType::kBook:
			out.kind = Item::kBook;
			break;
		case FormType::kWeapon:
			out.kind = Item::kWeapon;
			break;
		case FormType::kArmor:
			out.kind = Item::kArmor;
			break;
		case FormType::kMisc:
			out.kind = Item::kMisc;
			break;
		case FormType::kAmmo:
			out.kind = Item::kAmmo;
			break;
		case FormType::kAid:
			out.kind = Item::kAid;
			break;
		case FormType::kIngredient:
			out.kind = Item::kIngredient;
			break;
		case FormType::kComponent:
			out.kind = Item::kComponent;
			break;
		case FormType::kFurniture:
		case FormType::kOther:
			return out;  // not an inventory item: no featured fact either, as WorldSync's reading had it
		}
		out.featured = a_class.Has(kFeatured);
		return out;
	}

	// ---- Shadow mode -----------------------------------------------------------------------------------------
	// The questions today's code answers with its own tests. Each caller passes its own answer; GearFacts logs, once per
	// form and question, where the class answers otherwise.
	enum class Question : std::uint8_t
	{
		kFusionCore,       // FrameLoan::IsCoreId over AMMO (the old rule; the class now decides)
		kPowerArmorPiece,  // Equipment::IsPowerArmorPiece: the ArmorTypePower keyword by editor id, not a frame item
		kThrowable,        // Equipment's throwable test: weapon type 10 or 11
		kLoot,             // WorldSync's LootScope facts: its kind by form type, and featured
	};

	// The class's answer to a yes-or-no question (kLoot is compared by ToLoot).
	constexpr bool Answer(const Class& a_class, Question a_question)
	{
		switch (a_question) {
		case Question::kFusionCore:
			return a_class.kind == Kind::kFusionCore;
		case Question::kPowerArmorPiece:
			return a_class.kind == Kind::kPowerArmorPiece;
		case Question::kThrowable:
			return a_class.kind == Kind::kThrowable;
		case Question::kLoot:
			return false;
		}
		return false;
	}

	constexpr bool SameLoot(const LootScope::ItemFacts& a_a, const LootScope::ItemFacts& a_b)
	{
		return a_a.kind == a_b.kind && a_a.featured == a_b.featured;
	}

	constexpr std::string_view Name(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kNotItem:
			return "notItem";
		case Kind::kClothing:
			return "clothing";
		case Kind::kPipboy:
			return "pipboy";
		case Kind::kPowerArmorPiece:
			return "powerArmorPiece";
		case Kind::kFrameItem:
			return "frameItem";
		case Kind::kBodyEffect:
			return "bodyEffect";
		case Kind::kGun:
			return "gun";
		case Kind::kMelee:
			return "melee";
		case Kind::kThrowable:
			return "throwable";
		case Kind::kAmmo:
			return "ammo";
		case Kind::kFusionCore:
			return "fusionCore";
		case Kind::kAid:
			return "aid";
		case Kind::kBook:
			return "book";
		case Kind::kNote:
			return "note";
		case Kind::kKey:
			return "key";
		case Kind::kMisc:
			return "misc";
		case Kind::kIngredient:
			return "ingredient";
		case Kind::kComponent:
			return "component";
		case Kind::kFrameFurniture:
			return "frameFurniture";
		}
		return "?";
	}

	constexpr std::string_view Name(Question a_question)
	{
		switch (a_question) {
		case Question::kFusionCore:
			return "fusion core";
		case Question::kPowerArmorPiece:
			return "power armor piece";
		case Question::kThrowable:
			return "throwable";
		case Question::kLoot:
			return "loot kind";
		}
		return "?";
	}

	constexpr std::string_view Name(FormType a_type)
	{
		switch (a_type) {
		case FormType::kOther:
			return "other";
		case FormType::kArmor:
			return "ARMO";
		case FormType::kWeapon:
			return "WEAP";
		case FormType::kAmmo:
			return "AMMO";
		case FormType::kMisc:
			return "MISC";
		case FormType::kAid:
			return "ALCH";
		case FormType::kBook:
			return "BOOK";
		case FormType::kNote:
			return "NOTE";
		case FormType::kKey:
			return "KEYM";
		case FormType::kIngredient:
			return "INGR";
		case FormType::kComponent:
			return "CMPO";
		case FormType::kFurniture:
			return "FURN";
		}
		return "?";
	}

	// The traits as comma-separated names ("-" for none).
	inline std::string TraitNames(std::uint16_t a_traits)
	{
		constexpr std::pair<Trait, std::string_view> NAMES[]{ { kRuntime, "runtime" }, { kNonPlayable, "nonPlayable" }, { kFeatured, "featured" }, { kEnchanted, "enchanted" },
			{ kFrameWearable, "frameWearable" }, { kFxSlot, "fxSlot" } };
		std::string out;
		for (const auto& [trait, name] : NAMES) {
			if (a_traits & trait) {
				out += out.empty() ? "" : ",";
				out += name;
			}
		}
		return out.empty() ? "-" : out;
	}

	// The biped slots as slot numbers ("41,46"; "-" for none).
	inline std::string SlotNames(std::uint32_t a_slots)
	{
		std::string out;
		for (int bit = 0; bit < 32; ++bit) {
			if (a_slots & (1u << bit)) {
				out += out.empty() ? "" : ",";
				out += std::to_string(30 + bit);
			}
		}
		return out.empty() ? "-" : out;
	}
}
