#pragma once

#include "game/HandOver.h"
#include "game/StageMoves.h"
#include "game/StoryRules.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Who moves the player, or takes their controls or screen, among the scripts of a planned story (docs/MOD-QUEST-SHARING.md).
//
// The Papyrus natives of PlayerCalls::CALLS are watched. The VM's native call (BSScript::Internal::NativeFunctionBase::Call,
// +21012A0, ID 2314780) takes `true` from the function object's MarshallAndDispatch (slot 0x16) as done, and the script goes
// on with what a_ret holds: a call left out is a call that did nothing. Not so for a latent one (ObjectReference.MoveTo,
// its isLatent flag set): the VM has put its stack to sleep before the call (+2124200, ID 2315229), and
// `true` there says that the wake will come. Left out, it is woken at once with ReturnFromLatent, from inside the call, as
// MoveTo itself does when it can't move (+1158DC0, ID 2253492). Each function object is given its own copy of its vtable with that slot wrapped, as Achievements.cpp and
// WorkshopSync.cpp do for theirs; no code is written.
//
// Quest.Start and Quest.SetCurrentStageID are watched for a planned quest whose picks are handed over (StoryHandOver). Both are
// latent, and each wakes the script with what it returns, at once or once the quest has started. So a start held here is a
// script that sleeps until LetGo makes the call or answers it.
//
// A call of Quest.SetCurrentStageID for a stage that makes a story choice waits for the server's word (ChoiceAsk.h).
//
// Quest.Start and Quest.SetCurrentStageID are watched too, for what a script kept off our player starts or sets of another
// quest is kept off them as well (StoryRuns::Book::Sets).
//
// The caller is read off the call's own stack (StackFrame::previousFrame): the frame at its bottom is what the engine
// started. A fragment's script is run unbound, on an object bound to the handle of its scene, line or quest (+10ED9E0, ID 2251346,
// through DispatchUnboundMethodCall +211D060, ID 2315169), so that frame's self says which one it is. Only a fragment of a scene, a line or a quest's stage is told apart; a trigger, a timer, another mod's script,
// or a call whose bottom can't be read is said to be none (StoryRules::RootOf), and is never held against anyone. The
// game's own doors and fast travel, the console and this mod's teleport call no native, so they are never seen here.
namespace StoryNatives
{
	using Clock = std::chrono::steady_clock;

	// A move of our player that a scene's or a line's own script asked for.
	struct Seen
	{
		std::uint32_t source = 0;  // the scene, or the line (TESTopicInfo)
		std::uint32_t quest = 0;   // whose it is, one of the plan's
		bool          line = false;
		bool          known = false;  // the bottom of the stack told: else source is 0, and nobody is moved by it
		bool          sessions = false;  // its scene was the session's as it called (SetSessionScene)
		// Where the player stood and when, read before the call ran. No frame of ours runs while the place it takes them to
		// loads, so by the time Take is asked they can stand there already.
		StoryRules::Own::Place from;
		Clock::time_point      at{};
	};

	using Held = HandOver::Held;  // the script sleeps until LetGo

	// The quests whose start is held: always (true), or only when a friend's stage makes it (false).
	void SetGate(std::map<std::uint32_t, bool> a_gate);

	// The stages of these quests that only the host's game sets and runs (StoryRuns::HostsStages): a script's own call for one is
	// left out here. Asked at every such call, so only while Watching.
	// They stay while the link is down and the plan told again is checked (a_checking), until the session is left or told otherwise.
	void SetHostsStages(std::span<const Protocol::StoryQuest> a_quests, bool a_otherHosts, bool a_checking = false);

	// A friend's stage is being set here: what its fragment starts, and soon after what no fragment can be named for.
	void FriendStage(std::uint32_t a_quest, std::uint16_t a_stage);

	[[nodiscard]] std::vector<Held> TakeHeld();

	// Makes the call now, as the script would have (a_call), or answers it without: true for a stage, false for a start.
	void LetGo(const Held& a_held, bool a_call);

	// The quest's stage whose script makes this call, by the bottom of its stack; none when something else does. Inside a call only.
	struct Stage
	{
		std::uint32_t quest = 0;
		std::uint16_t stage = 0;
	};
	std::optional<Stage> StageCalling(const RE::BSScript::StackFrame& a_frame);

