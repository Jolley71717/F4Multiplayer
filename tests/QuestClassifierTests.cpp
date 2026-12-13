#include "Test.h"

#include "SourceTree.h"
#include "game/StageRules.h"

#include "PexReader.h"
#include "QuestClassifier.h"
#include "QuestFacts.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

// The quest classifier (common/QuestClassifier.h), step 1: the C++ twin of tools/questscan.cs's walk, checked three ways.
// Parity: over the facts questscan -Facts recorded from the game's own files (tests/data/QuestFacts.txt), every verdict is
// the one questscan gave, word for word. Hand rows: those verdicts are today's rows in src/game/StageRules.h (RULES' kMoves
// and wait, HOSTILE), but for the disagreements named here (waits tuned by hand on the rig, a stage 0 the scan's rule
// leaves out). And the walk's own rules on small made-up quests, written in the same format (what a mod's quest looks
// like to it), and the .pex reader on a made-up script. Two more checks run only where their files are given, on the
// maintainer's PC: F4MP_QUESTFACTS=<facts file> (questscan -Facts -Quests all: every shared quest's stage) and
// F4MP_QUESTFACTS_PEX=<folder of .pex> (questscan -Facts -PexOut, the same run's: the .pex reader against questscan's on
// the game's scripts).

namespace
{
	using QuestClassifier::Classifier;
	using QuestClassifier::Verdict;
	using QuestFacts::Form;

	std::optional<std::string> Env(const char* a_name)
	{
#ifdef _WIN32
		char*       value = nullptr;
		std::size_t size = 0;
		if (_dupenv_s(&value, &size, a_name) == 0 && value) {
			std::string text = value;
			std::free(value);
			return text.empty() ? std::nullopt : std::optional<std::string>{ text };
		}
		return std::nullopt;
#else
		const auto* value = std::getenv(a_name);
		return value && *value ? std::optional<std::string>{ value } : std::nullopt;
#endif
	}

	std::optional<QuestFacts::Fixture> Load(const std::filesystem::path& a_file)
	{
		std::string error;
		auto        fixture = QuestFacts::Parse(SourceTree::Read(a_file), error);
		if (!fixture) {
			Test::Fail(__FILE__, __LINE__, std::format("{}: {}", a_file.string(), error));
		}
		return fixture;
	}

	std::optional<QuestFacts::Fixture> Committed()
	{
		const auto root = SourceTree::Root();
		if (!root) {
			Test::Fail(__FILE__, __LINE__, "the repository was not found");
			return std::nullopt;
		}
		return Load(*root / "tests" / "data" / "QuestFacts.txt");
	}

	std::vector<std::string> Rows(const Verdict& a_verdict)
	{
		std::vector<std::string> rows;
		for (const auto& row : a_verdict.hostile) {
			rows.push_back(QuestClassifier::RowText(row));
		}
		return rows;
	}

	std::string Where(const QuestFacts::Recorded& a_r) { return std::format("{:02X} {:06X} stage {}", a_r.quest >> 24, a_r.quest & 0xFFFFFF, a_r.stage); }

	// Every recorded stage judged in questscan's order: the verdicts, and how many differ from questscan's.
	std::vector<Verdict> Judge(const QuestFacts::Fixture& a_fixture, std::size_t& a_differ, std::size_t a_reportAtMost)
	{
		Classifier           classifier{ a_fixture.world };
		std::vector<Verdict> verdicts;
		a_differ = 0;
		for (const auto& r : a_fixture.verdicts) {
			auto       v = classifier.Judge(r.quest, r.stage);
			const auto rows = Rows(v);
			if (v.moves != r.moves || v.wait != r.wait || v.hostileChain != r.hostileChain || rows != r.hostile) {
				if (++a_differ <= a_reportAtMost) {
					Test::Fail(__FILE__, __LINE__, std::format("{}: questscan says moves '{}' wait {} hostile '{}' [{}], the classifier moves '{}' wait {} hostile '{}' [{}]", Where(r),
						r.moves.value_or("-"), r.wait, r.hostileChain.value_or("-"), std::format("{}", r.hostile.size()), v.moves.value_or("-"), v.wait,
						v.hostileChain.value_or("-"), rows.size()));
				}
			}
			verdicts.push_back(std::move(v));
		}
		return verdicts;
	}

