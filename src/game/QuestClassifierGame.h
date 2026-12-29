#pragma once

#include "StoryPlanner.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

// The quest classifier (common/QuestClassifier.h) on the player's own load order, in shadow mode, when the ini asks for it
// (bQuestClassifierShadow, off by default; the menu's [beta] Quest classifier row sets it, and it is read at each game
// loaded until it has run once): at the first game loaded with it on it judges every shared quest of the plugins other
// than the four masters, stage by stage, and logs each verdict with the chain that shows it (one "QuestClassifier:" line a
// stage, QuestClassifierReport.h words them, at most 5,000 of them). Nothing is applied: no stage is set, skipped, warned
// of or held by what it says. With the developer channel on (the test rig) it also judges the masters' shared quests and
// sums up, in one line, how they stand against today's hand rows (StageRules.h), and keeps each quest's lines for the dev
// command questverdicts; with it off, the lines go to the log only.
//
// Why at a game loaded, not at data load: the engine binds a form's scripts from a queue (+10B8B30, ID 2250480, which
// GameScript::ObjectBindPolicy fills while it defers binding), and empties that queue as a new game or a loaded one
// completes (+C37720, ID 2228951, before DoBeforeNewOrLoadCompletedEvent) or as a load ends (EndSaveLoad +10B8E30); at
// data load few quests or none have theirs. Facts read before any quest had a script bound make every verdict unknown
// (QuestFacts::World::scriptsBound).
//
// The facts come from the game, not its files: the quests (type, flags, stages, editor IDs) from TESQuest; the scripts
// bound to each and their properties' forms from the script VM, on the main thread, under the VM's own lock of the bound
// scripts (ForEachBoundObject +211A4A0, ID 2315152) and copied as the VM copies a script's variable (GetVariableValue
// +211BDC0, ID 2315160); each script's code from its .pex, read through the game's own resource loader as the VM reads it
// (GameScript's script loader +10DCEB0 opens "Scripts/<name>.pex", a namespace's ':' made '\', with
// BSResource::GetOrCreateStream +16A88D0, which looks the name up under the resource tree's read lock, +169E400 /
// +169E240, so a worker thread reads as the game's own loading threads do: loose files over archives, the load order's
// archives). A stage's fragments come from the game's own table of them, the one its fragment events run from (the VM's
// FragmentSystem, GameVM +368: the script and function of each stage and item), and the fragment script's properties from
// the same system's entry for the quest: that script is run unbound, never one of the scripts bound to the quest
// (QuestClassifierGame.cpp says where the game does it). The scenes, their actions and speakers, and every topic's lines
// come from the forms with the stages the game's own getters give, and their fragments from the same system's scene and
// topic info tables (GatherDialogue); SceneClassifier judges them (docs/DESIGN.md, "Conversations"). Not read yet: alias
// scripts' properties and factions by editor ID (the game keeps few editor IDs: a hostile row only they would name is
// left out).
//
// Bounded: 8,000 scripts, 8 MB a file, 256 MB of facts held, 2 minutes in all (reading included); past any of them a
// script is as one that could not be read, and a verdict that needs it is unknown.
namespace QuestClassifierGame
{
	// At kGameDataReady: with the switch on, logs how many quests have scripts bound yet (on the main thread, Post).
	void OnDataReady();

	// After a game is loaded or started: the first time, with the switch on, gathers the facts on the main thread (Post)
	// and judges on a worker thread of its own.
	void OnGameLoaded();

	// The dev command questverdicts run: judges now, and again if it has (a session joined by the console's coc from the main
	// menu loads no game, so OnGameLoaded never comes). Says what it did, or why not.
	std::string Run();

	// For the sharing of quest mods' stories (StoryShare.h), whatever the shadow mode's switch: reads the quests on the main
	// thread, and on a worker the co-op rules files and the scripts, judges the stories, and makes the host's plan. a_done is
	// called on the main thread, or a_failed is. False: not started (a save is loading, or it is at work already); ask again.
	bool MakePlan(std::function<void(StoryPlanner::Plan)> a_done, std::function<void()> a_failed);

	// Each frame: the main thread's part of a plan being made, a couple of milliseconds of it.
	void Frame();

	// The fingerprints of these quests in this game's files (StoryPlanner::Hash): each quest's plugin, record and scripts.
	bool Fingerprints(const std::vector<std::uint32_t>& a_quests, std::function<void(std::map<std::uint32_t, std::uint64_t>)> a_done,
		std::function<void()> a_failed);

	// The game is quitting, on the main thread: the worker stops at its next script or stage, and is waited for (a few
	// seconds at most) so that no read of it is left inside the game's resource loader.
	void Stop();

	// The dev command's text for a quest by its form ID: its block as logged, or why it has none.
	std::string Describe(std::uint32_t a_quest);
}
