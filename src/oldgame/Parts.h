#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

// The parts of the mod on old Fallout 4 (1.10.163), and what each one needs of the game. A part is on only when every
// address it needs was read in both games' code, with the fields and virtual functions it goes on to use. A unit test
// holds the lists here against tools/oldgen/read.tsv, and at start each address is looked up in the installed Address
// Library: a part that lacks one stays off and the log says so. One part patches the game's code, at two calls
// (oldgame/Rolls.cpp). The use key's replaces two entries of a virtual table (oldgame/Activate.h).
//
// Virtual functions the menu calls or is called by, slot by slot the same in both games: IMenu 00-0F, GameMenuBase 10-13,
// BSInputEventUser 00-08, FunctionHandler 01,
// GFx::Movie 0E, 18, 1B, 21 and 30, its root's 2E, 2F, 30 and 32, GFx::MovieDef 18, MemoryHeap 0A and 0C.
// Fields, the same in both: IMenu +20 to +68, GameMenuBase +70 to +C8, UI's event source +18 and menu mode +1E0, ButtonEvent
// device +08, type +10, handled +24, event +28, code +30, value +38 and held +3C, ControlMap's maps +08 and text entry +140,
// PlayerControls +251, the setting lists +118, a reference's extra data +100.
//
// The gear's. Virtual functions: Actor 6D RemoveItem and C9 DrawWeaponMagicHands, ActorState 22 SetWeaponState, IKeywordFormBase
// 01 HasKeyword, the bases of TESObjectARMO and TESObjectWEAP at the same offsets, BSExtraData 00-02 for the two kinds made here.
// Fields: a reference's base form +E0 and inventory +F8. The inventory's items +58 and lock +78, an item's object +00 and
// stacks +08, a stack's next +10, extra data +18, count +20 and flags +24, whose lowest three bits say it is worn. The
// extra data list's first +08, last +10, kinds +18 and lock +20. The mods of a copy +18 and its template +20, its instance data
// +20. RemoveItemData up to +38. An armor's instance data +250 and a weapon's +198, their effect lists +10 and +A0, a weapon's
// type +137 in it. An object's templates +48, a keyword list +10 and +18, a keyword's name +20. An enchantment's effects +98,
// casting type +D8, delivery +E0 and its effects' explosion +E8. A record's own enchantment +08 in its base. A cell's state +44.
// The middle high data's equipped items +288 and their lock +280. The weapon's slot in a form was not read, so
// the game picks it itself.
//
// Holding a stand-in's 3D (game/Drop3D.h, game/HeldTree.h) calls no address. It is needed here because the old game frees a worn
// part as the current one does, read in both games' code (current -> old):
//   a part taken off: +358AB0 (ID 2194342) -> +1BDF50 (ID 575576), queued or at once by its callers' third argument;
//   its detach queued, task 0x2E, with one reference on the part: +C45C00 (2229191) -> +D58C80 (1076851);
//   the detach: +3589B0 (2194341) -> +1BDE30 (589483), called by the task's case in +D60440, which then lets go of the part;
//   the drain: +BD7240 (2227626) -> +CBF9B0 (188180): +3AC480 (316802) lets go of the scene walk's roots, +D3A560 (704220) runs
//   the tasks, then four waits (+1B50520). That these cover the walk's job is inferred from the same shape, not traced;
//   the scene walk: +4C1A30 (2200155) -> +3AC5D0 (36819), +3C7BE0 (922090), +3D6DE0 (424512) and, for the children, +3CF4E0
//   (673734), with no reference taken on a child.
// Read here, the same in both: Get3D 8C, IsNode 04, a node's children +128 (their count +132), an object's count of
// references +08 and its freeing 01.
//
// The enemies'. Virtual functions: ActorValueOwner (Actor +58) 01 now, 02 at most, 06 with modifier 2 (damage) and 08. Fields:
// the process lists' high actors +40 (count +50), the actor values' health +D8, Actor flags +43C bits 18 (essential) and 19
// (protected), the killer +384, the life state +130 bits 17 to 20, the base form's flags +70 (bit 1 essential, 5 unique, 11
// protected), a form's flags +10 bits 5 (deleted) and 11 (disabled). The hit event: target +E0, cause +E8, whether it holds hit
// data +100, and in that the attacker +40 and the target +44, as handles. Its source has the library's layout, so our sink is
// one like any plugin's. No hook, and no virtual function is replaced.
//
// The rolls'. The leveled actor's resolver calls two functions which are ours instead, at +CE and +52B (oldgame/Rolls.cpp). Fields: a
// zone's lowest level +31, flags +32 (bit 1) and highest +33. An NPC's base data +68, and in it the flags +08 (bit 7 a level that is
// its player's times a number, bit 9 each slot rolled by itself), level +0E, lowest +10, highest +12, the slots in use +16, the default
// template +30, the slots' own +38, the legendary chance +40 (a global, its value +30) and template +48. A leveled list's base +68, and in
// it the entries +18 (each 18 long, form +00, level +12), their count +29 and flags +2B. The rolled one's extra data (kind 2D),
// original +18 and 13 templates +20. A reference's parent cell +B8, base form +E0 and extra data +100, a cell's extra data +48.
namespace OldGameRules
{
	struct Need
	{
		std::uint64_t    id = 0;       // in the old game's Address Library
		std::uint64_t    current = 0;  // in the current game's
		std::string_view name;
	};

