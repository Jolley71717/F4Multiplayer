#pragma once

// A Multiplayer entry in the game's main menu, after Load, and in the pause menu (the same movie, MainMenu.swf, in
// PauseMode). Pressing it opens our multiplayer menu (MPMenu) beside the main list. The entry is
// put into the menu's own list from inside the menu's update, as the compass markers are put into the HUD's, and the
// game's MainMenu.swf is left as it is: a mod that replaces it and keeps a Load entry gets ours too.
namespace UiMainMenuEntry
{
	// At plugin load: hooks the main and pause menus' updates and destructors (their classes' vtables, by the address
	// library).
	void Install();

	// Whether a_menu is the main or pause menu that exists now: the one whose update last ran, not yet destroyed. Asks no
	// menu of the UI, so takes no reference to one. Any thread.
	[[nodiscard]] bool StillThere(const RE::IMenu* a_menu);

	// Whether either menu's update has run through the hook: until one has (another plugin's AdvanceMovie hook that does
	// not chain to ours), StillThere knows nothing. Any thread.
	[[nodiscard]] bool UpdatesSeen();

	// Whether the main menu exists now, by its own update. OpenMenus::MainMenuOpen misses the one the game starts with, which opens
	// before we watch the menus. Any thread.
	[[nodiscard]] bool MainMenuThere();

	// The mouse beside the open multiplayer menu, on the stage both movies share. Any thread. It reaches the main list in that
	// menu's own update: a row under it is chosen, as a row of the game's own column is; a click on another row closes the
	// multiplayer menu and presses that row.
	void PanelMouse(float a_x, float a_y, bool a_click);

	// Main thread: opens the multiplayer menu beside the main panel, or where it usually is if no menu has been seen.
	void OpenPanel();
}
