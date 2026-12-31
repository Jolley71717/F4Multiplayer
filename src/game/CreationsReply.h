#pragma once

// The main menu's Creations entry asks Bethesda.net whether its servers are up before it opens the Creations menu, and
// the answer comes back to a callback that holds the menu (StartMenuBase) by a bare pointer. If the menu is gone by the
// time the answer comes, the game calls a virtual of a freed object and crashes. That happens when a save that names a
// missing plugin is loaded from the main menu while signed in to Bethesda.net: the game's box offers to search
// Creations for it (which enters the Creations state and sends the question), and a load right after closes the main
// menu. A vanilla race, seen with the plugin loaded; the plugin only lets an answer for a menu that is gone go
// unanswered.
namespace CreationsReply
{
	// At plugin load: the answer's callback (a std::function's call slot, by the address library) checks its menu first.
	void Install();
}