	// How a verdict stands against today's hand rows (StageRules.h RULES and HOSTILE).
	struct Against
	{
		std::size_t stages = 0;
		std::size_t movesBoth = 0, movesDerivedOnly = 0, movesHandOnly = 0;
		std::size_t waitsSame = 0, waitsDiffer = 0;  // of the stages with a RULES row or a derived wait
		std::size_t hostileBoth = 0, hostileDerivedOnly = 0, hostileHandOnly = 0;
		std::vector<std::string> differences;
	};

	std::set<std::tuple<Form, int>> HandHostile(std::uint8_t a_file, std::uint32_t a_quest, int a_stage)
	{
		std::set<std::tuple<Form, int>> rows;
		for (const auto& h : StageRules::HOSTILE) {
			if (h.file == a_file && h.quest == a_quest && h.stage == a_stage) {
				rows.emplace(static_cast<Form>(h.factionFile) << 24 | h.faction, static_cast<int>(h.call));
			}
		}
		return rows;
	}

	Against Compare(const QuestFacts::Fixture& a_fixture, const std::vector<Verdict>& a_verdicts)
	{
		Against against;
		for (std::size_t k = 0; k < a_verdicts.size(); ++k) {
			const auto& r = a_fixture.verdicts[k];
			const auto& v = a_verdicts[k];
			const auto  file = static_cast<std::uint8_t>(r.quest >> 24);
			const auto  quest = r.quest & 0xFFFFFF;
			if (file > 3) {
				continue;  // not a master's: no hand rows
			}
			++against.stages;
			const auto* rule = StageRules::Find(static_cast<StageRules::File>(file), quest, static_cast<std::uint16_t>(r.stage));
			const bool  handMoves = rule && (rule->flags & StageRules::kMoves);
			const bool  derivedMoves = v.moves.has_value();
			if (handMoves && derivedMoves) {
				++against.movesBoth;
			} else if (derivedMoves) {
				++against.movesDerivedOnly;
				against.differences.push_back(std::format("{}: moves derived only ({})", Where(r), *v.moves));
			} else if (handMoves) {
				++against.movesHandOnly;
				against.differences.push_back(std::format("{}: moves by hand only", Where(r)));
			}
			const int handWait = rule ? rule->wait : 0;
			if (rule || v.wait) {
				if (handWait == v.wait) {
					++against.waitsSame;
				} else {
					++against.waitsDiffer;
					against.differences.push_back(std::format("{}: wait {} by hand, {} derived", Where(r), handWait, v.wait));
				}
			}
			const auto                      hand = HandHostile(file, quest, r.stage);
			std::set<std::tuple<Form, int>> derived;
			for (const auto& row : v.hostile) {
				derived.emplace(row.faction, static_cast<int>(row.call));
			}
			for (const auto& row : derived) {
				if (hand.contains(row)) {
					++against.hostileBoth;
				} else {
					++against.hostileDerivedOnly;
					against.differences.push_back(std::format("{}: hostile {:08X} derived only", Where(r), std::get<0>(row)));
				}
			}
			for (const auto& row : hand) {
				if (!derived.contains(row)) {
					++against.hostileHandOnly;
					against.differences.push_back(std::format("{}: hostile {:08X} by hand only", Where(r), std::get<0>(row)));
				}
			}
		}
		return against;
	}

	void Report(const char* a_what, const Against& a)
	{
		Test::Print("  %s: %zu stages; kMoves %zu both, %zu derived only, %zu hand only; waits %zu same, %zu differ; HOSTILE rows %zu both, %zu derived only, %zu hand only\n",
			a_what, a.stages, a.movesBoth, a.movesDerivedOnly, a.movesHandOnly, a.waitsSame, a.waitsDiffer, a.hostileBoth, a.hostileDerivedOnly, a.hostileHandOnly);
	}

	Verdict JudgeOne(std::string_view a_facts, Form a_quest, int a_stage)
	{
		std::string error;
		const auto  fixture = QuestFacts::Parse(a_facts, error);
		if (!fixture) {
			Test::Fail(__FILE__, __LINE__, error);
			throw Test::Abort{};
		}
		Classifier classifier{ fixture->world };
		return classifier.Judge(a_quest, a_stage);
	}

