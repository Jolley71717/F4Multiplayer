#pragma once

#include <cstdint>
#include <string>

// The quest classifier (common/QuestClassifier.h) on the player's own load order, in shadow mode: at data load it judges
// every shared quest of the plugins other than the four masters, stage by stage, and logs each verdict with the chain
// that shows it (one "QuestClassifier:" line a stage, QuestClassifierReport.h words them). Nothing is applied: no stage is
// set, skipped, warned of or held by what it says, so players' logs show what each mod quest would get before any of it
// is switched on. With the developer channel on (the test rig) it also judges the masters' shared quests and sums up, in
// one line, how they stand against today's hand rows (StageRules.h).
//
// The facts come from the game, not its files: the quests (type, flags, stages, editor IDs) from TESQuest; the scripts
// bound to each and their properties' forms from the script VM; each script's code from its .pex, read through the
// game's own resource loader as the VM reads it (GameScript's script loader +10DCEB0 opens "Scripts/<name>.pex", a
// namespace's ':' made '\', with BSResource::GetOrCreateStream +16A88D0, which looks the name up under the resource
// tree's read lock, +169E400 / +169E240, so a worker thread reads as the game's own loading threads do: loose files over
// archives, the load order's archives). A stage's fragments are found by the Creation Kit's naming rule
// (Fragment_Stage_NNNN_Item_MM in a script bound to the quest), as questscan's fallback finds them. Not read yet:
// scenes (their fragments and the stages their phases set: a stage that starts one is logged as unknown), alias scripts'
// properties and factions by editor ID (the game keeps few editor IDs: a hostile row only they would name is left out).
namespace QuestClassifierGame
{
	// At kGameDataReady: gathers the facts on the main thread (Post) and judges on a worker thread of its own.
	void OnDataReady();

	// After a game is loaded or started, on the main thread: judges then if data load found no quest's scripts bound.
	void OnGameLoaded();

	// The game is quitting: the worker stops at its next script or stage.
	void Stop();

	// The dev command's text for a quest by its form ID: its block as logged, or why it has none.
	std::string Describe(std::uint32_t a_quest);
}
