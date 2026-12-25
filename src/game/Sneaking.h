#pragma once

#include "Protocol.h"

#include <cstdint>
#include <string>
#include <vector>

// Sneaking as two (docs/DESIGN.md, "Sneaking as two"; the rules are SneakRules.h): every enemy notices each player by that
// player's own sneaking, whichever game runs the enemy, and a sneak attack counts for the player the real enemy has not
// noticed. Main thread only; the hooks run on the engine's threads and read ready tables.
namespace Sneaking
{
	void Install();

	// Welcomed: our player's numbers are said anew. The session ended: all of it is forgotten.
	void Started();
	void Reset();
	void OnPlayerLeft(std::uint32_t a_id);

	void Apply(const Protocol::Sneak& a_msg);
	void Frame();

	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// For the dev channel's `sneaking`: our numbers and the friends', the counts, and with a reference what that NPC has noticed.
	[[nodiscard]] std::string Describe(std::uint32_t a_ref = 0);
}
