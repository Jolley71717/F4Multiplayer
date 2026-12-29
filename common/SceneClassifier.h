#pragma once

#include "QuestClassifier.h"
#include "QuestFacts.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Step 2 of the quest classifier: what each scene and each stage that dialogue sets means for sharing a quest, read from
// the game's own facts of its scenes and dialogue (QuestFacts: a scene's actions, who speaks them, the lines they say,
// the stages they set; src/game/QuestClassifierGame.cpp reads them from memory). Game-free, judged with the classifier's
// walk (QuestClassifier::Classifier::JudgeScene, JudgeLine); in shadow mode only: logged, never applied.
//
// A scene's kind, by what it needs of the player and what it sets (docs/DESIGN.md, "The quest classifier's shadow mode"):
// - talk-advance: the player speaks in it (a player dialogue action: the player picks a line; or an action on an alias
//   forced to the player) and it, or a line it says, sets a stage. Share the stage; don't replay the scene: the friend's
//   copy of it is the talker's conversation (ForeignScene stops it there), the friend at most hears it as a watcher.
// - player-talk: the player speaks in it and it sets no stage. Each player's own: either player may have it (one at a time
//   per NPC, TalkOwner), the friend may watch; nothing of it to share.
// - watched-advance: NPCs alone speak in it and it, or a line of theirs, sets a stage. Share the stage; the scene plays in
//   the game that runs its NPCs and is mirrored to the friend as a watcher, never replayed there.
// - ambient: NPCs alone, and it sets no stage: local only (each game plays it, or the game that runs its NPCs does).
// - unknown: something it runs could not be read or named (a script, a topic, a SetStage with no literal, a walk cut
//   short): never applied.
// What it does to the player as it plays (moves them, turns a faction on them) is said with the kind: a stage's rules
// (kMoves' offer, the hostile hold) cover what such a scene does, through the stage it sets or the one that starts it.
//
// A stage reached by talking: the setters of each stage, a line (TESTopicInfo) or a scene, and how:
// - a player's line: a line the player picks or the NPC's answer to that pick (a player dialogue action's topics, an NPC
//   response action's), or a line of a player-dialogue topic or a greeting said outside any scene (the player pressed E);
// - a talk scene: a scene the player speaks in, as it or a phase begins or ends, a timer of it ends, or an NPC's line in it;
// - an NPC scene: a scene of NPCs alone, likewise;
// - an NPC's line: a line an NPC says on its own outside any scene (a hello, a combat or detection line).
// The stage's kind is its strongest setter's: talk-advance for a player's line or a talk scene ("a player's line sets
// stage N: share the stage, don't replay the scene"), watched-advance for an NPC scene or an NPC's line.
namespace SceneClassifier
{
	using QuestFacts::Form;

	enum class Kind : std::uint8_t
	{
		kTalkAdvance,
		kPlayerTalk,
		kWatchedAdvance,
		kAmbient,
		kUnknown,
	};

	enum class By : std::uint8_t
	{
		kPlayerLine,
		kTalkScene,
		kNpcScene,
		kNpcLine,
	};

	// One way a stage is set by dialogue: the line or scene that sets it, and the scene it is said in (0 none).
	struct Setter
	{
		By   by = By::kNpcLine;
		Form from = 0;
		Form scene = 0;
	};

	struct SceneVerdict
	{
		Form scene = 0;
		Form quest = 0;
		Kind kind = Kind::kUnknown;
		bool playerPicks = false;    // a player dialogue action: the player picks a line
		bool playerSays = false;     // an action on an alias forced to the player (a line the player says unasked)
		bool beginsOnStart = false;  // begins as its quest starts
		std::map<QuestFacts::Speaker, int> speakers;  // the aliases its actions name, by who fills them
		std::vector<std::pair<Form, int>>  sets;      // the stages it or a line it says sets, each once
		std::vector<std::string>           startedBy;  // what starts it: "line <form>", "scene <form>", "its quest's start"
		QuestClassifier::Verdict           effects;   // moves, hostile chain, unknown (QuestClassifier::Talk)
		std::string                        why;      // why it is unknown, "" it isn't
	};

	struct StageVerdict
	{
		Form                quest = 0;
		int                 stage = 0;
		Kind                kind = Kind::kUnknown;  // kTalkAdvance or kWatchedAdvance; kUnknown if a setter is unknown
		std::vector<Setter> setters;
	};

	// Judges every scene of the facts whose actions were read, and every line, once (World::dialogueRead), with a_classifier
	// (whose walk's caches it shares), and keeps what each stage is set by. a_quests: only the scenes of those quests, and
	// the lines of those quests' topics said outside any scene (the lines a scene says are its, whatever their quest); none,
	// all. a_stop: asked before each scene and line; true leaves the rest unjudged (stopped is then true).
	class Reader
	{
	public:
		Reader(const QuestFacts::World& a_world, QuestClassifier::Classifier& a_classifier, const std::set<Form>* a_quests = nullptr,
			const std::function<bool()>& a_stop = {});

		bool stopped = false;

		const SceneVerdict* Scene(Form a_scene) const;
		const std::map<Form, SceneVerdict>& Scenes() const { return _scenes; }

		// a stage dialogue sets, or none
		std::optional<StageVerdict> Stage(Form a_quest, int a_stage) const;
		const std::map<std::pair<Form, int>, std::vector<Setter>>& Setters() const { return _setters; }

		std::size_t lines = 0;          // lines judged
		std::size_t unknownLines = 0;   // of them, unknown
		std::size_t linesInScenes = 0;  // of them, said by a scene's action

	private:
		std::map<Form, SceneVerdict>                        _scenes;
		std::map<std::pair<Form, int>, std::vector<Setter>> _setters;
	};

	std::string_view KindName(Kind a_kind);  // talk-advance, player-talk, watched-advance, ambient, unknown
	std::string_view Advice(Kind a_kind);    // what sharing would do with it, in a few words
	std::string_view SetterName(By a_by);    // a player's line, a talk scene, an NPC scene, an NPC's line

	// "<kind>: <advice>; the player picks lines; speakers: unique 2, player 1; sets 20, 30; started by line 0001ABCD;
	// moves (...)"
	std::string Words(const SceneVerdict& a_verdict);
	// "<kind> (a player's line 0001ABCD in the scene 00012345, ...): <advice>"
	std::string Words(const StageVerdict& a_verdict);
}
