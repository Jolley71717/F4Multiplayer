#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The multiplayer menu on old Fallout 4: the mod's ordinary panel (game/UiPanel.cpp, the F4MPMenu movie), with pages of
// its own. The ordinary pages (game/UiPages.cpp) reach into every part of the mod, and those parts do not run there yet.
// It is a part: off, with a reason in the log, unless every address it needs is there (oldgame/Parts.h). Without it the
// core goes on as before, joining the address in the ini.
namespace OldGame::Menu
{
	// The session as the pages show it.
	struct Facts
	{
		std::string              status;
		bool                     active = false;   // in a session, or trying to get into one
		bool                     canHost = false;  // Steam is there for it
		bool                     hosting = false;
		bool                     canInvite = false;  // our lobby is open
		std::vector<std::string> players;
	};

	// What the pages ask of the core (OldGame.cpp). Called on the main thread, inside a frame.
	struct Core
	{
		Facts (*now)() = nullptr;
		void (*join)(std::string a_address) = nullptr;
		void (*leave)() = nullptr;
		void (*host)() = nullptr;  // tells the player itself when it can't
		void (*stopHosting)() = nullptr;
		void (*invite)() = nullptr;
	};

	// Once the game's data is loaded: tells the game's UI of the menu, and watches its loading screens. Only with the part on.
	void Install(const Core& a_core);

	// Main thread, between frames, with no save or load under way. The menu key, Esc, a press on the page, and the page itself.
	void Frame(bool a_inWorld);
}
