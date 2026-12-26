#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

// The parts of the mod on old Fallout 4 (1.10.163), and what each one needs of the game. A part is on only when every
// address it needs was read in both games' code, with the fields and virtual functions it goes on to use. A unit test
// holds the lists here against tools/oldgen/read.tsv, and at start each address is looked up in the installed Address
// Library: a part that lacks one stays off and the log says so. No part here patches the game's code.
//
// Virtual functions the menu calls or is called by, slot by slot the same in both games: IMenu 00-0F, GameMenuBase 10-13,
// BSInputEventUser 00-08, FunctionHandler 01,
// GFx::Movie 0E, 18, 1B, 21 and 30, its root's 2E, 2F, 30 and 32, GFx::MovieDef 18, MemoryHeap 0A and 0C.
// Fields, the same in both: IMenu +20 to +68, GameMenuBase +70 to +C8, UI's event source +18 and menu mode +1E0, ButtonEvent
// device +08, type +10, handled +24, event +28, code +30, value +38 and held +3C, ControlMap's maps +08 and text entry +140,
// PlayerControls +251, the setting lists +118, a reference's extra data +100.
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

	struct Part
	{
		bool                  on = false;
		std::string_view      what;
		std::string_view      why{};    // when off
		std::span<const Need> needs{};  // beside the core's own (Engine.h)
	};

	inline constexpr std::array PARTS{
		Part{ true, "Joining a server by address (sServerAddress, or the menu)" },
		Part{ true, "Other players' stand-ins, moving" },
		Part{ true, "Notices on the HUD" },
		Part{ true, "The multiplayer menu and its key: join by address, leave, who is here", {}, MENU },
		Part{ true, "Other players' names on their stand-ins", {}, NAME_TAGS },
		Part{ false, "The menu's other pages (hosting, friends, mods, settings)", "they work on parts that are off" },
		Part{ false, "The multiplayer entry in the main and pause menus", "its hooks are not read" },
		Part{ false, "Hosting from the game", "not brought over, run F4MPServer.exe" },
		Part{ false, "Steam invites and Join Game", "never checked with the old game's Steam library" },
		Part{ false, "Pings, compass and map markers", "their addresses are not confirmed" },
		Part{ false, "Voice chat", "it goes over Steam's voice, never checked here" },
		Part{ false, "Stand-ins' gear, faces, weapons, sneaking and power armor", "their addresses are not confirmed" },
		Part{ false, "Combat between players and shared enemies", "not brought over" },
		Part{ false, "Shared loot, quests, settlements, time and weather", "not brought over" },
		Part{ false, "Crash and freeze reports", "not brought over, use Buffout 4" },
	};
}
