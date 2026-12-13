// The gear classifier (GearClass) over recorded item facts: what Fallout4.esm, its DLC and the Creation Club plugins of
// 1.11.240 record for each item (its type, record flags, biped slots, keywords and enchantment), read from the game's
// files by the design's scanner. Only those facts are here, never anything of the game's assets. The ids are the
// records' own (the three ESLs' as if loaded as light plugins 0, 1 and 2); editor ids are in the comments. Rows marked synthetic
// stand for a mod's item, which no game data holds.

#include "Test.h"
#include "game/FrameLoan.h"
#include "game/GearClass.h"

#include <cstdio>
#include <string>
#include <vector>

using GearClass::FormType;
using GearClass::ItemFacts;
using GearClass::Kind;

namespace
{
	constexpr std::uint32_t SLOT_30 = 1u << 0;   // hair top
	constexpr std::uint32_t SLOT_41 = 1u << 11;  // body (a power armor torso)
	constexpr std::uint32_t SLOT_60 = 1u << 30;  // the Pip-Boy
	constexpr std::uint32_t SLOT_61 = 1u << 31;  // FX

	struct Row
	{
		const char*   name;  // the editor id, for a failure's message
		ItemFacts     facts;
		Kind          kind;
		std::uint16_t traits;
	};

	ItemFacts Armor(std::uint32_t a_id, std::uint32_t a_slots, bool a_playable = true)
	{
		return { .type = FormType::kArmor, .id = a_id, .playable = a_playable, .bipedSlots = a_slots };
	}

	ItemFacts Weapon(std::uint32_t a_id, std::int8_t a_type)
	{
		return { .type = FormType::kWeapon, .id = a_id, .weaponType = a_type };
	}

	ItemFacts Carried(FormType a_type, std::uint32_t a_id, bool a_battery = false)
	{
		return { .type = a_type, .id = a_id, .battery = a_battery };
	}

	template <class F>
	ItemFacts With(ItemFacts a_facts, F&& a_set)
	{
		a_set(a_facts);
		return a_facts;
	}

	using namespace GearClass;

	const ItemFacts FRAME = With(Armor(0x0003E577, 0x40000038, false), [](ItemFacts& f) { f.kwPowerArmor = f.kwFrame = true; });  // ArmorPoweredFrame