	// A mod's quest as the walk sees it, in the fixture's format: ModQuest (05000800) with its own script and fragments,
	// ModOther (05000900) whose stage 10 fades the screen out, and two factions of the mod's.
	constexpr std::string_view MOD = R"(facts 1
quest 05000800 ModQuest 2 0000 10
quest 05000900 ModOther 2 0000 -
prop 05000800 ModRaiderFaction 05000A00
faction 05000A00 ModRaiderFaction
faction 05000A01 ModGunnerFaction
script ModQuestScript Quest
function - ToggleControls
param aiOn Int
local ::temp0 Bool
local ::nonevar None
i 15 ::temp0 aiOn 0
i 22 ::temp0 3
i 25 game DisablePlayerControls ::nonevar
i 20 2
i 25 game EnablePlayerControls ::nonevar
i 26 None
script Fragments:Quests:QF_ModQuest_05000800 Quest
type ::Marker_var objectreference
type ::ModOther_var quest
type ::ModRaiderFaction_var faction
type ::ModGunnerFaction_var faction
type ::PlayerFaction_var faction
function - Fragment_Stage_0000_Item_00
local ::temp0 actor
local ::nonevar None
i 25 game GetPlayer ::temp0
i 23 MoveTo ::temp0 ::nonevar ::Marker_var 0.0 0.0 0.0 True
function - Fragment_Stage_0020_Item_00
local ::temp0 actor
local ::nonevar None
i 25 game GetPlayer ::temp0
i 23 MoveTo ::temp0 ::nonevar ::Marker_var 0.0 0.0 0.0 True
i 25 utility Wait ::nonevar 1.5
function - Fragment_Stage_0030_Item_00
local ::nonevar None
i 25 utility Wait ::nonevar 0.25
i 25 Debug Trace ::nonevar "#0badf00d" 0
function - Fragment_Stage_0040_Item_00
local kmyQuest ModQuestScript
local ::nonevar None
i 23 ToggleControls kmyQuest ::nonevar 1
function - Fragment_Stage_0050_Item_00
local kmyQuest ModQuestScript
local ::nonevar None
i 23 ToggleControls kmyQuest ::nonevar 0
function - Fragment_Stage_0060_Item_00
local ::nonevar None
i 23 SetStage ::ModOther_var ::nonevar 10
function - Fragment_Stage_0070_Item_00
local ::nonevar None
i 23 SetEnemy ::ModRaiderFaction_var ::nonevar ::PlayerFaction_var False False
i 23 SetEnemy ::ModGunnerFaction_var ::nonevar ::PlayerFaction_var False False
function - Fragment_Stage_0075_Item_00
local ::nonevar None
i 23 SetEnemy ::ModRaiderFaction_var ::nonevar ::PlayerFaction_var True False
function - Fragment_Stage_0080_Item_00
local ::nonevar None
i 23 SetStage self ::nonevar 90
function - Fragment_Stage_0090_Item_00
local ::nonevar None
i 23 SetStage self ::nonevar 80
function - Fragment_Stage_0100_Item_00
local ::nonevar None
i 23 SetStage self ::nonevar 70
script Fragments:Quests:QF_ModOther_05000900 Quest
function - Fragment_Stage_0010_Item_00
local ::nonevar None
i 25 game FadeOutGame ::nonevar True True 1.0 1.0
fragment 05000800 0 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0000_Item_00
fragment 05000800 20 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0020_Item_00
fragment 05000800 30 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0030_Item_00
fragment 05000800 40 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0040_Item_00
fragment 05000800 50 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0050_Item_00
fragment 05000800 60 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0060_Item_00
fragment 05000800 70 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0070_Item_00
fragment 05000800 75 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0075_Item_00
fragment 05000800 80 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0080_Item_00
fragment 05000800 90 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0090_Item_00
fragment 05000800 100 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0100_Item_00
fragment 05000900 10 Fragments:Quests:QF_ModOther_05000900 - Fragment_Stage_0010_Item_00
)";
	constexpr Form MOD_QUEST = 0x05000800;

	// A .pex written by hand, little-endian, as the game's compiler lays one out.
	struct PexWriter
	{
		std::vector<std::byte> bytes;

		template <class T>
		void Put(T a_value)
		{
			for (std::size_t k = 0; k < sizeof(T); ++k) {
				bytes.push_back(static_cast<std::byte>((static_cast<std::uint64_t>(a_value) >> (8 * k)) & 0xFF));
			}
		}
		void W(std::string_view a_text)
		{
			Put<std::uint16_t>(static_cast<std::uint16_t>(a_text.size()));
			for (const char c : a_text) {
				bytes.push_back(static_cast<std::byte>(c));
			}
		}
		void Ident(std::uint16_t a_string)
		{
			Put<std::uint8_t>(1);
			Put<std::uint16_t>(a_string);
		}
		void Text(std::uint16_t a_string)
		{
			Put<std::uint8_t>(2);
			Put<std::uint16_t>(a_string);
		}
		void Int(std::int32_t a_value)
		{
			Put<std::uint8_t>(3);
			Put<std::uint32_t>(static_cast<std::uint32_t>(a_value));
		}
		void Float(float a_value)
		{
			Put<std::uint8_t>(4);
			Put<std::uint32_t>(std::bit_cast<std::uint32_t>(a_value));
		}
		void Bool(bool a_value)
		{
			Put<std::uint8_t>(5);
			Put<std::uint8_t>(a_value ? 1 : 0);
		}
		void None() { Put<std::uint8_t>(0); }
	};

	// MyScript extends Quest: a variable, a property with a getter and a setter (read past), DoIt in the empty state and
	// in Busy.
	std::vector<std::byte> MadeUpPex()
	{
		const std::vector<std::string_view> strings = { "MyScript", "Quest", "::Count_var", "Int", "Count", "", "DoIt", "aiArg", "::temp0", "actor", "game", "GetPlayer", "MoveTo",
			"Hello", "::nonevar", "None", "Busy" };
		PexWriter w;
		w.Put<std::uint32_t>(0xFA57C0DE);
		w.Put<std::uint8_t>(3);
		w.Put<std::uint8_t>(9);
		w.Put<std::uint16_t>(2);
		w.Put<std::uint64_t>(0);
		w.W("MyScript.psc");
		w.W("someone");
		w.W("somewhere");
		w.Put<std::uint16_t>(static_cast<std::uint16_t>(strings.size()));
		for (const auto s : strings) {
			w.W(s);
		}
		w.Put<std::uint8_t>(1);  // debug info
		w.Put<std::uint64_t>(0);
		w.Put<std::uint16_t>(1);
		w.Put<std::uint16_t>(0);
		w.Put<std::uint16_t>(5);
		w.Put<std::uint16_t>(6);
		w.Put<std::uint8_t>(0);
		w.Put<std::uint16_t>(2);
		w.Put<std::uint16_t>(10);
		w.Put<std::uint16_t>(11);
		w.Put<std::uint16_t>(0);  // property groups
		w.Put<std::uint16_t>(0);  // struct orders
		w.Put<std::uint16_t>(1);  // user flags
		w.Put<std::uint16_t>(4);
		w.Put<std::uint8_t>(1);
		w.Put<std::uint16_t>(1);  // objects
		w.Put<std::uint16_t>(0);
		w.Put<std::uint32_t>(0);
		w.Put<std::uint16_t>(1);
		w.Put<std::uint16_t>(5);
		w.Put<std::uint8_t>(0);
		w.Put<std::uint32_t>(0);
		w.Put<std::uint16_t>(5);
		w.Put<std::uint16_t>(0);  // structs
		w.Put<std::uint16_t>(1);  // variables
		w.Put<std::uint16_t>(2);
		w.Put<std::uint16_t>(3);
		w.Put<std::uint32_t>(0);
		w.Int(7);
		w.Put<std::uint8_t>(0);
		w.Put<std::uint16_t>(1);  // properties
		w.Put<std::uint16_t>(4);
		w.Put<std::uint16_t>(3);
		w.Put<std::uint16_t>(5);
		w.Put<std::uint32_t>(0);
		w.Put<std::uint8_t>(3);  // a getter and a setter
		const auto head = [&](std::uint16_t a_params, std::uint16_t a_locals) {
			w.Put<std::uint16_t>(15);
			w.Put<std::uint16_t>(5);
			w.Put<std::uint32_t>(0);
			w.Put<std::uint8_t>(0);
			w.Put<std::uint16_t>(a_params);
			if (a_params) {
				w.Put<std::uint16_t>(7);
				w.Put<std::uint16_t>(3);
			}
			w.Put<std::uint16_t>(a_locals);
		};
		head(0, 0);
		w.Put<std::uint16_t>(1);
		w.Put<std::uint8_t>(26);
		w.Ident(2);
		head(1, 0);
		w.Put<std::uint16_t>(1);
		w.Put<std::uint8_t>(13);
		w.Ident(2);
		w.Ident(7);
		w.Put<std::uint16_t>(2);  // states
		w.Put<std::uint16_t>(5);
		w.Put<std::uint16_t>(1);
		w.Put<std::uint16_t>(6);
		head(1, 2);
		w.Put<std::uint16_t>(8);
		w.Put<std::uint16_t>(9);
		w.Put<std::uint16_t>(14);
		w.Put<std::uint16_t>(15);
		w.Put<std::uint16_t>(4);  // instructions
		w.Put<std::uint8_t>(25);
		w.Ident(10);
		w.Ident(11);
		w.Ident(8);
		w.Int(0);
		w.Put<std::uint8_t>(23);
		w.Ident(12);
		w.Ident(8);
		w.Ident(14);
		w.Int(2);
		w.Float(0.5f);
		w.Text(13);
		w.Put<std::uint8_t>(15);
		w.Ident(8);
		w.Int(-3);
		w.Bool(true);
		w.Put<std::uint8_t>(26);
		w.None();
		w.Put<std::uint16_t>(16);
		w.Put<std::uint16_t>(1);
		w.Put<std::uint16_t>(6);
		head(0, 0);
		w.Put<std::uint16_t>(1);
		w.Put<std::uint8_t>(0);
		return w.bytes;
	}
}

