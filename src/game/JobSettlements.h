#pragma once

#include "Protocol.h"
#include "game/RadiantRules.h"

#include <cstdint>

// A settlement won by a friend's Minutemen job, handed to our player where our game doesn't hold the friend's run
// (JobSettlementRules.h says when). It is made theirs as the job itself does it, in their own save, and stays so after the
// session. Only while the host's rules share jobs and settlements. Main thread only.
namespace JobSettlements
{
	// A friend's run of a radiant quest started, or is told again.
	void OnStart(const Protocol::RadiantStart& a_start);

	// A stage of a run. a_sharedHere: our game holds that run, so its own quest does the stage.
	void OnStage(const Protocol::RadiantStage& a_stage, bool a_sharedHere);

	// The run's owner's quest is over.
	void OnOver(std::uint32_t a_quest, const RadiantRules::Run& a_run);

	// Each frame, in a session (a_inSession: welcomed) or out of one.
	void Frame(bool a_inSession);

	// A save was loaded, or a new game begun. What was won in the session is handed over in that world too, where it isn't the
	// player's there.
	void OnGameLoaded();

	void OnSessionEnded();
}
