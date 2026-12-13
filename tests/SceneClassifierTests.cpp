#include "Test.h"

#include "game/QuestClassifierReport.h"

#include "QuestClassifier.h"
#include "QuestFacts.h"
#include "SceneClassifier.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The quest classifier reading conversations (common/SceneClassifier.h): a made-up mod quest with the scenes and lines
// the game's facts hold (src/game/QuestClassifierGame.cpp reads them from memory), judged for what each scene needs of
// the player and which stages talking sets.
namespace
{
	using QuestFacts::Form;
	using SceneClassifier::By;
	using SceneClassifier::Kind;

	constexpr Form QUEST = 0x06000D00;
	constexpr Form GREET = 0x06000F01;    // the player talks to a unique NPC: a pick sets 20, the NPC's answer 30, its end 40
	constexpr Form WATCH = 0x06000F02;    // a unique NPC alone, whose line moves the player; its end sets 50
	constexpr Form AMBIENT = 0x06000F03;  // a generic NPC's chatter as the quest starts; starts CHAT
	constexpr Form CHAT = 0x06000F04;     // the player picks a line, nothing set
	constexpr Form BROKEN = 0x06000F05;   // says a topic the facts lack
	constexpr Form PICK = 0x06000E01, ANSWER = 0x06000E02, MOVER = 0x06000E04, CHATTER = 0x06000E03, GREETING = 0x06000E06, BARK = 0x06000E07, BORROWER = 0x06000E08;

	// the facts; a_dialogue: with the dialogue-read line (the game's facts since the scenes are read)
	std::string Facts(bool a_dialogue)
	{
		return std::string{ R"(facts 1
quest 06000D00 ModTalk 7 0000 -
prop 06000D00 GreetScene 06000F01
prop 06000D00 WatchScene 06000F02
script Fragments:Quests:QF_ModTalk_06000D00 Quest
type ::GreetScene_var scene
type ::WatchScene_var scene
function - Fragment_Stage_0010_Item_00
local ::nonevar None
i 23 Start ::GreetScene_var ::nonevar
function - Fragment_Stage_0015_Item_00
local ::nonevar None
i 23 Start ::WatchScene_var ::nonevar
fragment 06000D00 10 Fragments:Quests:QF_ModTalk_06000D00 - Fragment_Stage_0010_Item_00
fragment 06000D00 15 Fragments:Quests:QF_ModTalk_06000D00 - Fragment_Stage_0015_Item_00
script Fragments:TopicInfos:TIF_ModTalk_06000E02 TopicInfo
function - Fragment_End
local ::temp0 quest
local ::nonevar None
i 23 GetOwningQuest self ::temp0
i 23 SetStage ::temp0 ::nonevar 30
script Fragments:TopicInfos:TIF_ModTalk_06000E04 TopicInfo
type ::Marker_var objectreference
function - Fragment_End
local ::temp0 actor
local ::nonevar None
i 25 game GetPlayer ::temp0
i 23 MoveTo ::temp0 ::nonevar ::Marker_var 0.0 0.0 0.0 True
scene 06000F01 ModTalkGreetScene 06000D00 - 40
scene 06000F02 ModTalkWatch 06000D00 - 50
scene 06000F03 ModTalkAmbient 06000D00 - -
scene 06000F04 ModTalkChat 06000D00 - -
scene 06000F05 ModTalkBroken 06000D00 - -
)" } + (a_dialogue ? "dialogue-read\n" : "") +
		       R"(scene-detail 06000F01 0 -
scene-speaker 06000F01 1 unique
scene-action 06000F01 3 1 06000A02 06000A01 - -
scene-detail 06000F02 0 -
scene-speaker 06000F02 1 unique
scene-action 06000F02 0 1 06000A04 - - -
scene-detail 06000F03 1 -
scene-speaker 06000F03 2 generic
scene-action 06000F03 0 2 06000A03 - - -
scene-action 06000F03 2 - - - - -
scene-action 06000F03 4 - - - 06000F04 -
scene-detail 06000F04 0 -
scene-speaker 06000F04 1 placed
scene-action 06000F04 3 1 - 06000A05 - -
scene-detail 06000F05 0 -
scene-action 06000F05 0 1 06000A99 - - -
topic 06000A01 06000D00 2 17
info 06000E01 06000A01 - - 20 - -
topic 06000A02 06000D00 2 17
info 06000E02 06000A02 Fragments:TopicInfos:TIF_ModTalk_06000E02 Fragment_End - - -
topic 06000A03 06000D00 2 17
info 06000E03 06000A03 - - - - -
topic 06000A04 06000D00 2 17
info 06000E04 06000A04 Fragments:TopicInfos:TIF_ModTalk_06000E04 Fragment_End - - -
topic 06000A05 06000D00 2 17
info 06000E05 06000A05 - - - - -
topic 06000A06 06000D00 7 118
info 06000E06 06000A06 - - 60 06000F01 -
topic 06000A07 06000D00 3 0
info 06000E07 06000A07 - - 70 - -
topic 06000A08 06000D00 0 0
info 06000E08 06000A08 - - - - 06000E02
)";
	}

	std::optional<QuestFacts::Fixture> Load(bool a_dialogue)
	{
		std::string error;
		auto        fixture = QuestFacts::Parse(Facts(a_dialogue), error);
		if (!fixture) {
			Test::Print("  %s\n", error.c_str());
		}
		return fixture;
	}

	bool Has(std::string_view a_text, std::string_view a_part) { return a_text.find(a_part) != std::string_view::npos; }

	bool SetBy(const SceneClassifier::StageVerdict& a_verdict, By a_by, Form a_from, Form a_scene)
	{
		return std::ranges::any_of(a_verdict.setters, [&](const SceneClassifier::Setter& s) { return s.by == a_by && s.from == a_from && s.scene == a_scene; });
	}
}