	// Every row, with the class it must get.
	const std::vector<Row>& Rows()
	{
		static const std::vector<Row> rows{
			// The Pip-Boy: non-playable, named before the playable test.
			{ "Pipboy", With(Armor(0x00021B3B, SLOT_60, false), [](ItemFacts& f) { f.pipboy = true; }), Kind::kPipboy, kNonPlayable },
			{ "PipboyDusty", With(Armor(0x0006D7B8, SLOT_60, false), [](ItemFacts& f) { f.pipboy = true; }), Kind::kPipboy, kNonPlayable },
			// The six frame items: non-playable, ArmorTypePower and isPowerArmorFrame. The Raider one is the default frame.
			{ "ArmorPoweredFrame", FRAME, Kind::kFrameItem, kNonPlayable },
			{ "ArmorPoweredFrameBOS", With(FRAME, [](ItemFacts& f) { f.id = 0x00198B13; }), Kind::kFrameItem, kNonPlayable },
			{ "ArmorPoweredFrameRaider", With(FRAME, [](ItemFacts& f) { f.id = 0x001909D6; f.defaultFrame = true; }), Kind::kFrameItem, kNonPlayable },
			{ "ArmorPoweredFrameWastelander", With(FRAME, [](ItemFacts& f) { f.id = 0x001909D5; }), Kind::kFrameItem, kNonPlayable },
			{ "ArmorPoweredFrameAtomCat", With(FRAME, [](ItemFacts& f) { f.id = 0x001909D1; }), Kind::kFrameItem, kNonPlayable },
			{ "ArmorPoweredFrameIngram", With(FRAME, [](ItemFacts& f) { f.id = 0x00140D7B; }), Kind::kFrameItem, kNonPlayable },
			// A frame item with no frame keyword is still one when it is the default frame (as Equipment::IsFrameItem has it).
			{ "(synthetic) a default frame without the keyword", With(FRAME, [](ItemFacts& f) { f.kwFrame = false; f.defaultFrame = true; }), Kind::kFrameItem, kNonPlayable },
			// Power armor pieces.
			{ "Armor_Power_T60_Torso", With(Armor(0x00140C42, SLOT_41), [](ItemFacts& f) { f.kwPowerArmor = f.paRaceAddon = true; }), Kind::kPowerArmorPiece, kFrameWearable },
			{ "ccBGSFO4115_Armor_Power_X02_Torso", With(Armor(0xFE000807, 0x00000840), [](ItemFacts& f) { f.kwPowerArmor = f.paRaceAddon = true; }), Kind::kPowerArmorPiece, kFrameWearable },
			{ "DN015_Armor_Power_Torso", With(Armor(0x001C0382, SLOT_41), [](ItemFacts& f) { f.kwPowerArmor = f.paRaceAddon = f.kwFeatured = f.enchanted = true; }), Kind::kPowerArmorPiece,
				kFrameWearable | kFeatured | kEnchanted },
			{ "ccFSVFO4007_Decapitalist_PAHelm", With(Armor(0xFE002233, 0x005F0007), [](ItemFacts& f) { f.kwPowerArmor = f.kwFeatured = true; }), Kind::kPowerArmorPiece,
				kFrameWearable | kFeatured },
			// ArmorTypePower, but non-playable FX in slot 61: no piece.
			{ "PowerArmorCoreGlow", With(Armor(0x000897FC, SLOT_61, false), [](ItemFacts& f) { f.kwPowerArmor = true; }), Kind::kBodyEffect, kNonPlayable | kFxSlot },
			{ "DLC04PowerArmorShockFX", With(Armor(0x0602BBE9, SLOT_61, false), [](ItemFacts& f) { f.kwPowerArmor = true; }), Kind::kBodyEffect, kNonPlayable | kFxSlot },
			// Clothes.
			{ "MS04_SilverShroudArmor_15", With(Armor(0x0002F525, 0x0000F838), [](ItemFacts& f) { f.kwFeatured = f.enchanted = true; }), Kind::kClothing, kFeatured | kEnchanted },
			{ "ClothesSilverShroud", With(Armor(0x0014E58B, 0x0000F838), [](ItemFacts& f) { f.enchanted = true; }), Kind::kClothing, kEnchanted },
			{ "Armor_Vault111_Underwear", Armor(0x0001EED7, 0x000007C8), Kind::kClothing, 0 },  // its frame-pick keyword is not a class fact
			{ "ccFSVFO4007_ClothesPinkFeltHat", With(Armor(0xFE0026CA, 0x00010001), [](ItemFacts& f) { f.kwFeatured = f.enchanted = true; }), Kind::kClothing, kFeatured | kEnchanted },
			{ "(synthetic) a backpack made for power armor", With(Armor(0x0A000800, 1u << 25), [](ItemFacts& f) { f.paRaceAddon = true; }), Kind::kClothing, kFrameWearable },
			// Body effects: by the FX slot even when playable, or by the flag.
			{ "FXVault111ExitIdleLookUpInElevatorArmor", Armor(0x00056CF1, SLOT_61), Kind::kBodyEffect, kFxSlot },
			{ "SkinTurretStanding", Armor(0x000B1F09, SLOT_61 | (1u << 3)), Kind::kBodyEffect, kFxSlot },
			{ "SupermutantBlindfold", With(Armor(0x00179F7A, 1u << 17, false), [](ItemFacts& f) { f.kwFeatured = true; }), Kind::kBodyEffect, kNonPlayable | kFeatured },
			// Weapons.
			{ "fragGrenade", Weapon(0x000EEBED, WEAPON_GRENADE), Kind::kThrowable, 0 },
			{ "fragMine", Weapon(0x000E56C2, WEAPON_MINE), Kind::kThrowable, 0 },
			{ "ccSBJFO4003_PiggyBankBomb", Weapon(0xFE0010F5, WEAPON_GRENADE), Kind::kThrowable, 0 },
			{ "LibertyPrimeBomb", Weapon(0x0017D52A, WEAPON_GRENADE), Kind::kThrowable, 0 },
			{ "10mm", Weapon(0x00004822, WEAPON_GUN), Kind::kGun, 0 },
			{ "Cryolator", With(Weapon(0x00171B2B, WEAPON_GUN), [](ItemFacts& f) { f.kwFeatured = f.enchanted = true; }), Kind::kGun, kFeatured | kEnchanted },
			{ "Knife", Weapon(0x000913CA, 1), Kind::kMelee, 0 },
			{ "DN160_GrognakAxe", With(Weapon(0x00183FCD, 5), [](ItemFacts& f) { f.kwFeatured = true; }), Kind::kMelee, kFeatured },
			{ "UnarmedHuman", Weapon(0x000C2C27, 0), Kind::kMelee, 0 },
			{ "(synthetic) a bow (type 7): a melee swing until the class learns bows", Weapon(0x0A000801, 7), Kind::kMelee, 0 },
			// Fusion cores: the battery keyword, whatever the type.
			{ "AmmoFusionCore", Carried(FormType::kAmmo, FrameLoan::FUSION_CORE, true), Kind::kFusionCore, 0 },
			{ "AmmoFusionCoreNoSteal", Carried(FormType::kAmmo, FrameLoan::FUSION_CORE_NO_STEAL, true), Kind::kFusionCore, 0 },
			{ "AmmoFusionCoreMeltdown (an NPC's, no keyword)", Carried(FormType::kAmmo, 0x00178D66), Kind::kAmmo, 0 },
			{ "CompanionAmmoFusionCell", Carried(FormType::kAmmo, 0x00245D69), Kind::kAmmo, 0 },
			{ "Ammo10mm", Carried(FormType::kAmmo, 0x0001F276), Kind::kAmmo, 0 },
			{ "(synthetic) a mod's core, a MISC", Carried(FormType::kMisc, 0x0A000802, true), Kind::kFusionCore, 0 },
			{ "(synthetic) a mod's core, an ALCH", Carried(FormType::kAid, 0x0A000803, true), Kind::kFusionCore, 0 },
			{ "(synthetic) a mod's core, an AMMO", Carried(FormType::kAmmo, 0x0A000804, true), Kind::kFusionCore, 0 },
			// Other carried items.
			{ "(synthetic) a magazine", With(Carried(FormType::kBook, 0x0A000805), [](ItemFacts& f) { f.kwFeatured = true; }), Kind::kBook, kFeatured },
			{ "(synthetic) a bobblehead", With(Carried(FormType::kMisc, 0x0A000806), [](ItemFacts& f) { f.kwFeatured = true; }), Kind::kMisc, kFeatured },
			// The frame's furniture.
			{ "PowerArmorFrameFurnitureNoCore", With(ItemFacts{ .type = FormType::kFurniture, .id = 0x0002079E }, [](ItemFacts& f) { f.kwFurniturePA = true; }),
				Kind::kFrameFurniture, 0 },
			{ "(synthetic) a chair", ItemFacts{ .type = FormType::kFurniture, .id = 0x0A000807 }, Kind::kNotItem, 0 },
		};
		return rows;
	}