TEST("quest classifier: the recorded facts read, and every stage's verdict is questscan's, word for word")
{
	const auto fixture = Committed();
	REQUIRE(fixture);
	REQUIRE(fixture->verdicts.size() >= 15);
	std::size_t differ = 0;
	Judge(*fixture, differ, 20);
	CHECK(differ == 0);
}

TEST("quest classifier: the recorded stages' verdicts are today's hand rows, but for the hand-tuned waits and MS01's stage 0")
{
	const auto fixture = Committed();
	REQUIRE(fixture);
	std::size_t differ = 0;
	const auto  verdicts = Judge(*fixture, differ, 0);
	const auto  against = Compare(*fixture, verdicts);
	Report("the recorded stages", against);
	// The only disagreements: three waits tuned by hand on the rig after the scan (MQ202 300 and MQ203 10, the memory
	// lounger's 10 s; MQ302Min 1600, the scene's lines before the relay's move): the walk finds no Utility.Wait there.
	const std::vector<std::string> expected = {
		"00 0229E9 stage 300: wait 100 by hand, 0 derived",
		"00 0229EA stage 10: wait 100 by hand, 0 derived",
		"00 10C64A stage 1600: wait 200 by hand, 0 derived",
	};
	CHECK(against.differences == expected);
	for (const auto& d : against.differences) {
		if (std::ranges::find(expected, d) == expected.end()) {
			Test::Fail(__FILE__, __LINE__, d);
		}
	}
	CHECK(against.movesHandOnly == 0 && against.movesDerivedOnly == 0);
	CHECK(against.hostileHandOnly == 0 && against.hostileDerivedOnly == 0);
	CHECK(against.movesBoth >= 7);
	CHECK(against.hostileBoth >= 8);
	// MS01's 0 moves the player to its start marker, as its hand row says; the scan's rule leaves a stage 0 that is no
	// start-up stage out of the tables (a quickstart's way), and the verdict says so: that row was added by hand.
	Classifier classifier{ fixture->world };
	const auto ms01 = classifier.Judge(0x000229F6, 0);
	CHECK(ms01.leftOut);
	CHECK(ms01.moves && ms01.moves->ends_with("MoveTo MS01StartMarker"));
	CHECK(ms01.wait == 20);
	CHECK(!classifier.Judge(0x000229F6, 40).leftOut);
}

