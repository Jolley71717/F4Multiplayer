#pragma once

#include <string>

namespace RE
{
	class Actor;
}

// A queued hit reaction never reaches an actor with no AI process (CombatReaction.h says why: a stand-in replaced in a
// fight crashed the game in AIProcess::EnterCombat). This patches the engine (1.11.240, by Address Library ID) and calls
// CombatReaction::Judge.
namespace CombatReactions
{
	// At plugin load: the task queue's call of the victim's reaction goes through a hook of ours, once the call is
	// checked to be 1.11.240's. Where it isn't (another version, another plugin's patch), nothing is hooked, logged.
	// Whether the hook is in.
	bool Install();

	// A friend's blow was taken off a_victim, an NPC our game runs, and a_attacker is what our game has of whoever struck
	// it (their stand-in, or our copy of their NPC; null for none here): the engine's reaction to a hit runs for it, as
	// Actor::DoHitMe runs it after every hit here (CombatReaction::JudgeBlow says when, and why). Main thread.
	void FriendsBlow(RE::Actor* a_victim, RE::Actor* a_attacker);

	// For `net status`: whether the hook is in, how many reactions it skipped, and the friends' blows reacted to and not.
	[[nodiscard]] std::string Describe();
}