	// The script and function at the bottom of the call's stack ("MS09Script.OnTimerGameTime"), or nothing. Inside a call only.
	std::string ScriptCalling(const RE::BSScript::StackFrame& a_frame);

	// The form a script object stands for, or 0.
	std::uint32_t FormOf(const RE::BSScript::Variable& a_var);

	// A script type's native member function, once the type is linked, or null.
	RE::BSScript::IFunction* FindNative(std::string_view a_type, std::string_view a_name);

	// Where the player stands.
	StoryRules::Own::Place PlaceOf(const RE::PlayerCharacter* a_player);

	// The scene a friend's stage started here (QuestSync::SessionScene), each frame.
	void SetSessionScene(std::uint32_t a_scene);

	// Main thread, in the world, while a plan is on or a script left behind still runs (Active): makes the watch once the script
	// types are linked, and keeps it.
	void Keep();
	bool Active();  // a friend's stage's script, set here or come with the save, still runs or may

	// The same natives watched for the calls of Quest.SetCurrentStageID alone (ChoiceAsk.h), with no plan: the game's events of a
	// stage's script are not heard for it, so Watching stays what it was. False: that call isn't watched now.
	bool KeepStages();

	// Whether the first four (PlayerCalls::NEEDED) are watched now, and the game's two events of a stage's script heard: only
	// then can a caught-up stage's calls be left out.
	bool Watching();

	// A friend's stage of the plan is about to be set here (StoryRuns::Book::Set). a_stays: it was done long ago or far away,
	// so the calls above are left out of its script for as long as that runs, and of what it sets off.
	void SetHere(const RE::TESQuest* a_quest, std::uint16_t a_stage, bool a_stays, bool a_moves, Clock::duration a_for);

	// The script of this stage runs here now, by the game's own word.
	bool Running(std::uint32_t a_quest, std::uint16_t a_stage);

	// Each poll in the world: the scenes the stages began, and the controls a friend's stage took and nothing gave back
	// (StoryRuns::Bound). a_played: play since the last. a_waits: whether stages of a quest wait to be set here. True: the
	// controls were given back now.
	bool Poll(Clock::duration a_played, const std::function<bool(std::uint32_t)>& a_waits);

	// The player leaves a scene that stands still (SceneHang.h): the controls its own scripts took are given back. True: there were
	// some.
	bool GiveBackOf(std::uint32_t a_quest, std::uint32_t a_scene);

	// The co-save's record: the stages whose scripts a save keeps running with their calls left out. A load brings its own.
	std::vector<std::uint8_t> SaveRecord();
	void                      LoadRecord(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve);
	void                      RevertRecord();

	// Which quests are the plan's, and which of their scenes and lines a rules file keeps the others out of. The calls of
	// others are never left out nor told. A scene or line is asked for its quest as it makes its call, so one the game
	// loaded after the plan was made counts too. Empty: none.
	// a_moves: whether the plan has a stage as one that moves the players.
	void SetPlan(std::vector<std::uint32_t> a_quests, std::function<bool(std::uint32_t a_quest, std::uint32_t a_talk)> a_stays, std::function<bool(std::uint32_t a_quest, std::uint16_t a_stage)> a_moves);

	// Our own stages that move, for the friends who wait with them (StageMoves::Doer). As one is reported: true, its script goes
	// on and hasn't moved us yet. Each poll: a_played, play since the last; a_at, where we stand, none while a place loads.
	bool                                ReportsMove(std::uint32_t a_quest, std::uint16_t a_stage, Clock::duration a_waits);
	std::vector<StageMoves::Doer::Told> PollMoves(Clock::duration a_played, bool a_dead, std::optional<StoryRules::Own::Place> a_at);
	std::vector<StageMoves::Doer::Told> LoadedMoves();  // a save was loaded

	// The moves seen since the last call, in order. Main thread.
	std::vector<Seen> Take();

	// Calls left out since the last call, for the log.
	std::uint32_t TakeLeftOut();

	// The plan is gone, or the link. What scripts still run here with their calls left out stay so, and our own stages that the
	// others wait with go on being watched (PollMoves).
	void Clear();
}