TEST("quest classifier: the Combat Zone's 200 turns both its factions on the player through its 250, the second with the first")
{
	const auto fixture = Committed();
	REQUIRE(fixture);
	Classifier classifier{ fixture->world };
	const auto v = classifier.Judge(0x0002074B, 200);
	REQUIRE(v.hostileChain);
	CHECK(v.hostileChain->starts_with("250 -> "));
	REQUIRE(v.hostile.size() == 2);
	CHECK(v.hostile[0].faction == 0x00117D52 && v.hostile[0].how == QuestClassifier::HostileHow::kProperty);
	CHECK(v.hostile[1].faction == 0x00247303 && v.hostile[1].how == QuestClassifier::HostileHow::kWithFirst);
	CHECK(v.hostile[0].call == QuestClassifier::HostileCall::kSetEnemy);
	CHECK(v.wait == 10);
	CHECK(!v.moves);
	// its 100 puts Tommy's fighters on the player's side: no faction turned on them
	CHECK(classifier.Judge(0x0002074B, 100).hostile.empty());
	// Sierra Petrovita's 10 (Nuka-World) puts her into Fallout4.esm's PlayerEnemyFaction
	const auto sierra = classifier.Judge(0x03035790, 10);
	REQUIRE(sierra.hostile.size() == 1);
	CHECK(sierra.hostile[0].faction == 0x00106C2F && sierra.hostile[0].call == QuestClassifier::HostileCall::kAddToFaction);
}

