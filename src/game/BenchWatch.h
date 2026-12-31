#pragma once

#include <cstdint>
#include <string>

// Our player's E at a crafting bench, watched until its menu opens, and what ended the way in when none did (BenchEnter.h,
// GitHub #816). Logs one line per E at a bench: the menu's time, or why there was none. Changes nothing in the game.
namespace BenchWatch
{
	// Our player activated a reference (WorldSync's TESActivateEvent sink, on the thread that activated it, before the
	// reference's own Activate runs).
	void OnPlayerActivated(RE::TESObjectREFR* a_ref);

	// Each frame, on the main thread.
	void Frame();

	// Whether our player is at a crafting bench: on the way in from an E, or in one (BenchEnter::AtBench). A crafting menu
	// then is theirs. Main thread.
	[[nodiscard]] bool AtBench();

	// The counts and the last way in, for the dev channel's `benchwatch`.
	[[nodiscard]] std::string Describe();
}