	inline constexpr std::array MENU{
		Need{ 548587, 4796314, "UI::Singleton" },
		Need{ 1519575, 2284766, "UI::RegisterMenu" },
		Need{ 82123, 4796377, "UIMessageQueue::Singleton" },
		Need{ 1182019, 2284929, "UIMessageQueue::AddMessage" },
		Need{ 106578, 4796889, "BSScaleformManager::Singleton" },
		Need{ 206895, 4494254, "BSScaleformManager::InitMovieViewport" },
		Need{ 454316, 2667999, "BSScaleformManager::FileUncacheOnMenuOpen" },
		Need{ 40925, 2268797, "BSSystemFileStreamer::UncacheAll" },
		Need{ 67637, 2287415, "SWFToCodeFunctionHandler::RegisterCodeObject" },
		Need{ 912291, 2284723, "GFx::Loader::CreateMovie" },
		Need{ 404814, 2287230, "GFx::Movie::Release" },
		Need{ 788691, 2286078, "GFx::Value::HasMember" },
		Need{ 1517430, 4494126, "GFx::Value::GetMember" },
		Need{ 1360149, 2286589, "GFx::Value::SetMember" },
		Need{ 655847, 2286101, "GFx::Value::Invoke" },
		Need{ 1330475, 2286424, "GFx::Value::PushBack" },
		Need{ 244786, 2286228, "GFx::Value::ObjectAddRef" },
		Need{ 856221, 2286229, "GFx::Value::ObjectRelease" },
		Need{ 939898, 2707353, "Memory::GetGlobalHeap" },
		Need{ 1241790, 2287392, "IMenu::ShouldHandleEvent" },
		Need{ 937304, 2287379, "IMenu::PassesRenderConditionText" },
		Need{ 964859, 2287375, "IMenu::OnSetSafeRect" },
		Need{ 150211, 2287395, "IMenu::ProcessScaleformEvent" },
		Need{ 1071829, 2287374, "IMenu::RefreshPlatform" },
		Need{ 1367353, 2223204, "GameMenuBase::SetIsTopButtonBar" },
		Need{ 1274450, 2223205, "GameMenuBase::OnMenuDisplayStateChanged" },
		Need{ 863029, 2223200, "GameMenuBase::CacheShaderFXQuadsForRenderer_Impl" },
		Need{ 65166, 2223201, "GameMenuBase::TransferCachedShaderFXQuadsForRenderer" },
		Need{ 1554334, 2223202, "GameMenuBase::SetViewportRect" },
		Need{ 583584, 2223203, "GameMenuBase::AppendShaderFXInfos" },
		Need{ 1065592, 2287015, "BSGFxObject::AcquireFlashObjectByPath" },
		Need{ 848563, 2287033, "BSGFxShaderFXTarget::ProcessEvent" },
		Need{ 544646, 2287021, "BSGFxShaderFXTarget::AppendShaderFXInfos" },
		Need{ 783104, 2287029, "BSGFxShaderFXTarget::CreateAndSetFiltersToColor2" },
		Need{ 876001, 2287027, "BSGFxShaderFXTarget::CreateAndSetFiltersToHUD" },
		Need{ 278402, 2287022, "BSGFxShaderFXTarget::EnableShadedBackground" },
		Need{ 421543, 2707340, "ApplyColorUpdateEvent::GetEventSource" },
		Need{ 1227993, 2249707, "UIUtils::PlayMenuSound" },
		Need{ 781703, 4796297, "BSInputEnableManager::Singleton" },
		Need{ 537494, 2268244, "BSInputEnableManager::AllocateNewLayer" },
		Need{ 1432984, 2268263, "BSInputEnableManager::EnableUserEvent" },
		Need{ 1419268, 2268265, "BSInputEnableManager::EnableOtherEvent" },
		Need{ 659989, 2268272, "BSInputEnableLayer::DecRef" },
		Need{ 325206, 4799307, "ControlMap::Singleton" },
		Need{ 1270079, 4491359, "ControlMap::SetTextEntryMode" },
		Need{ 544871, 4799306, "PlayerControls::Singleton" },
		Need{ 767844, 2703234, "INIPrefSettingCollection::Singleton" },
		Need{ 791183, 2704108, "INISettingCollection::Singleton" },
		Need{ 1425657, 2192245, "BSSpinLock::lock" },
		Need{ 343176, 4471522, "MemoryManager::Singleton" },
		Need{ 652767, 2267872, "MemoryManager::Allocate" },
		Need{ 1582181, 2267874, "MemoryManager::Deallocate" },
	};