TEST("scene classifier: the facts read a scene's actions, speakers and lines, and a line's stages, scene and shared line")
{
	const auto fixture = Load(true);
	REQUIRE(fixture);
	const auto& w = fixture->world;
	CHECK(w.dialogueRead);
	const auto* greet = w.SceneOf(GREET);
	REQUIRE(greet);
	CHECK(greet->detailed && !greet->beginsOnStart);
	REQUIRE(greet->actions.size() == 1);
	CHECK(greet->actions[0].kind == QuestFacts::ActionKind::kPlayerDialogue);
	CHECK(greet->actions[0].alias == 1);
	CHECK((greet->actions[0].lines == std::vector<Form>{ 0x06000A02 }));
	CHECK((greet->actions[0].choices == std::vector<Form>{ 0x06000A01 }));
	CHECK(greet->speakers.at(1) == QuestFacts::Speaker::kUnique);
	CHECK(w.SceneOf(AMBIENT)->beginsOnStart);
	CHECK((w.SceneOf(AMBIENT)->actions[2].scenes == std::vector<Form>{ CHAT }));
	const auto* greeting = w.InfoOf(GREETING);
	REQUIRE(greeting);
	CHECK(greeting->quest == QUEST);  // its topic's
	CHECK(greeting->stages == std::vector<int>{ 60 });
	CHECK(greeting->scene == GREET);
	CHECK(w.InfoOf(BORROWER)->shared == ANSWER);
	CHECK(w.TopicOf(0x06000A06)->subtype == 118);
	CHECK((w.TopicOf(0x06000A01)->infos == std::vector<Form>{ PICK }));
	CHECK(!Load(false)->world.dialogueRead);
	std::string error;
	CHECK(!QuestFacts::Parse("facts 1\nscene-detail 06000F01 0 -\n", error));  // a scene's detail before the scene
	CHECK(!QuestFacts::Parse("facts 1\ninfo 06000E01 06000A01 - - 20 - -\n", error));  // a line before its topic
	CHECK(!QuestFacts::Parse("facts 1\nscene 06000F01 S 06000D00 - -\nscene-speaker 06000F01 1 boss\n", error));
}

TEST("scene classifier: a stage that starts a scene is known once the scenes are read, and walked into the lines the scene says")
{
	auto before = Load(true);
	REQUIRE(before);
	before->world.scenesRead = false;  // the game's facts before the scenes were read
	before->world.dialogueRead = false;
	QuestClassifier::Classifier old{ before->world };
	const auto                  was = old.Judge(QUEST, 10);
	CHECK(was.unknown);
	CHECK(Has(was.why, "starts a scene, and the facts hold no scenes"));

	const auto now = Load(true);
	REQUIRE(now);
	QuestClassifier::Classifier classifier{ now->world };
	const auto                  ten = classifier.Judge(QUEST, 10);
	CHECK(!ten.unknown);
	CHECK(!ten.moves);
	// the watched scene's line moves the player: found through the scene's action, its topic and the line's fragment
	const auto fifteen = classifier.Judge(QUEST, 15);
	CHECK(!fifteen.unknown);
	REQUIRE(fifteen.moves);
	CHECK(Has(*fifteen.moves, "the scene ModTalkWatch -> the line 06000E04 -> Fragments:TopicInfos:TIF_ModTalk_06000E04.Fragment_End"));
	CHECK(Has(*fifteen.moves, "MoveTo"));

	// questscan's facts (no dialogue-read): the scene is walked as questscan walks one, its lines are not
	const auto plain = Load(false);
	REQUIRE(plain);
	QuestClassifier::Classifier questscan{ plain->world };
	const auto                  plainFifteen = questscan.Judge(QUEST, 15);
	CHECK(!plainFifteen.moves && !plainFifteen.unknown);
}

