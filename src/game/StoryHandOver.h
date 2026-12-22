#pragma once

#include "Protocol.h"
#include "StoryWire.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// The picks of the planned quests that run once, handed over (docs/MOD-QUEST-SHARING.md, "Picks a quest makes as it
// starts"; HandOver.h has the rules). This part has the game's: the scripts' starts held (StoryNatives), the quests' fills
// read and forced (RadiantSync), a friend's stages of a quest that waits kept in order. StoryShare calls it. Main thread only.
namespace StoryHandOver
{
	using Clock = std::chrono::steady_clock;

	void SetUs(std::uint32_t a_player);

	// The planned quests shared here now.
	void SetQuests(const std::vector<Protocol::StoryQuest>& a_shared);

	void OnPicks(const Protocol::StoryPicks& a_picks);
	void OnPlayerLeft(std::uint32_t a_player);

	// A friend's stage of a quest that doesn't run here yet and starts with everybody's picks: kept until it does.
	[[nodiscard]] bool Keeps(const Protocol::QuestStage& a_stage, bool a_live);

	// a_differs(quest): its picks here aren't everybody's, so it can't be shared here.
	void Frame(Clock::time_point a_now, std::vector<std::vector<std::uint8_t>>& a_outgoing, const std::function<void(std::uint32_t)>& a_differs);

	void Loaded();      // a save was loaded
	void BeforeSave();  // no save may hold a script that waits for us
	void Clear();       // the plan is gone: what is held goes on by itself

	[[nodiscard]] std::string Describe();
}
