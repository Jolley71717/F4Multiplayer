#pragma once

// The EXPERIMENTAL core for old Fallout 4, 1.10.163 (OldGameRules.h, docs/OLDGEN.md). Off unless the ini says
// bExperimentalOldGame = true, and never run on any other game.
namespace OldGame
{
	// The game is 1.10.163 and the ini turns the experiment on. Reads the ini only on that game. Never throws.
	[[nodiscard]] bool Wanted(const F4SE::QueryInterface* a_f4se);

	// The plugin's whole load on the old game, in place of main.cpp's.
	bool Load(const F4SE::LoadInterface* a_f4se);
}