	inline constexpr std::array NAME_TAGS{
		Need{ 222303, 2190167, "ExtraDataList::SetOverrideName" },
	};

	// The two functions it stands in for are reached through the table alone, never by number.
	inline constexpr std::array USE_KEY{
		Need{ 407804, 4471693, "BSStringT::Set" },
	};

	inline constexpr std::array GEAR{
		Need{ 1174340, 4798287, "ActorEquipManager::Singleton" },
		Need{ 988029, 2231392, "ActorEquipManager::EquipObject" },
		Need{ 1292493, 2231395, "ActorEquipManager::UnequipObject" },
		Need{ 78185, 2200949, "TESObjectREFR::AddInventoryItem" },
		Need{ 1329859, 2190088, "ExtraDataList::Ctor" },
		Need{ 1095748, 2197563, "BGSObjectInstance::ctor" },
		Need{ 1191757, 2189025, "BGSObjectInstanceExtra::AddMod" },
		Need{ 147297, 2189244, "BGSMod::Template::Items::CreateInstanceDataForObjectAndExtra" },
		Need{ 113585, 2198325, "TESBoundObject::ApplyMods" },
		Need{ 842040, 842040, "BSExtraData's virtual table" },
		Need{ 137209, 137209, "BGSObjectInstanceExtra's virtual table" },
		Need{ 179124, 179124, "ExtraInstanceData's virtual table" },
		Need{ 422985, 4796465, "TESForm::AllForms" },
		Need{ 691815, 4796476, "TESForm::AllFormsMapLock" },
		Need{ 1376557, 2193103, "TESForm::GetFile" },
		Need{ 256520, 2194744, "PowerArmor::GetFrameKeyword" },
		Need{ 933667, 2194757, "PowerArmor::GetDefaultFrame" },
		Need{ 1573164, 2267897, "BSReadWriteLock::lock_read" },
		Need{ 336186, 2267898, "BSReadWriteLock::lock_write" },
		Need{ 1425657, 2192245, "BSSpinLock::lock" },
		Need{ 343176, 4471522, "MemoryManager::Singleton" },
		Need{ 652767, 2267872, "MemoryManager::Allocate" },
		Need{ 1582181, 2267874, "MemoryManager::Deallocate" },
	};