TEST("scene classifier: a line's stages are its own (TIQS), what its fragment sets through GetOwningQuest(), and its shared line's")
{
	const auto fixture = Load(true);
	REQUIRE(fixture);
	QuestClassifier::Classifier classifier{ fixture->world };
	using Sets = std::vector<std::pair<Form, int>>;
	CHECK((classifier.JudgeLine(PICK).sets == Sets{ { QUEST, 20 } }));
	const auto answer = classifier.JudgeLine(ANSWER);
	CHECK((answer.sets == Sets{ { QUEST, 30 } }));
	CHECK(!answer.unnamed && !answer.effects.unknown);
	CHECK((classifier.JudgeLine(BORROWER).sets == Sets{ { QUEST, 30 } }));  // the shared line's fragment runs as it is said
	CHECK((classifier.JudgeLine(GREETING).sets == Sets{ { QUEST, 60 } }));
	const auto greeting = classifier.JudgeLine(GREETING);  // it starts the greet scene: walked into it
	CHECK(!greeting.effects.unknown);
	CHECK((classifier.JudgeScene(GREET).sets == Sets{ { QUEST, 40 } }));  // the scene's own; its lines' are theirs
	const auto watch = classifier.JudgeScene(WATCH);
	CHECK((watch.sets == Sets{ { QUEST, 50 } }));
	CHECK(watch.effects.moves.has_value());
	CHECK(classifier.JudgeScene(0x06999999).sets.empty());  // not in the facts
}

TEST("scene classifier: each scene's kind by what it needs of the player and what it sets; an unread line or a missing topic is unknown")
{
	const auto fixture = Load(true);
	REQUIRE(fixture);
	QuestClassifier::Classifier classifier{ fixture->world };
	const SceneClassifier::Reader talk{ fixture->world, classifier };
	const auto kind = [&](Form a_scene) { return talk.Scene(a_scene) ? talk.Scene(a_scene)->kind : Kind::kUnknown; };
	CHECK(kind(GREET) == Kind::kTalkAdvance);
	CHECK(kind(WATCH) == Kind::kWatchedAdvance);
	CHECK(kind(AMBIENT) == Kind::kAmbient);
	CHECK(kind(CHAT) == Kind::kPlayerTalk);
	CHECK(kind(BROKEN) == Kind::kUnknown);
	CHECK(Has(talk.Scene(BROKEN)->effects.why, "a topic 06000A99 the facts lack"));

	const auto* greet = talk.Scene(GREET);
	CHECK(greet->playerPicks && !greet->playerSays);
	CHECK(SceneClassifier::Words(*greet) ==
		  "talk-advance: share the stage, don't replay the scene; the player picks lines; speakers: unique 1; sets 40, 30, 20; started by line 06000E06");
	CHECK(Has(SceneClassifier::Words(*talk.Scene(WATCH)), "watched-advance: share the stage; played where its NPCs run, the friend watches; NPCs only"));
	CHECK(Has(SceneClassifier::Words(*talk.Scene(WATCH)), "; moves (the line 06000E04 -> "));
	CHECK(SceneClassifier::Words(*talk.Scene(AMBIENT)) == "ambient: local only; NPCs only; speakers: generic 1; started by its quest's start");
	CHECK(SceneClassifier::Words(*talk.Scene(CHAT)) ==
		  "player-talk: either player's own: mirror to the friend as a watcher; the player picks lines; speakers: placed 1; started by scene 06000F03");
	CHECK(talk.linesInScenes == 5);  // the five lines the scenes' actions say (E01-E05)

	// a line whose script the game named but could not be read makes the scene that says it unknown
	auto broken = Load(true);
	REQUIRE(broken);
	broken->world.infos.at(CHATTER).script = "Fragments:TopicInfos:TIF_Gone";
	broken->world.unread.insert("Fragments:TopicInfos:TIF_Gone");
	QuestClassifier::Classifier   other{ broken->world };
	const SceneClassifier::Reader unread{ broken->world, other };
	CHECK(unread.Scene(AMBIENT)->kind == Kind::kUnknown);
	CHECK(unread.Scene(AMBIENT)->effects.why == "the line 06000E03's script Fragments:TopicInfos:TIF_Gone could not be read");

	// a player's line said by an alias forced to the player is the player's too
	auto said = Load(true);
	REQUIRE(said);
	said->world.scenes.at(WATCH).speakers[1] = QuestFacts::Speaker::kPlayer;
	QuestClassifier::Classifier   third{ said->world };
	const SceneClassifier::Reader voiced{ said->world, third };
	CHECK(voiced.Scene(WATCH)->playerSays && !voiced.Scene(WATCH)->playerPicks);
	CHECK(voiced.Scene(WATCH)->kind == Kind::kTalkAdvance);
}

