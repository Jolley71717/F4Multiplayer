#pragma once

#include "game/PlacingRules.h"

// The piece a friend holds in workshop mode, shown here as a see-through copy that moves as theirs does (PlacingRules says
// what and where), and what we tell the others of ours. The copy is a model of our own hung in the loaded cell's 3D
// (ModelCopy): no reference and no form, so nothing of it can be saved, and with no collision, so nothing meets it. It comes
// off before a save, a load and the session's end all the same. All on the main thread but DropAll.
namespace PlacingPreview
{
	// What to tell the others of the piece our player holds (none: nothing held, or nothing to show). Each frame in a session.
	[[nodiscard]] std::optional<PlacingRules::Word> Say(const std::optional<PlacingRules::Held>& a_held);

	// A friend's word of theirs (Protocol::Placing).
	void Hear(const Protocol::Placing& a_word);

	void OnPlayerLeft(std::uint32_t a_playerId);

	// Each frame. Nothing is touched while a loading screen is up.
	void Frame();

	// Before a save or a load, which may run on the load's thread (main.cpp's RunBeforeSaveOrLoad): every copy off, and
	// nothing freed there. What still stands is shown again by the next Frame.
	void DropAll();

	// When the session ends and after a load, on the main thread: every copy off and let go, and what was heard and said
	// forgotten.
	void Release();

	// At the game's shutdown: what we hold of the engine's is let go of without being freed, and nothing runs again
	// (MenuBadges::AtExit says why).
	void AtExit();

	// Dev (placing): what is shown, and the counts.
	[[nodiscard]] std::string Describe();
}