	inline constexpr std::array ENEMIES{
		Need{ 1569706, 4796160, "ProcessLists::Singleton" },
		Need{ 405390, 2189587, "ActorValue::Singleton" },
		Need{ 1411899, 2201886, "TESHitEvent::GetEventSource" },
		Need{ 1148686, 2229968, "Actor::GetHostileToActor" },
		Need{ 1085880, 2229621, "Actor::CalculateEssentialProtected" },
		Need{ 1523716, 2229715, "the kill the console's kill calls" },
		Need{ 1425657, 2192245, "BSSpinLock::lock" },
		Need{ 343176, 4471522, "MemoryManager::Singleton" },
		Need{ 652767, 2267872, "MemoryManager::Allocate" },
		Need{ 1582181, 2267874, "MemoryManager::Deallocate" },
	};

	inline constexpr std::array ROLLS{
		Need{ 382446, 2192884, "the leveled actor's resolver" },
		Need{ 544297, 2202656, "TESObjectREFR::IsLeveledCreatureResolved" },
		Need{ 472572, 2192884, "the build of a leveled actor" },
		Need{ 1413642, 2202627, "TESObjectREFR::GetEncounterZone" },
		Need{ 1520699, 2190356, "ExtraDataList::GetEncounterZone" },
		Need{ 710612, 2200243, "TESObjectCELL's own encounter zone" },
		Need{ 1254572, 4798032, "the encounter zone that stands for none" },
		Need{ 917456, 2199472, "BGSEncounterZone's level for the player" },
		Need{ 1578631, 2190331, "ExtraDataList::GetLevCreaModifier" },
		Need{ 922962, 2233056, "PlayerCharacter::GetDifficultyLevel" },
		Need{ 746800, 2209078, "the difficulty's legendary multipliers" },
		Need{ 661617, 2229734, "Actor::GetLevel" },
		Need{ 405390, 2189587, "ActorValue::Singleton" },
		Need{ 1573164, 2267897, "BSReadWriteLock::lock_read" },
	};

	struct Part
	{
		bool                  on = false;
		std::string_view      what;
		std::string_view      why{};    // when off
		std::span<const Need> needs{};  // beside the core's own (Engine.h)
	};

	inline constexpr std::array PARTS{
		Part{ true, "Joining a server by address (sServerAddress, or the menu)" },
		Part{ true, "Other players' stand-ins, moving and crouching" },
		Part{ true, "Notices on the HUD" },
		Part{ true, "The multiplayer menu and its key: host, invite, join by address, leave, who is here", {}, MENU },
		Part{ true, "Other players' names on their stand-ins", {}, NAME_TAGS },
		Part{ true, "The use key leaves stand-ins alone", {}, USE_KEY },
		Part{ true, "Stand-ins' clothes and weapons, drawn and put away", {}, GEAR },
		Part{ true, "Stand-ins' 3D and worn parts held until the game is done with them" },
		Part{ false, "The menu's other pages (host controls, friends, mods, settings)", "they work on parts that are off" },
		Part{ false, "The multiplayer entry in the main and pause menus", "its hooks are not read" },
		Part{ true, "Steam invites and Join Game, through Steam's relays only (while Steam is there, which the log says)" },
		Part{ true, "Hosting from the game's menu, for friends who come through Steam" },
		Part{ false, "Pings, compass and map markers", "their addresses are not confirmed" },
		Part{ false, "Voice chat", "it goes over Steam's voice, never checked here" },
		Part{ false, "Stand-ins' faces, grenades and power armor", "their addresses are not confirmed" },
		Part{ true, "Enemies' deaths and health, of those a plugin placed that are hostile and neither essential, protected nor unique", {}, ENEMIES },
		Part{ true, "The same enemy at a leveled spot, of those a plugin placed and nobody has met yet", {}, ROLLS },
		Part{ false, "Combat between players, where enemies stand and what they do, and enemies made as the game runs", "not brought over" },
		Part{ false, "Stand-ins in their players' factions", "its addresses are not confirmed" },
		Part{ false, "Robots' parts", "their addresses are not confirmed" },
		Part{ false, "Shared radio stations", "their addresses are not confirmed" },
		Part{ false, "Shared loot, quests, settlements, time and weather", "not brought over" },
		Part{ false, "Crash and freeze reports", "not brought over, use Buffout 4" },
	};
}
