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

	// Each frame: which NPCs here are friends' companions, whom a hit of ours leaves calm (CombatReaction::KeepsCalm). Main thread.
	void Frame(bool a_inSession);

	// A friend's blow was taken off a_victim, an NPC our game runs, and a_attacker is what our game has of whoever struck
	// it (their stand-in, or our copy of their NPC; null for none here): the engine's reaction to a hit runs for it, as
	// Actor::DoHitMe runs it after every hit here (CombatReaction::JudgeBlow says when, and why). Main thread.
	void FriendsBlow(RE::Actor* a_victim, RE::Actor* a_attacker);

	// Whether a_actor runs a dialogue package (+C959B0, ID 2230165: its process's current package is of type 0x1C).
	// Main thread.
	[[nodiscard]] bool InDialogue(RE::Actor* a_actor);

	// a_actor, an NPC our game runs, starts combat with a_target as Papyrus' Actor.StartCombat makes it (+10FBD30, ID
	// 2251663): a_actor not the player, neither dead, both with an AI process, a_actor not in a dialogue; then the task queue's start of combat (+C46B90, ID 2229207) with no preferred target, which on the main
	// thread runs the task at once (+C4D320, ID 2229323, task 0x61: AIProcess::EnterCombat, +D00F80 ID 2231840, unless
	// a_target is a target of its combat group already). Returns whether it was asked. Main thread.
	bool StartCombat(RE::Actor* a_actor, RE::Actor* a_target);

	// For `net status`: whether the hook is in, how many reactions it skipped, and the friends' blows reacted to and not.
	[[nodiscard]] std::string Describe();
}
