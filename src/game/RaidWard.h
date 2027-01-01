#pragma once

#include "Protocol.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

// Keeps our game's own settlers alive through somebody else's raid on their settlement (RaidGuard.h has the rules, docs/DESIGN.md "A
// raid's dead"): shielded while the raid goes on, hidden when they died in the raider's world, and as they were before a save, a load
// or the session's end. Main thread.
namespace RaidWard
{
	// The raids underway, as the server tells them (Protocol::SettlementRunners::raids).
	void OnRaids(const std::vector<Protocol::SettlementRaid>& a_raids);

	// The session has it dead, in whose raids (none: an ordinary death). False: our copy must not be killed for it.
	[[nodiscard]] bool Died(std::uint32_t a_refId, const std::vector<std::uint32_t>& a_raiders);

	// Which game runs an NPC now: one a game runs is dead in nobody's raid any more.
	void OnOwners(const std::vector<Protocol::ActorOwner>& a_owners);

	// Whether somebody else's raid has it, and none of ours: no kill of the session's lands on it, and our game doesn't offer to run it.
	[[nodiscard]] bool Spares(std::uint32_t a_refId);
	// Whether a raid of our own player's, underway, has it: our game keeps running it.
	[[nodiscard]] bool Ours(std::uint32_t a_refId);
	// Whether it died in somebody else's raid: hidden here.
	[[nodiscard]] bool Hides(std::uint32_t a_refId);

	// Spares, asked by what would kill it now: said once in the log.
	[[nodiscard]] bool Refuses(std::uint32_t a_refId);

	// Shields and hides those loaded that need it, and gives back the others.
	void Frame();

	// All of them as they were: no save holds anything of ours. They are shielded and hidden again after it.
	void BeforeSaveOrLoad();
	// Another world is loaded: what we held was in the one before.
	void OnGameLoaded();
	// Out of the session.
	void Reset();

	[[nodiscard]] std::string Describe();
}
