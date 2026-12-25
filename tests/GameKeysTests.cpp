#include "Test.h"

#include "game/GameKeys.h"
#include "game/UiSettingsRows.h"

#include <array>

using GameKeys::Control;
using GameKeys::On;

namespace
{
	constexpr std::uint32_t PLAY = 0x00, CONSOLE = 0x06, DEBUG_TEXT = 0x07, WORKSHOP = 0x10, WORKSHOP_MORE = 0x14, PAUSE = 0x15;
	constexpr std::uint32_t F8 = 0x77, F11 = 0x7A, PAGE_UP = 0x21;

	constexpr std::array<Control, 13> GAME{ {
		{ "Forward", PLAY, false, 'W' },
		{ "Activate", PLAY, false, 'E' },
		{ "Sprint", PLAY, false, 0xA0 },
		{ "Unbound", PLAY, false, UiKeyNames::NO_KEY },
		{ "PrimaryAttack", PLAY, true, 0 },
		{ "Melee", PLAY, true, 3 },
		{ "ZoomIn", PLAY, true, 8 },
		{ "PrevPage", PAUSE, false, PAGE_UP },
		{ "Scroll", CONSOLE, false, 'B' },
		{ "ToggleText", DEBUG_TEXT, false, F11 },
		{ "XButton", WORKSHOP, false, 'R' },
		{ "Move", WORKSHOP, true, 2 },
		{ "Build", WORKSHOP_MORE, false, 'B' },
	} };

	std::string_view Name(std::uint32_t a_vk, bool a_inMenus = false)
	{
		const auto control = On(a_vk, GAME, a_inMenus);
		return control ? control->name : std::string_view{};
	}
}

TEST("game keys: a key the game uses in play is known by its control, workshop mode included")
{
	CHECK(Name('E') == "Activate");
	CHECK(Name('R') == "XButton");
	CHECK(Name('B') == "Build");  // not the console's, which comes first in the map
	CHECK(Name(F8).empty());
	CHECK(Name(0).empty());  // a hotkey turned off
	CHECK(On('E', {}, true) == nullptr);
}

TEST("game keys: a mouse button's number in the control map is its Windows key")
{
	CHECK(GameKeys::KeyOf(true, 2) == 0x04);
	CHECK(GameKeys::KeyOf(true, 3) == 0x05);
	CHECK(GameKeys::KeyOf(true, 4) == 0x06);
	for (const std::uint32_t other : { 0u, 1u, 8u, 9u, UiKeyNames::NO_KEY }) {
		CHECK(GameKeys::KeyOf(true, other) == 0);  // the clicks, the wheel, none
	}
	CHECK(GameKeys::KeyOf(false, 3) == 3);  // the keyboard's are the Windows keys themselves
	CHECK(GameKeys::KeyOf(false, F8) == F8);
	CHECK(GameKeys::KeyOf(false, UiKeyNames::NO_KEY) == 0);
	CHECK(GameKeys::KeyOf(false, 0xFFFFFFFF) == 0);

	CHECK(Name(0x05) == "Melee");
	CHECK(Name(0x04) == "Move");
	CHECK(Name(0x06).empty());
	CHECK(Name(3).empty() && Name(8).empty());  // a button's number is no key
	CHECK(Name(UiKeyNames::NO_KEY).empty());    // nor is a control's without one
}

TEST("game keys: Shift is either Shift key, and each of the two only itself")
{
	CHECK(Name(0xA0) == "Sprint");
	CHECK(Name(0x10) == "Sprint");
	CHECK(Name(0xA1).empty());
	CHECK(GameKeys::SameKey(0xA1, 0x10));
	CHECK(!GameKeys::SameKey(0, 0));
}

TEST("game keys: a menu's key counts only for the hotkey read in menus, and the debug views' for none")
{
	CHECK(Name(PAGE_UP).empty());
	CHECK(Name(PAGE_UP, true) == "PrevPage");
	CHECK(Name('B', true) == "Build");  // in play before in menus
	CHECK(Name(F11, true).empty());
	CHECK(GameKeys::WhereOf(0x55) == GameKeys::Where::kPlay);  // one we don't know is not kept quiet

	int inMenus = 0;
	for (const auto& bind : UiSettingsRows::KEYBINDS) {
		inMenus += UiSettingsRows::ReadInMenus(bind) ? 1 : 0;
		CHECK(UiSettingsRows::ReadInMenus(bind) == (std::string_view{ bind.key } == "iKeyVoice"));
	}
	CHECK(inMenus == 1);
}