TEST("scene classifier: a stage set by talking: a player's pick or the answer to it, a talk scene, a greeting; an NPC scene or bark is watched")
{
	const auto fixture = Load(true);
	REQUIRE(fixture);
	QuestClassifier::Classifier   classifier{ fixture->world };
	const SceneClassifier::Reader talk{ fixture->world, classifier };
	const auto                    stage = [&](int a_stage) { return talk.Stage(QUEST, a_stage); };
	REQUIRE(stage(20));
	CHECK(stage(20)->kind == Kind::kTalkAdvance);
	CHECK(SetBy(*stage(20), By::kPlayerLine, PICK, GREET));
	REQUIRE(stage(30));
	CHECK(SetBy(*stage(30), By::kPlayerLine, ANSWER, GREET));  // the NPC's answer to the player's pick
	CHECK(SetBy(*stage(30), By::kPlayerLine, BORROWER, 0));    // a player-dialogue line outside any scene, saying the answer's responses
	REQUIRE(stage(40));
	CHECK(SetBy(*stage(40), By::kTalkScene, GREET, GREET));
	CHECK(stage(40)->kind == Kind::kTalkAdvance);
	REQUIRE(stage(50));
	CHECK(stage(50)->kind == Kind::kWatchedAdvance);
	CHECK(SetBy(*stage(50), By::kNpcScene, WATCH, WATCH));
	REQUIRE(stage(60));
	CHECK(stage(60)->kind == Kind::kTalkAdvance);  // a greeting: said as the player talks to the NPC
	CHECK(SetBy(*stage(60), By::kPlayerLine, GREETING, 0));
	REQUIRE(stage(70));
	CHECK(stage(70)->kind == Kind::kWatchedAdvance);  // a combat line an NPC says on its own
	CHECK(SetBy(*stage(70), By::kNpcLine, BARK, 0));
	CHECK(!stage(10));  // set by no line or scene
	CHECK(SceneClassifier::Words(*stage(20)) == "talk-advance (a player's line 06000E01 in the scene 06000F01): share the stage, don't replay the scene");
	CHECK(SceneClassifier::Words(*stage(40)) == "talk-advance (a talk scene 06000F01): share the stage, don't replay the scene");

	// only the scenes and lines of the quests asked for
	const std::set<Form>          none{ 0x06000001 };
	const SceneClassifier::Reader other{ fixture->world, classifier, &none };
	CHECK(other.Scenes().empty() && other.Setters().empty());
	// stopped before the first
	const SceneClassifier::Reader stopped{ fixture->world, classifier, nullptr, [] { return true; } };
	CHECK(stopped.stopped && stopped.Scenes().empty());
}

TEST("scene classifier: the masters' stages reached by dialogue against the hand rows: each with a row counted by its flags")
{
	QuestClassifierReport::TalkAgainst against;
	QuestClassifierReport::AddTalk(against, 0x000229E9, 200, true);   // MQ202 200, kMoves by hand
	QuestClassifierReport::AddTalk(against, 0x000229E9, 9999, false);  // no row
	QuestClassifierReport::AddTalk(against, 0x05000C00, 10, true);    // not a master's
	CHECK(against.stages == 2);
	CHECK(against.talk == 1 && against.watched == 1);
	CHECK(against.withRow == 1);
	CHECK(against.byFlag["kMoves"] == 1);
	CHECK(QuestClassifierReport::TalkSummary(against, 5) ==
		  "2 stages reached by dialogue (talk-advance 1, watched-advance 1); 1 with a hand row (kMoves 1): 00 0229E9 stage 200: talk-advance, kMoves");
}
