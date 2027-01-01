#pragma once

#include "Protocol.h"

#include <string>

// Tells the session the goals and the end of our player's raids, and shows our player those of the others' (RaidNews.h has the rules,
// docs/DESIGN.md "A raid's goals and its end"). Nothing of a raid is started, set or kept in a friend's game: notices only. Main thread.
namespace RaidGoalNotices
{
	// Another player's raid, as the server tells it.
	void OnNews(const Protocol::RaidGoals& a_news);

	// Looks at our player's raids and shows what is due. In a session, after WorldSync told of the raids themselves.
	void Frame();

	// Another world is loaded.
	void OnGameLoaded();
	// Out of the session, or in another.
	void Reset();

	[[nodiscard]] std::string Describe();
}
