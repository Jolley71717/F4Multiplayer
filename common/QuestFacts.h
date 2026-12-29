#pragma once

#include "PexReader.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What a quest is made of, as the quest classifier (QuestClassifier.h) reads it: the quests (type, flags, start-up
// stages, the forms their scripts' properties hold), their stage fragments, the scripts (what each extends, its
// variables' types) and their functions' code, the scenes a script starts, the scripts attached to one quest only, and
// the factions by editor ID. Game-free: in the game it is filled from the loaded forms and the scripts' .pex
// (src/game/QuestClassifierGame.cpp); the tests fill it from text in the format below.
//
// Three kinds of text use it. The full facts, which tools/questscan.ps1 -Facts records from the game's own files with its
// verdicts on them: they hold the game's script code as the walk reads it, so they stay on the machine that has the game
// (the tests record them into the build folder) and never go in the repository. The committed verdicts
// (tests/data/QuestVerdicts.txt, questscan -Facts -Verdicts): quest lines and verdict blocks only, each with the calls its
// stage reaches, unordered. And made-up quests the tests write. One fact a line:
//   facts 1
//   quest <form> <editor ID> <type> <flags hex> <start-up stages, or ->
//   prop <quest form> <name> <forms, or ->
//   script-quest <script> <quest form>        the one quest a script is attached to
//   faction <form> <editor ID>
//   scene <form> <editor ID> <quest form or -> <fragment script or -> <stages its phases set, or ->
//   door <script> <property> <1: told> <1: teleports> <scripts>   what a door property holds (World::doors)
//   dialogue-read                                the scenes' actions and the dialogue below are all there is (World::dialogueRead)
//   scene-detail <scene> <begins on quest start: 0 or 1> <fragment functions, or ->   its actions follow
//   scene-speaker <scene> <alias ID> <player | unique | placed | generic | unknown>
//   scene-action <scene> <kind 0-6> <alias ID or -> <lines> <choices> <scenes> <stages>   (each forms or ints, or -)
//   topic <form> <quest form or -> <type> <subtype>
//   info <form> <topic form> <fragment script or -> <fragment functions, or -> <stages it sets, or -> <scene it starts or ->
//        <shared line or ->
//   detail-prop <scene or info form> <name> <forms, or ->   a property of its fragment script
//   script <name> <parent or ->               followed by its type and function lines
//   type <variable> <type>
//   function <state or -> <name>              followed by its param, local and i lines
//   param <name> <type> / local <name> <type> / i <op> <args...>   (Reduce: what the walk reads of an instruction)
//   fragment <quest form> <stage> <script> <state or -> <function>
//   verdict <file> <form ID> <stage> ... end  what questscan says of the stage:
//     call <call> <forms, or -> / moves <chain> / wait <tenths> / hostile-chain <chain> / hostile <faction form> <call> <how>
// A form is 8 hex digits, the file in the top byte (StageRules::File for the four masters). '#' starts a comment line.
namespace QuestFacts
{
	using Form = std::uint32_t;

	// ASCII, case ignored: Papyrus names are
	struct CaseLess
	{
		using is_transparent = void;
		bool operator()(std::string_view a_left, std::string_view a_right) const;
	};
	bool Same(std::string_view a_left, std::string_view a_right);

	template <class T>
	using ByName = std::map<std::string, T, CaseLess>;

	// An instruction as the walk reads it: Pex::Instr with its arguments held, not viewed.
	struct Instr
	{
		std::uint8_t             op = 0;
		std::vector<std::string> args;
	};

	struct Function
	{
		std::string              script;
		std::string              state;
		std::string              name;
		std::vector<std::string> params;
		ByName<std::string>      types;  // its parameters' and locals'
		std::vector<Instr>       code;
	};

