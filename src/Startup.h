#pragma once

#include "StartupCheck.h"

// The plugin's checks of the player's setup at F4SE's query and load (StartupCheck.h says what and why). Each one
// that fails turns the mod off for this launch before it touches the game: F4SE is told the plugin won't load, a
// box says what is wrong in the player's language, and the log says it in English.
namespace Startup
{
	// At F4SE's load, before anything else: a game other than the one the mod is built for is told so, in a log of
	// our own and a box, and the load must return false. Never touches
	// the game or the Address Library. F4SE's query (F4SEPlugin_Query, which an old-gen F4SE calls before the load
	// and refuses a plugin without) does the same.
	[[nodiscard]] bool GameAllowed(const F4SE::QueryInterface* a_f4se);

	// Right after F4SE::Init opened the log: the game, F4SE, the Address Library file and Steam, as the log's first
	// lines (StartupCheck::Lines). Returns them for Allowed.
	[[nodiscard]] StartupCheck::Facts LogFacts(const F4SE::QueryInterface* a_f4se);

	// The same for the experimental core on old Fallout 4 (oldgame/OldGame.h), which has no box: the game, F4SE and the
	// Address Library's file for that game, logged. False when the file is missing or damaged; otherwise it is read.
	[[nodiscard]] bool OldGameReady(const F4SE::QueryInterface* a_f4se);

	// After Text::Load (the box is in the player's language), before anything is installed: with a problem in the
	// facts, the box is shown and false returned (the load returns false); otherwise the Address Library is opened
	// now, so whatever CommonLib still finds wrong with it comes right after the lines that name the file.
	// On an experimental game version the game's own code is checked too (EngineCheck.h), with a box when it won't do.
	[[nodiscard]] bool Allowed(const StartupCheck::Facts& a_facts);

	// The running game's version.
	[[nodiscard]] StartupCheck::Version GetGameVersion();

	// On an experimental game version: how many of the hooks' places were found so far, in one log line.
	void LogSites();

	// On an experimental game version: one notice in the game that says so, the first time a save is in play in this launch.
	void TellExperimental();
}
