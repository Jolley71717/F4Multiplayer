#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// Who moves the player, or takes their controls or screen, among the scripts of a planned story (docs/MOD-QUEST-SHARING.md).
//
// Four Papyrus natives are watched: ObjectReference.MoveTo and Game.FastTravel (+1121790, ID 2252425: it queues the
// player's fast travel), Game.FadeOutGame and InputEnableLayer.DisablePlayerControls. None is latent, so the VM's native
// call (BSScript::Internal::NativeFunctionBase::Call, +21012A0, ID 2314780) takes `true` from the function object's
// MarshallAndDispatch (slot 0x16) as done and the script goes on with what a_ret holds: a call left out is a call that did
// nothing. Each function object is given its own copy of its vtable with that slot wrapped, as Achievements.cpp and
// WorkshopSync.cpp do for theirs; no code is written.
//
// The caller is read off the call's own stack (StackFrame::previousFrame): the frame at its bottom is what the engine
// started. A fragment's script is run unbound, on an object bound to the handle of its scene, line or quest (+10ED9E0, ID 2251346,
// through DispatchUnboundMethodCall +211D060, ID 2315169), so that frame's self says which one it is. Only a fragment of a scene, a line or a quest's stage is told apart; a trigger, a timer, another mod's script,
// or a call whose bottom can't be read is said to be none (StoryRules::RootOf), and is never held against anyone. The
// game's own doors and fast travel, the console and this mod's teleport call no native, so they are never seen here.
namespace StoryNatives
{
	using Clock = std::chrono::steady_clock;

	enum class Call : std::uint8_t
	{
		kMoveTo,
		kFastTravel,
		kFadeOut,
		kDisableControls,
		kCount,
	};

	// A move of our player that a scene's or a line's own script asked for.
	struct Seen
	{
		std::uint32_t source = 0;  // the scene, or the line (TESTopicInfo)
		std::uint32_t quest = 0;   // whose it is, one of the plan's
		bool          line = false;
		bool          known = false;  // the bottom of the stack told: else source is 0, and nobody is moved by it
	};

	// Main thread, in the world, while a plan is on: makes the watch once the script types are linked, and keeps it.
	void Keep();

	// Whether all four are watched now: only then can a caught-up stage's calls be left out.
	bool Watching();

	// From now until a_until, the calls above from the fragments of this stage, and of the planned stages, scenes and lines
	// it sets off here, are left out: they are a friend's stage's, set here long after or far away.
	// a_moves: its moves too; else only what takes the controls or the screen, so no other move of the player's is lost.
	void LeaveOut(std::uint32_t a_quest, std::uint16_t a_stage, Clock::time_point a_until, bool a_moves);

	// Which quests are the plan's, and which of their scenes and lines a rules file keeps the others out of. The calls of
	// others are never left out nor told. A scene or line is asked for its quest as it makes its call, so one the game
	// loaded after the plan was made counts too. Empty: none.
	void SetPlan(std::vector<std::uint32_t> a_quests, std::function<bool(std::uint32_t a_quest, std::uint32_t a_talk)> a_stays);

	// The moves seen since the last call, in order. Main thread.
	std::vector<Seen> Take();

	// Calls left out since the last call, for the log.
	std::uint32_t TakeLeftOut();

	void Clear();
}