	// ---- Today's tests, over the same facts (the golden test) ----
	bool OldCore(const ItemFacts& a_facts)  // FrameLoans' IsCore before this change
	{
		return a_facts.type == FormType::kAmmo && FrameLoan::IsCoreId(a_facts.id);
	}

	bool OldPiece(const ItemFacts& a_facts)  // Equipment::IsPowerArmorPiece: ArmorTypePower (the keyword the default object names), not a frame item
	{
		return a_facts.type == FormType::kArmor && a_facts.kwPowerArmor && !(a_facts.kwFrame || a_facts.defaultFrame);
	}

	bool OldThrowable(const ItemFacts& a_facts)  // Equipment's IsThrowable
	{
		return a_facts.type == FormType::kWeapon && (a_facts.weaponType == WEAPON_GRENADE || a_facts.weaponType == WEAPON_MINE);
	}

	LootScope::ItemFacts OldLoot(const ItemFacts& a_facts)  // WorldSync's ReadItemFacts
	{
		using Item = LootScope::Item;
		LootScope::ItemFacts out;
		switch (a_facts.type) {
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
		default:
			return out;
		}
		out.featured = a_facts.kwFeatured;
		return out;
	}

	bool Synthetic(const Row& a_row)
	{
		return std::string_view{ a_row.name }.starts_with("(synthetic)");
	}
}

TEST("gear class: every recorded item gets its kind and traits")
{
	for (const auto& row : Rows()) {
		const auto c = Classify(row.facts);
		if (c.kind != row.kind || c.traits != row.traits) {
			std::printf("    %s: %s %s, wanted %s %s\n", row.name, std::string{ Name(c.kind) }.c_str(), TraitNames(c.traits).c_str(), std::string{ Name(row.kind) }.c_str(),
				TraitNames(row.traits).c_str());
		}
		CHECK(c.kind == row.kind);
		CHECK(c.traits == row.traits);
	}
}