	struct Script
	{
		std::string                  name;
		std::string                  parent;  // "" none
		ByName<std::string>          types;   // its variables' and properties'
		ByName<std::string>          numbers;  // its whole-number variables' values in the file: read from a .pex only
		std::vector<const Function*> functions;  // in every state, in the .pex's order
		ByName<const Function*>      first;      // by name, the first of each: what a call finds
	};

	struct Quest
	{
		Form                                         form = 0;
		std::string                                  editorId;
		int                                          type = -1;
		std::uint16_t                                flags = 0;
		std::vector<int>                             startup;
		ByName<std::vector<Form>>                    properties;
		std::set<std::string, CaseLess>              split;  // held by two of its scripts with different forms: in no property here
		std::map<int, std::vector<const Function*>> fragments;  // by stage
		// the scripts bound to it, by name: the game's facts only (a fixture's fragments come with their quest); one of them in
		// World::unread makes a verdict that reaches the quest unknown, as its fragments may be in it
		std::vector<std::string> scripts;
	};

	// Who says a scene action's lines: the quest alias the action names, by how the alias is filled (BGSRefAlias's fill
	// type; src/game/QuestClassifierGame.cpp reads it).
	enum class Speaker : std::uint8_t
	{
		kUnknown,  // no alias of that ID, or one whose fill can't be told
		kPlayer,   // forced to the player
		kUnique,   // a unique actor, or forced to a placed reference of a unique NPC: the same NPC in every game
		kPlaced,   // forced to a placed reference of an NPC that is not unique: the same reference in every game
		kGeneric,  // filled by conditions, created, from an event, near another alias or by a tag in a place: each game may fill it with another
	};
	std::string_view SpeakerName(Speaker a_speaker);  // as the fixture writes it: player, unique, placed, generic, unknown

	// A scene action's kind, as the game numbers them (SCENE_ACTION_TYPE, BGSSceneAction's GetActionType).
	enum class ActionKind : std::uint8_t
	{
		kDialogue = 0,        // an NPC says a topic's line
		kPackage = 1,         // NPCs run packages
		kTimer = 2,           // a wait, which may set a stage of the scene's quest as it ends
		kPlayerDialogue = 3,  // the player picks a line (one of four topics), the NPC answers
		kStartScene = 4,      // starts other scenes
		kNpcResponse = 5,     // an NPC answers the player's last pick
		kRadio = 6,           // a radio's lines
	};

	struct SceneAction
	{
		ActionKind        kind = ActionKind::kDialogue;
		int               alias = -1;  // the alias it acts on, -1 none
		std::vector<Form> lines;       // topics an NPC says: a dialogue action's, an NPC response's, a player dialogue's NPC answers
		std::vector<Form> choices;     // topics the player picks from: a player dialogue action's
		std::vector<Form> scenes;      // scenes a start-scene action starts
		std::vector<int>  stages;      // of the scene's quest, that a timer sets as it ends (a fixture's; Scene::stages has them always)
	};

	struct Scene
	{
		Form             form = 0;
		std::string      editorId;
		Form             quest = 0;  // 0 none
		std::string      script;     // its fragments' script, "" none
		std::vector<int> stages;     // of its quest, that it sets as it or a phase begins or ends, or a timer of it ends
		// what follows only when its actions were read (the game's facts with World::dialogueRead; a fixture's scene-detail
		// line): its actions, the speakers of their aliases, the functions of its script the game runs as its fragments
		// (begin, end, each phase's and action's: none listed is all of the script's), and whether it begins as its quest starts
		bool                     detailed = false;
		bool                     beginsOnStart = false;
		std::vector<std::string> functions;
		ByName<std::vector<Form>> properties;  // its fragment script's
		std::vector<SceneAction> actions;
		std::map<int, Speaker>   speakers;  // by alias ID
	};

	// A dialogue topic (TESTopic) and its lines (TESTopicInfo).
	struct Topic
	{
		Form              form = 0;
		Form              quest = 0;    // its owning quest, 0 none
		int               type = -1;    // DIALOGUE_TYPE: 0 the player's dialogue (a branch, a greeting), 2 a scene's, 7 misc ...
		int               subtype = -1;  // DIALOGUE_SUBTYPE
		std::vector<Form> infos;
	};