TEST("quest classifier: MQ202's 300 moves the player through MQ203 10's script, and its 200 through the lounger's scene")
{
	const auto fixture = Committed();
	REQUIRE(fixture);
	Classifier classifier{ fixture->world };
	CHECK(classifier.Judge(0x000229E9, 300).moves == "MQ203 10 -> mq203script.StartQuest -> MQ203Script.StartQuest: FadeOutGame");
	const auto lounger = classifier.Judge(0x000229E9, 200).moves;
	CHECK(lounger && lounger->starts_with("the scene MQ202_010_MemoryLounger -> MQ202 300 -> "));
	CHECK(classifier.Judge(0x000229E9, 160).moves.value_or("").ends_with(": DisablePlayerControls"));
	CHECK(classifier.Judge(0x0010C64A, 1600).moves.value_or("").ends_with(": MoveTo PlayerRelayMarker"));
	// a quest the facts don't hold gets nothing
	const auto none = classifier.Judge(0x00ABCDEF, 10);
	CHECK(!none.moves && !none.hostileChain && none.wait == 0);
}

TEST("quest classifier: a mod's stage that moves the player, by its own fragment or a stage of another quest it sets")
{
	const auto moves = JudgeOne(MOD, MOD_QUEST, 20);
	CHECK(moves.moves == "Fragments:Quests:QF_ModQuest_05000800.Fragment_Stage_0020_Item_00: MoveTo Marker");
	CHECK(moves.wait == 35);  // 1.5 s waited, 2 s for the player's MoveTo
	CHECK(JudgeOne(MOD, MOD_QUEST, 60).moves == "ModOther 10 -> Fragments:Quests:QF_ModOther_05000900.Fragment_Stage_0010_Item_00: FadeOutGame");
	const auto waits = JudgeOne(MOD, MOD_QUEST, 30);
	CHECK(!waits.moves);
	CHECK(waits.wait == 2);  // 0.25 s, to the nearest tenth, half to even as .NET rounds
	// stage 0 is no start-up stage (10 is): left out, as a developer's quickstart would be, though it moves the player
	const auto zero = JudgeOne(MOD, MOD_QUEST, 0);
	CHECK(zero.leftOut && zero.moves);
	CHECK(!JudgeOne(MOD, MOD_QUEST, 20).leftOut);
}

TEST("quest classifier: a call's literal argument decides its branch: ToggleControls(0) takes the controls, (1) gives them back")
{
	CHECK(JudgeOne(MOD, MOD_QUEST, 50).moves == "ModQuestScript.ToggleControls -> ModQuestScript.ToggleControls: DisablePlayerControls");
	CHECK(!JudgeOne(MOD, MOD_QUEST, 40).moves);
}

