#pragma once

#include <cstdint>

// The multiplayer menu of our own: a menu of the game's UI (F4MPMenu) with a movie of ours (Interface/F4Multiplayer/MPMenu.swf,
// built from ui/MPMenu by tools/flash/build.sh), opened over the main or pause menu by its Multiplayer entry
// (UiMainMenuEntry) and lined up beside the main menu's list, or by the menu key in the middle of the screen. Its input is its own while it is open: the main menu
// underneath keeps its state. It shows the pages of the F1 menu (Menu), which decides what they are and what they do.
namespace UiPanel
{
	// Who has the pages, and hears what is done to them. UiPages, unless another is set before Register: the core for old
	// Fallout 4 has pages of its own (oldgame/Menu.h), because UiPages reaches into every part of the mod. The first is
	// called from any thread, the others on the main thread.
	struct Host
	{
		void (*press)(std::uint32_t a_serial, std::uint32_t a_row);
		void (*back)();
		void (*key)(bool a_keyboard, std::uint32_t a_code);
		void (*typed)(std::uint32_t a_key, std::uint32_t a_character);
		void (*pasted)();
		void (*opened)();
		void (*noMovie)();    // the movie is missing or won't load
		bool (*powerArmor)();  // our player is in power armor
	};
	void SetHost(const Host& a_host);

	// Once the game's data is loaded (the UI exists by then, and the main menu comes after).
	void Register();

	// Main thread. The main menu's panel box on its 1280x720 stage, which ours is laid out beside and scaled to.
	void Open(float a_left, float a_top, float a_right, float a_bottom);

	// Main thread. In the middle of the screen, with no main menu to line up beside (the menu key). The UI must have settled.
	void OpenCentered();

	// A page to show.
	struct Page
	{
		std::uint32_t            serial = 0;  // what its presses carry
		std::string              body;        // its text
		std::vector<std::string> rows;
		std::vector<std::string> hints;           // what each row does, one per row, "" for nothing to say
		std::vector<bool>        dimmed;          // rows greyed out, one per row (or none)
		bool                     keepRow = false;  // it's the page showing again, so the same row stays chosen
		bool                     framed = false;    // the text always in a frame, as About's and the changelog's are
		bool                     markdown = false;  // the text is markdown (Markdown.as)
		std::vector<std::string> players;          // a list at the right of the rows (Party::PanelPlayers), or a line of text with no tabs
		std::string              header;           // one such player at the top of the page, under the status line's place
		// A dialog over the page showing rather than a page (Dialog.as): the title, the body as its text, the rows, a place to type.
		bool                     dialog = false;
		std::string              title;
		bool                     input = false;
		std::string              inputText;
	};

	// Main thread. It is drawn in the menu's own update.
	void SetPage(Page a_page);

	// Main thread. Only the shown page's status line changes, so its rows are left alone. A page asked for since wins.
	void SetStatus(std::string a_text);

	// Main thread. On: the next key or mouse button goes to UiPages::PanelKey, not to the menu. A gamepad's still work the menu.
	void CaptureKey(bool a_on);

	// Main thread. On: every key goes to UiPages::PanelTyped as what it types, not to the menu, until it's off. The mouse and a gamepad's
	// still work the menu. What's typed may be a password: nothing here logs it.
	void CaptureText(bool a_on);

	// Main thread.
	void Close();

	// Main thread. Esc while open in the middle of the screen, where the game keeps it from the menu: the way back, or
	// cancels a keybind's wait. UiPages::Frame reads the key.
	void EscPressed();

	// In the HUD's own update: what's in its middle is hidden while the panel is up in the middle of the screen, where it would sit on the rows.
	void OnHudAdvance(RE::IMenu* a_hud);

	// Opened in the middle of the screen. Any thread.
	[[nodiscard]] bool Centered();

	// The player's HUD color (Settings > Display), 0xRRGGBB. Main thread.
	[[nodiscard]] std::uint32_t HudColor();

	// In power armor its HUD has a color of its own, and what we draw in the world goes with that HUD.
	inline constexpr std::uint32_t POWER_ARMOR_COLOR = 0xF7D169;

	// Opened and not closed since, by us or by the game. Any thread.
	[[nodiscard]] bool Showing();
}
