#pragma once

#include "game/QuestTally.h"

#include <cstdint>

// The game's side of a count the session shares (QuestTally.h): what our player did to each of a quest's people is read
// from its script's variables and said to the others, and the friends' fates are written there. Main thread only.
namespace QuestTallies
{
	// A mark from the session, live or caught up. a_from: whose, 0 when it isn't said.
	void OnMark(const QuestTally::Meaning& a_mark, std::uint32_t a_from);

	// Every frame.
	void Frame(bool a_inSession, bool a_hosting);

	// Another world, or another session: what was known goes, and the session tells its marks again.
	void Reset();
}