TEST("quest classifier: a mod's stage that turns factions on the player: the first by its property, the next by its editor ID")
{
	const auto v = JudgeOne(MOD, MOD_QUEST, 70);
	REQUIRE(v.hostileChain);
	CHECK(*v.hostileChain == "Fragments:Quests:QF_ModQuest_05000800.Fragment_Stage_0070_Item_00: SetEnemy ModRaiderFaction PlayerFaction");
	REQUIRE(v.hostile.size() == 2);
	CHECK(QuestClassifier::RowText(v.hostile[0]) == "05000A00 kSetEnemy property");
	CHECK(QuestClassifier::RowText(v.hostile[1]) == "05000A01 kSetEnemy as-well");
	// made neutral to the player instead (SetEnemy's True): no hostility
	CHECK(!JudgeOne(MOD, MOD_QUEST, 75).hostileChain);
	// through its own stage it sets: 100 sets 70
	const auto through = JudgeOne(MOD, MOD_QUEST, 100);
	CHECK(through.hostileChain && through.hostileChain->starts_with("70 -> "));
	CHECK(through.hostile.size() == 2);
}

TEST("quest classifier: stages that set each other end the walk, with nothing found")
{
	const auto v = JudgeOne(MOD, MOD_QUEST, 80);
	CHECK(!v.moves && !v.hostileChain && v.wait == 0);
}

TEST("quest classifier: a facts file that is wrong says which line")
{
	std::string error;
	CHECK(!QuestFacts::Parse("quest 1 2 3", error) && error.starts_with("line 1"));
	CHECK(!QuestFacts::Parse("facts 1\nquest 0500080 X", error) && error.starts_with("line 2"));
	CHECK(!QuestFacts::Parse("facts 1\nfragment 05000800 10 NoScript - F", error) && error.starts_with("line 2"));
	CHECK(!QuestFacts::Parse("facts 1\nverdict 0 000001 10\nwait 3", error) && error.contains("no end"));
	CHECK(QuestFacts::Parse("facts 1\n# nothing\n", error));
}

TEST("pex reader: a made-up script reads into its object, its functions in each state and their code, as questscan reads it")
{
	const auto  bytes = MadeUpPex();
	std::string error;
	const auto  script = Pex::Read(bytes, &error);
	REQUIRE(script);
	REQUIRE(script->objects.size() == 1);
	CHECK(script->objects[0].name == "MyScript" && script->objects[0].parent == "Quest");
	CHECK(script->objects[0].types == (std::vector<std::pair<std::string, std::string>>{ { "::Count_var", "Int" }, { "Count", "Int" } }));
	REQUIRE(script->functions.size() == 2);  // the property's getter and setter are read past
	const auto& f = script->functions[0];
	CHECK(f.object == "MyScript" && f.state.empty() && f.name == "DoIt");
	CHECK(f.params == std::vector<std::string>{ "aiArg" });
	CHECK(f.types.size() == 3);
	REQUIRE(f.code.size() == 4);
	CHECK(f.code[0].op == Pex::kCallStatic && f.code[0].args == (std::vector<std::string>{ "game", "GetPlayer", "::temp0" }));
	CHECK(f.code[1].op == Pex::kCallMethod && f.code[1].args == (std::vector<std::string>{ "MoveTo", "::temp0", "::nonevar", "0.5", "\"Hello\"" }));
	CHECK(f.code[2].args == (std::vector<std::string>{ "::temp0", "-3", "True" }));
	CHECK(f.code[3].op == Pex::kReturn && f.code[3].args == std::vector<std::string>{ "None" });
	CHECK(script->functions[1].state == "Busy" && script->functions[1].code.size() == 1 && script->functions[1].code[0].args.empty());
	// as the fixture keeps it: a string only as its hash, case ignored
	const auto reduced = QuestFacts::Reduce(f.code[1]);
	CHECK(reduced.args.size() == 5 && reduced.args[4] == QuestFacts::HashString("\"HELLO\"") && reduced.args[4].starts_with("\"#"));
	CHECK(QuestFacts::Reduce(Pex::Instr{ 1, { "::temp1", "a", "b" } }).args == std::vector<std::string>{ "::temp1" });
	// cut short, or not a .pex at all
	CHECK(!Pex::Read(std::span{ bytes }.first(bytes.size() - 3), &error) && !error.empty());
	auto wrong = bytes;
	wrong[0] = std::byte{ 0 };
	CHECK(!Pex::Read(wrong, &error));
}

