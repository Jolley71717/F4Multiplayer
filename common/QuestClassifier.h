#pragma once

#include "QuestFacts.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What a quest stage's script does that a session must know before it sets a friend's stage here, read from the quest's
// own data (QuestFacts) the way tools/questscan.cs reads it: the C++ twin of questscan's walk, for the quests of plugins
// that have no hand-made rows in src/game/StageRules.h (the four masters keep theirs; a hand row always wins, and a
// derived verdict never applies to a master's quest). Step 1 of the quest classifier (the design's work plan): game-free,
// checked against questscan's verdicts and today's hand rows (tests/QuestClassifierTests.cpp); the game runs it in shadow
// mode, logging its verdicts and applying none (src/game/QuestClassifierGame.h).
//
// A stage is walked as questscan's MoveScan.Walk does: its fragment's code (the instructions a call can reach, a branch
// on a parameter decided by the literal it is called with), the script functions it calls (its quest's own script
// through kmyQuest or self, its parent's, any script a property or local is typed with, with the literals it passes), the
// stages of its own quest and of any other it sets or starts (by the property's name; a started quest's start-up stages
// too) and, for the player's moves, the scenes it starts (their fragments and the stages their phases set); each as deep
// as it goes until a cycle. The first way found is kept as a chain ("MQ203 10 -> mq203script.StartQuest ->
// MQ203Script.StartQuest: FadeOutGame"), worded as questscan words it. The walk keeps what it found as it goes, so a
// chain can depend on the order stages are asked about; ask in questscan's order for its exact chains.
namespace QuestClassifier
{
	using QuestFacts::Form;

	// How a stage turns a faction on the player (StageRules::HostileCall's values).
	enum class HostileCall : std::uint8_t
	{
		kSetEnemy,        // Faction.SetEnemy with the player's faction, neither side made neutral
		kSetPlayerEnemy,  // Faction.SetPlayerEnemy()
		kAddToFaction,    // someone put into a PlayerEnemy faction
	};

	// How a hostile row's faction was found: the first way's, by the property in the VMAD of the quest whose script makes
	// the call, by its editor ID, or as the one faction the calling fragment passes to the function that makes it; or a
	// further faction the stage turns, as surely as the first ("with-first": every run of a function that makes the
	// first's call makes it too) or on every run of the stage ("as-well").
	enum class HostileHow : std::uint8_t
	{
		kProperty,
		kEditorId,
		kArgument,
		kWithFirst,
		kAsWell,
	};

	struct HostileRow
	{
		Form        faction = 0;
		HostileCall call = HostileCall::kSetEnemy;
		HostileHow  how = HostileHow::kProperty;
		bool        sure = false;  // every run of the stage makes the call; false: it may (a branch, a scene, a line)
	};

	// What a stage's own script does to an objective of its quest, whatever happens as it runs.
	struct ObjectiveSet
	{
		int  objective = 0;
		bool done = false;  // else shown

		bool operator==(const ObjectiveSet&) const = default;
	};

	struct Verdict
	{
		std::optional<std::string> moves;         // how it moves the player (a MoveTo on them, a fade out, their controls taken, a door), or none
		// how it takes the player somewhere else (a MoveTo on them, a script's fast travel, a door), or none: a stage whose moves
		// is set and this isn't takes the controls or the screen, and leaves the player where they stand
		std::optional<std::string> travels;
		std::uint8_t               wait = 0;      // tenths of a second its fragment waits (Utility.Wait, 2 s for each MoveTo of the player), at most 255
		std::optional<std::string> hostileChain;  // how it first turns a faction on the player, or none
		std::vector<HostileRow>    hostile;       // the factions it turns (none when the chain's could not be named)
		bool                       leftOut = false;  // a stage 0 that is no start-up stage: the scan's tables give it no row (never run as the quest starts)
		// the walk stopped short (the limits below), or met something it can't follow other than a cycle (a script that could
		// not be read, parents that go round, a scene it can't name or the facts don't hold): a verdict that may miss what the
		// stage does, to be taken as unsafe, never as "no effect"
		bool                       unknown = false;
		std::string                why;        // the first reason it is unknown
		// how its script, with the functions it calls, damages or destroys what a workbench lists as its own, or none. In a
		// friend's game that would be the friend's own settlement, so only the host's game runs such a stage. Not what the stages
		// it sets do (each has a verdict of its own), nor known where the walk stopped short
		std::optional<std::string> breaks;
		std::vector<ObjectiveSet>  objectives;  // of a stage that breaks: what every run does to its quest's objectives, in order
		std::vector<int>           untold;      // ... and the objectives it sets only sometimes, or fails or hides, for the log
		std::size_t                steps = 0;  // functions, stages and scenes entered for it
		std::size_t                work = 0;   // instructions read for it (each function's code each time it is entered)
		int                        depth = 0;  // the deepest it went
	};