	struct Info
	{
		Form                     form = 0;
		Form                     topic = 0;
		Form                     quest = 0;  // its topic's quest: its fragments' GetOwningQuest(), and the quest of the stages it sets
		std::string              script;     // its fragments' script, "" none
		std::vector<std::string> functions;  // of that script, the game runs as it begins and ends
		std::vector<int>         stages;     // of its quest, that it sets as it begins or ends (TIQS)
		Form                     scene = 0;  // the scene it starts, 0 none (a greeting that opens a conversation)
		Form                     shared = 0;  // the line whose responses it says (a shared info), 0 none: that line's begin and end run too
		ByName<std::vector<Form>> properties;  // its fragment script's
	};

	struct World
	{
		World() = default;
		World(World&&) = default;
		World& operator=(World&&) = default;
		World(const World&) = delete;  // its scripts and quests point into its functions
		World& operator=(const World&) = delete;

		std::deque<Function>  functions;  // owns them
		std::map<Form, Quest> quests;
		ByName<Script>        scripts;
		ByName<Form>          scriptQuests;
		std::map<Form, Scene> scenes;
		std::map<Form, Topic> topics;
		std::map<Form, Info>  infos;
		ByName<Form>          factions;
		ByName<Form>          questsByEditorId;  // the first quest of each editor ID (Index fills it)
		ByName<Form>          scenesByEditorId;
		std::map<Form, std::vector<Form>> startScenes;  // each quest's scenes that begin as it starts (Index fills it)
		std::set<Form>        factionForms;
		// what the door properties of the scripts hold, by "<script>.<property>" (PluginDoors.h): one entry for each quest,
		// scene or line with that script. None: it can't be told.
		struct Door
		{
			bool                     told = false;       // every reference it may hold was read
			bool                     teleports = false;  // one of them takes who uses it somewhere
			std::vector<std::string> scripts;            // on them
		};
		ByName<std::vector<Door>> doors;
		// scripts the game named that could not be read (no file, or not a .pex): a call into one is not followed, so a verdict
		// that meets one is unknown
		std::set<std::string, CaseLess> unread;
		// whether the scenes are here with their fragments and the stages their phases set (the fixtures); false for the game's
		// facts, which have none yet: a scene a stage starts then makes its verdict unknown
		bool scenesRead = true;
		// the game's facts: a quest that hasn't started may have scenes that aren't in memory (common/PluginTalks.h), so a
		// stage that starts a scene that isn't here is unknown, not without effect
		bool scenesComeLate = false;
		// the game's facts: quests whose scenes and lines weren't in memory, or not all, as they were read, so a stage that starts
		// one may start a scene nobody knows of. A plugin's file can take a quest out again (PluginTalks::Found::starts).
		std::set<Form> scenesAway;
		// whether the quests' scripts are known (the fixtures read them from the plugins); false for the game's facts gathered
		// before the engine bound any: every stage a verdict reaches is then unknown
		bool scriptsBound = true;
		// whether the scenes' actions and the dialogue are here (the game's facts since the scene reading; a fixture's
		// dialogue-read line): a scene is then walked into the lines its actions say (each line's fragments and the stages
		// it sets) and the scenes it starts, and a quest's GetOwningQuest() is followed as the quest itself. Off for
		// questscan's facts, whose walk does neither (the parity test).
		bool dialogueRead = false;
		// whether every property of the quests', scenes' and lines' scripts is here with the forms it holds (QuestReading::Reader):
		// a quest is then named by what a variable holds, and a SetStage whose quest or stage can't be told makes the verdict
		// unknown. Off for questscan's facts, which hold only the properties its walk looked up.
		bool valuesRead = false;

