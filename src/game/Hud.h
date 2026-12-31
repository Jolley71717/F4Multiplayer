#pragma once

#include "game/UiHold.h"

// The game's UI, as far as the plugin writes to it: the one guard on every write (UiHold), the loading screen
// watcher behind it, and the HUD's top-left messages. Everything that writes to the UI (the compass markers, our
// menu, map markers, the developer's gfx commands) asks IsSettled first and waits while the answer is no; a test
// on the source sees to it.
namespace Hud
{
	// Watches for loading screens. The game's one loading screen watcher: the frame, the compass and the hang
	// watch go by it too.
	void Install();

	// Whether a loading screen is up, as far as the plugin heard: from its menu's open event to its close
	// event, or at most a few minutes (a close never heard of must not keep everything off for the rest
	// of the run). Any thread.
	[[nodiscard]] bool LoadingScreenUp();

	// A save was loaded (or a new game begun): its own work ran, on the frame's thread, before its hold ends.
	// The engine rebuilds every menu over the next seconds; nothing is written to the UI meanwhile.
	void OnGameLoaded();

	// Whether the UI may be written to right now: no loading screen, save or load under way, and not just after
	// a loading screen or a load (see UiHold). Any thread.
	[[nodiscard]] bool IsSettled();

	// Why it may not be, or UiHold::Hold::kNone. Any thread.
	[[nodiscard]] UiHold::Hold Holding();

	// Shows the next waiting message. Called only from inside the HUD's own update (Compass hooks it),
	// the one place the HUD is written without racing the engine. a_free: no other menu is up that has the HUD
	// rearranged (the notice to be read is left alone then).
	void OnHudAdvance(RE::IMenu* a_hud, bool a_free);

	// The next waiting message alone, on the main thread between frames: the old game's core, which has no hook in the HUD.
	void ShowNext();

	// Queues a notification for the HUD. Any thread. Not logged: many of these name players.
	void Notify(const std::string& a_message);

	// The same, kept up for at least five seconds (NoticeHold.h). Other notices wait behind it: only for one that is rare
	// and must be read. Any thread.
	void NotifyToRead(const std::string& a_message);

	// Notify, for notices that may be withdrawn together: each is given to the HUD when the one before it fades. Any thread.
	void NotifyInTurn(const std::string& a_message);

	// A notice asked for before is not true any more: not shown if it still waits, and ended if it is on the HUD. Any thread.
	void Withdraw(const std::string& a_message);

	[[nodiscard]] std::string Describe();
}
