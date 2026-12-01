#pragma once

#include <cstdint>
#include <string>

// What the engine drops out of a dying NPC's body goes back into the body, in every game of a session (the rules and why:
// src/game/DeathDropRules.h; GitHub #720).
namespace DeathDrops
{
	// At start: our death sink (its own: WorldSync's leaves a friend's copies out, and their drops are the same problem).
	void Install();

	// Every frame. a_session: welcomed in a session and in the game. Out of one, nothing is done and the deaths heard are let
	// go (a game on its own keeps the engine's drops). Main thread.
	void Frame(bool a_session);

	// The session ended: nothing more is watched.
	void Reset();

	// For `net status`: deathDrops=<drops put back> deathDropsFailed=<drops still lying after every pickup asked>
	// deathDropsHeld=<bodies whose put-back waited for our player's loot menu on them> deathDropsAsh=<bodies turned to ash,
	// their drops left> deathDropsTrimmed=<items a put-back brought in past its drop (a gun's rounds), taken back out>
	// deathDropsWatched=<bodies watched now>.
	[[nodiscard]] std::string Describe();

	// For the dev channel (`deathdrops <ref>`): the entries of that actor's dropped-item list, each with its base, whether it
	// lies loose, how far from the body and what the rules say of it. Main thread.
	[[nodiscard]] std::string DescribeBody(std::uint32_t a_refId);
}