		// QuestByEditorId and SceneByEditorId take NameOf(form) too: how QuestReading names a form a property holds
		static std::string NameOf(Form a_form);
		const Quest*  QuestOf(Form a_form) const;
		const Quest*  QuestByEditorId(std::string_view a_editorId) const;
		const Script* ScriptOf(std::string_view a_name) const;
		const Scene*  SceneOf(Form a_form) const;
		const Scene*  SceneByEditorId(std::string_view a_editorId) const;
		const Topic*  TopicOf(Form a_form) const;
		const Info*   InfoOf(Form a_form) const;

		// questsByEditorId and scenesByEditorId from the quests and scenes (Parse calls it; the game's facts too)
		void Index();
	};

	// What questscan said of a stage (the fixture's verdict lines).
	struct Recorded
	{
		Form                       quest = 0;
		int                        stage = 0;
		std::optional<std::string> moves;
		int                        wait = 0;
		std::optional<std::string> hostileChain;
		std::vector<std::string>   hostile;  // "<faction form> <call> <how>"
		std::vector<std::string>   calls;    // "<call> <forms, or ->": what the stage reaches (the committed verdicts only)
	};

	struct Fixture
	{
		World                 world;
		std::vector<Recorded> verdicts;  // in the order questscan judged them
	};

	// The most bytes AddScript holds for each byte of a script's file (plus 64 KB): an argument of three bytes in the file is
	// a string held (its object and its text), so the base game's scripts hold at most 12 times their files (the local parity
	// test prints it); one made to name a long string over and over would hold thousands of times it.
	inline constexpr std::size_t kHeldPerByte = 48;

	// a_script's objects into a_world as script lines would put them, each with its functions as function lines (each
	// object of the file as a script); false, and nothing added (a_error says why), for a file with two objects of one name
	// or whose objects and functions, held, would take more than kHeldPerByte times its size (or a_most bytes, if fewer). a_held:
	// the bytes it counted.
	bool AddScript(World& a_world, const Pex::Script& a_script, std::string& a_error, std::size_t* a_held = nullptr,
		std::size_t a_most = static_cast<std::size_t>(-1));

	// One row of the game's own table of a quest's stage fragments (GameScript::FragmentSystem::questFragments): the
	// stage, the item within it, and the script and function the game runs for them. The game runs a stage's fragment
	// from this table only, whatever the function is named; the script is most often one never bound to the quest
	// (src/game/QuestClassifierGame.cpp says how the game runs it).
	struct StageFragment
	{
		int         stage = 0;
		int         item = 0;
		std::string script;
		std::string function;
	};

	// a_quest's fragments in a_world from its rows of the game's table, as questscan reads them from the quest's VMAD
	// (ParentScan.QuestFragmentStages): for each stage, the functions of the empty state its rows name, in their
	// script's order; a function no row names is no fragment, whatever its name. A script a_world lacks adds nothing
	// (the quest's own scripts list names it, so a verdict that needs it is unknown).
	void AddFragments(World& a_world, Form a_quest, std::span<const StageFragment> a_table);

	// The fixture in a_text, or nothing (a_error says which line is wrong). a_scripts: scripts read from .pex files, put in
	// the world by AddScript before the lines are read; a_text names their functions in its fragment lines.
	std::optional<Fixture> Parse(std::string_view a_text, std::string& a_error, std::span<const Pex::Script> a_scripts = {});

	// An instruction as the fixture keeps it (questscan's FactScan.Instr): every argument of the ops the walk reads (not,
	// assign, cast, cmp_eq, the jumps, the calls, return, propget), the first two of an array's search, only the first of any other; a string as "#<hash>".
	Instr Reduce(const Pex::Instr& a_instr);
	Instr Reduce(const Instr& a_instr);

	// A string literal's hash as the fixture writes it: FNV-1a of its lower-cased ASCII, "\"#xxxxxxxx\"".
	std::string HashString(std::string_view a_quoted);
}
