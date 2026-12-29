#pragma once

#include "game/CopyCleanupRules.h"

#include <cstdint>
#include <string>

// The engine side of CopyCleanupRules: a copy of another game's workshop piece runs its bookkeeping script's
// HandleDeletion before it is deleted, so the furniture markers and the damage helper its scripts placed go with it.
// Main thread.
namespace CopyCleanup
{
	// Queues the copy's cleanup if it has one, then runs a_delete (the deletion), whatever became of the cleanup.
	template <class Delete>
	CopyCleanupRules::Outcome Remove(RE::TESObjectREFR& a_copy, Delete&& a_delete);

	// The engine CopyCleanupRules::Remove asks.
	struct Engine
	{
		// Whether the copy's base carries the bookkeeping script, or a script extending it (BaseScripts).
		bool Looked(RE::TESObjectREFR& a_copy);
		// Queues HandleDeletion on the copy's bound bookkeeping script: 1 queued, 0 none bound, -1 the VM refused it.
		int  Call(RE::TESObjectREFR& a_copy);
	};

	// Counted for the workshop's status line.
	void Count(CopyCleanupRules::Outcome a_outcome);

	// "called=N unbound=N failed=N": the cleanups queued, the copies with the script in their data but none bound (made
	// with their scripts not started), and the calls the VM refused, this run.
	[[nodiscard]] std::string Status();

	template <class Delete>
	CopyCleanupRules::Outcome Remove(RE::TESObjectREFR& a_copy, Delete&& a_delete)
	{
		Engine     engine;
		const auto outcome = CopyCleanupRules::Remove(engine, a_copy, std::forward<Delete>(a_delete));
		Count(outcome);
		return outcome;
	}
}