TEST("pex reader: floats are written as .NET Framework's float.ToString() writes them")
{
	CHECK(Pex::FloatText(0.5f) == "0.5");
	CHECK(Pex::FloatText(2.0f) == "2");
	CHECK(Pex::FloatText(0.1f) == "0.1");
	CHECK(Pex::FloatText(-1.25f) == "-1.25");
	CHECK(Pex::FloatText(0.0001f) == "0.0001");
	CHECK(Pex::FloatText(0.00001f) == "1E-05");
	CHECK(Pex::FloatText(1234567.0f) == "1234567");
	CHECK(Pex::FloatText(12345678.0f) == "1.234568E+07");
	CHECK(Pex::FloatText(-0.0f) == "0");
}

TEST("quest classifier: every shared quest's stage (F4MP_QUESTFACTS, questscan -Facts -Quests all) is questscan's verdict; how it stands against the hand rows")
{
	const auto file = Env("F4MP_QUESTFACTS");
	if (!file) {
		Test::Print("  F4MP_QUESTFACTS not set: skipped\n");
		return;
	}
	const auto fixture = Load(*file);
	REQUIRE(fixture);
	std::size_t differ = 0;
	const auto  verdicts = Judge(*fixture, differ, 20);
	Test::Print("  %zu stages judged, %zu differ from questscan\n", verdicts.size(), differ);
	CHECK(differ == 0);
	const auto against = Compare(*fixture, verdicts);
	Report("every shared quest's stage", against);
	for (std::size_t k = 0; k < against.differences.size() && k < 40; ++k) {
		Test::Print("    %s\n", against.differences[k].c_str());
	}
}

TEST("pex reader: the game's scripts (F4MP_QUESTFACTS_PEX, questscan -Facts -PexOut) read as questscan read them")
{
	const auto folder = Env("F4MP_QUESTFACTS_PEX");
	if (!folder) {
		Test::Print("  F4MP_QUESTFACTS_PEX not set: skipped\n");
		return;
	}
	const auto facts = Env("F4MP_QUESTFACTS");  // the facts the .pex were taken out with: the committed ones if not set
	const auto fixture = facts ? Load(*facts) : Committed();
	REQUIRE(fixture);
	std::size_t scripts = 0, functions = 0;
	for (const auto& entry : std::filesystem::directory_iterator{ *folder }) {
		if (entry.path().extension() != ".pex") {
			continue;
		}
		const auto  text = SourceTree::Read(entry.path());
		std::string error;
		const auto  script = Pex::Read(std::as_bytes(std::span{ text }), &error);
		if (!script) {
			Test::Fail(__FILE__, __LINE__, std::format("{}: {}", entry.path().filename().string(), error));
			continue;
		}
		for (const auto& obj : script->objects) {
			const auto* recorded = fixture->world.ScriptOf(obj.name);
			if (!recorded) {
				continue;
			}
			++scripts;
			CHECK(QuestFacts::Same(recorded->parent, obj.parent));
			for (const auto* f : recorded->functions) {
				const auto read = std::ranges::find_if(script->functions, [&](const Pex::Function& g) { return QuestFacts::Same(g.object, obj.name) && QuestFacts::Same(g.state, f->state) && QuestFacts::Same(g.name, f->name); });
				if (read == script->functions.end()) {
					Test::Fail(__FILE__, __LINE__, std::format("{}.{}: not read", obj.name, f->name));
					continue;
				}
				++functions;
				std::vector<std::string> code, expected;
				for (const auto& i : read->code) {
					const auto r = QuestFacts::Reduce(i);
					code.push_back(std::format("{} {}", r.op, [&] { std::string s; for (const auto& a : r.args) { s += a + " "; } return s; }()));
				}
				for (const auto& i : f->code) {
					expected.push_back(std::format("{} {}", i.op, [&] { std::string s; for (const auto& a : i.args) { s += a + " "; } return s; }()));
				}
				if (code != expected || read->params != f->params) {
					Test::Fail(__FILE__, __LINE__, std::format("{}.{}: read otherwise than questscan read it", obj.name, f->name));
				}
			}
		}
	}
	Test::Print("  %zu scripts, %zu functions read as questscan read them\n", scripts, functions);
	CHECK(scripts > 0);
}