TEST("gear class: a fusion core is an AMMO, MISC or ALCH with the battery keyword, and nothing else is, keyword or not")
{
	for (const auto type : { FormType::kAmmo, FormType::kMisc, FormType::kAid }) {
		CHECK(Classify(Carried(type, 0x0A000900, true)).kind == Kind::kFusionCore);
		CHECK(Classify(Carried(type, 0x0A000900, false)).kind != Kind::kFusionCore);
		CHECK(BatteryType(type));
	}
	// The engine reads the battery keyword of those three types only (+987DF0): on armor or a weapon it means nothing.
	for (const auto type : { FormType::kArmor, FormType::kWeapon, FormType::kBook, FormType::kKey, FormType::kIngredient, FormType::kComponent, FormType::kFurniture, FormType::kOther }) {
		CHECK(Classify(Carried(type, 0x0A000900, true)).kind != Kind::kFusionCore);
		CHECK(!BatteryType(type));
	}
	// A fusion core is still ammo, misc or aid to LootScope.
	CHECK(ToLoot(Classify(Carried(FormType::kAmmo, FrameLoan::FUSION_CORE, true))).kind == LootScope::Item::kAmmo);
	CHECK(ToLoot(Classify(Carried(FormType::kMisc, 0x0A000900, true))).kind == LootScope::Item::kMisc);
}

TEST("gear class: today's tests and the class agree on every recorded game item, but where this step means to differ")
{
	int compared = 0;
	for (const auto& row : Rows()) {
		const auto c = Classify(row.facts);
		const auto name = std::string_view{ row.name };
		// The one change this step makes: a mod's core is a core by the battery keyword, where the id test said no.
		const bool modCore = Synthetic(row) && row.facts.battery && BatteryType(row.facts.type);
		CHECK((OldCore(row.facts) == Answer(c, Question::kFusionCore)) != modCore);
		// Shadow only (logged in a game, nothing changes): the two non-playable FX armors that carry ArmorTypePower are no
		// piece to the class, where Equipment::IsPowerArmorPiece says they are.
		const bool fxPower = name == "PowerArmorCoreGlow" || name == "DLC04PowerArmorShockFX";
		CHECK((OldPiece(row.facts) == Answer(c, Question::kPowerArmorPiece)) != fxPower);
		CHECK(OldThrowable(row.facts) == Answer(c, Question::kThrowable));
		CHECK(SameLoot(OldLoot(row.facts), ToLoot(c)));
		compared += Synthetic(row) ? 0 : 1;
	}
	CHECK(compared >= 30);
}

TEST("gear class: the game's two fusion cores are cores by both tests, so lending a vanilla frame is unchanged")
{
	for (const auto id : { FrameLoan::FUSION_CORE, FrameLoan::FUSION_CORE_NO_STEAL }) {
		const auto facts = Carried(FormType::kAmmo, id, true);
		CHECK(OldCore(facts));
		CHECK(Classify(facts).kind == Kind::kFusionCore);
	}
}

TEST("gear class: names for the log")
{
	CHECK(Name(Kind::kFusionCore) == "fusionCore");
	CHECK(Name(Question::kPowerArmorPiece) == "power armor piece");
	CHECK(TraitNames(0) == "-");
	CHECK(TraitNames(kNonPlayable | kFxSlot) == "nonPlayable,fxSlot");
	CHECK(SlotNames(SLOT_41 | (1u << 6)) == "36,41");
	CHECK(SlotNames(SLOT_30) == "30");
	CHECK(SlotNames(0) == "-");
}

TEST("gear class: playable is an armor fact only: the reader reads it of nothing else, and the class asks it of nothing else")
{
	CHECK(Classify(ItemFacts{ .type = FormType::kWeapon, .playable = false, .weaponType = WEAPON_GUN }).traits == 0);
	CHECK(Classify(ItemFacts{ .type = FormType::kAmmo, .playable = false, .battery = true }).kind == Kind::kFusionCore);
	CHECK(Classify(ItemFacts{ .type = FormType::kAmmo, .playable = false, .battery = true }).traits == 0);
	CHECK(Classify(ItemFacts{ .type = FormType::kArmor, .playable = false }).traits == kNonPlayable);
}
