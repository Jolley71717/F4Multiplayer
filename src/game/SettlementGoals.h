#pragma once

#include "game/GoalCounts.h"

#include <cstdint>
#include <string>

// How far along a settlement's goals are (beds, food, water, defense), the same for every player of the session
// (GoalCounts.h says how, and what each game's own script does with them). The goals are those of the quests running here,
// read from their own scripts (WorkshopParentScript's WorkshopObjective structs), so another mod's quest that counts with the
// game's script is one too.
namespace SettlementGoals
{
	// Every plugin is loaded and no save is: the plugins' own values of every global, which tell a target set by the plugin
	// from one worked out in play.
	void OnDataReady();

	// Once a frame, in a session (a_inSession: welcomed) or out of one. Main thread.
	void Frame(bool a_inSession);

	// The jobs open at that workbench whose target this game worked out itself, with the percent it shows of each, as of the
	// last look: what the host's game tells its friends (WorkshopSync). None out of a session. Main thread.
	[[nodiscard]] GoalCounts::Jobs JobsAt(std::uint32_t a_bench);

	// Before a save or a load: every percent of ours has the game's own back, so no save holds one. The next look after a save
	// puts them on again.
	void BeforeSaveOrLoad();

	// The session ended: the same, for good.
	void OnSessionEnded();

	// A save was loaded, or a new game begun.
	void OnGameLoaded();

	// Dev: each goal of the quests running here, a line each.
	[[nodiscard]] std::string Describe();
}