	// What a scene or a line of dialogue (a topic info) does once it plays (JudgeScene, JudgeLine; the game's facts, with
	// World::dialogueRead).
	struct Talk
	{
		// walked as a stage is, into all it runs: a scene's fragments (begin, end, each phase's and action's), the stages it
		// sets, the lines its actions say (their fragments and the stages they set) and the scenes it starts; a line's
		// fragments and the stages it sets. Moves and the hostile chain (no faction rows, no wait: a scene's waits are its
		// lines), unknown as a stage's is.
		Verdict effects;
		// the stages it sets itself, each once, as (quest form, stage): a scene's as it or a phase begins or ends and as a
		// timer of it ends (SCQS), a line's as it begins or ends (TIQS), and each SetStage its fragments make with a stage
		// they name, through the functions they call; not the stages those set in turn (each stage's own verdict says)
		std::vector<std::pair<Form, int>> sets;
		bool                              unnamed = false;  // a SetStage whose quest or stage is no literal it could name
		// how its own fragments take the player somewhere else, themselves or through the functions they call, with no stage and
		// no other scene between: a friend's game never runs it, whatever stages are shared. A line's own, and a scene's own
		// without its lines'
		std::optional<std::string> travels;
	};

	// Why a stage lower than the one a game's quest is at is still news to it (Classifier::Goals).
	enum class GoalRule : std::uint8_t
	{
		kCounted,   // one of several goals that lead to the same count, the same "are all done" check or the same next stage
		kHarmless,  // it closes an objective, and its script makes no call but those known to do no harm late
		kOwnOrder,  // its objective is shown only once the quest is at a higher stage: it comes late in every game, the doer's too
	};

	struct Goal
	{
		int      stage = 0;
		int      objective = -1;  // that it closes: news while that one is open. -1: it closes none
		int      next = -1;       // ... then news while this stage, which all of them lead to, isn't done. With an objective
		                          // (kOwnOrder): the highest stage its own order has it done at, news up to that one
		GoalRule rule = GoalRule::kCounted;
		std::vector<int> after{};  // kOwnOrder: the higher stages it comes after, ascending: it waits while a friend's of them do

		bool operator==(const Goal&) const = default;
	};

	// A stage that closes an objective and is no goal, or what a goal's scripts do besides, for the log.
	struct NoGoal
	{
		int         stage = 0;
		std::string why;
	};

	// How far one Judge walks: a call chain deeper than kDepth (a stage set from a function called from a stage ... each a
	// step), more than kSteps functions, stages and scenes entered, or more than kWork instructions read (a function's code
	// each time it is entered, so a big function entered again and again through cycles counts each time) stops the walk
	// and makes the verdict unknown. The base game's deepest stage goes 29 deep, takes at most 1,459 steps and reads at
	// most 20,293 instructions (the local parity test prints them). A script's parents are followed kParents deep.
	inline constexpr int         kDepth = 64;
	inline constexpr std::size_t kSteps = 200000;
	inline constexpr std::size_t kWork = 4000000;
	inline constexpr std::size_t kParents = 16;

	// Where the classifier says a walk was cut short (a script mod too deep or too big to judge).
	using Log = std::function<void(std::string_view)>;

	class Classifier
	{
	public:
		explicit Classifier(const QuestFacts::World& a_world, Log a_log = {});
		~Classifier();
		Classifier(const Classifier&) = delete;
		Classifier& operator=(const Classifier&) = delete;

		// a_quest's stage a_stage; a quest not in the facts gets an empty verdict
		Verdict Judge(Form a_quest, int a_stage);

		// the other quests a stage's own fragment starts or sets a stage of, itself or through its quest's own functions: not
		// what those quests' stages do in turn
		std::set<Form> Starts(Form a_quest, int a_stage);

		// The stages of a_quest, of a_stages, that a player may do after a higher one, from its fragments: a row for each
		// objective one closes, by stage and objective. What GoalScan (tools/questscan.cs) finds in the game's own quests
		// (StageRules::OPEN_GOALS): goals that one stage shows together, each closed by a stage of its own that shows none and asks
		// the same function or next stage as the others. Beyond it, stages that all call one function which counts or asks
		// after several stages or objectives, or which ask after each other and set the same next stage. The rest that close an
		// objective and show none are kHarmless, if every call their scripts make, to the end, is one known to do no harm late.
		// These are calls of the game's own, so no mod is named. A stage that ends the quest is no goal, nor is one of a count that
		// kills somebody or ends the quest whenever it is done, nor one late by its quest's own order that kills, takes an item of
		// the player's or starts or ends a quest.
		// a_dropped: those that close an objective and are none, and why. a_harms: what a goal of a count takes, moves, kills or starts.
		std::vector<Goal> Goals(Form a_quest, std::vector<int> a_stages, std::vector<NoGoal>* a_dropped = nullptr, std::vector<NoGoal>* a_harms = nullptr);

		// a scene (BGSScene) or a line (TESTopicInfo) by its form; one not in the facts gets an empty verdict
		Talk JudgeScene(Form a_scene);
		Talk JudgeLine(Form a_info);

	private:
		struct Impl;
		std::unique_ptr<Impl> _impl;
	};

	std::string_view CallName(HostileCall a_call);  // as StageRules.h names it: kSetEnemy ...
	std::string_view HowName(HostileHow a_how);     // as the fixture writes it: property, edid, argument, with-first, as-well

	// A row as the fixture writes it: "<faction form> <call> <how>".
	std::string RowText(const HostileRow& a_row);

	// The walk's parts, for the tests to check against simpler searches.
	namespace Inspect
	{
		// Where each instruction of a function called with no literal arguments goes on to (-1 out of it, an empty list a
		// return), none for one no run reaches (MoveScan.Flow).
		std::vector<std::optional<std::vector<int>>> Flow(const QuestFacts::Function& a_function);

		// The instructions, by index, that every run of it passes (MoveScan.Sure), ascending.
		std::vector<int> Sure(const QuestFacts::Function& a_function);
	}
}
