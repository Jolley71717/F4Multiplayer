#pragma once

#include <string>

// The pings' marks in the world: an icon where each ping is, by what it means, with how far it is in the pinger's color,
// held at the screen's edge while its spot is out of view (PingRules::Place). A menu of the game's UI (F4MPPingHud) with a
// movie of ours (ui/PingHud), as the push-to-talk HUD is: it doesn't pause the game, take input or show a cursor. On the
// game's own HUD a shape of ours is drawn only where the game redraws (docs/DESIGN.md, Menus).
namespace UiPingHud
{
	// Once the game's data is loaded.
	void Register();

	// Main thread, every frame, after Party's.
	void Frame();

	// For the dev channel. Main thread.
	[[nodiscard]] std::string Describe();
}
