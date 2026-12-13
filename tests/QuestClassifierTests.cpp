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
// Its rules, on small made-up quests written for these tests (what a mod's quest looks like to it), and the .pex reader on
// a made-up script. Today's hand rows: questscan's verdicts on a few base-game stages (tests/data/QuestVerdicts.txt, the
// calls each stage reaches and the verdicts, no script code) are src/game/StageRules.h's kMoves, wait and HOSTILE rows,
// but for the waits tuned by hand on the rig. And parity, where the game is installed: questscan records the facts its walk
// reads of every shared quest's stage from the game's own files into the build folder (never the repository: they hold
// the game's script code), and every verdict of the C++ walk on them must be questscan's, word for word; the .pex reader
// must read those scripts as questscan does. Without the game (CI, Linux) that test says so and passes.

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
		return Load(*root / "tests" / "data" / "QuestVerdicts.txt");
	}

	std::vector<std::string> Rows(const Verdict& a_verdict)
	{
		std::vector<std::string> rows;
		for (const auto& row : a_verdict.hostile) {
			rows.push_back(QuestClassifier::RowText(row));
		}
		return rows;
	}

	std::string Where(Form a_quest, int a_stage) { return std::format("{:02X} {:06X} stage {}", a_quest >> 24, a_quest & 0xFFFFFF, a_stage); }

	// A stage's verdict as the hand rows are compared with it, whichever side judged it.
	struct Judged
	{
		Form                            quest = 0;
		int                             stage = 0;
		std::optional<std::string>      moves;
		int                             wait = 0;
		std::set<std::tuple<Form, int>> hostile;  // faction, StageRules::HostileCall
	};

	int CallNumber(std::string_view a_name)
	{
		for (const auto call : { QuestClassifier::HostileCall::kSetEnemy, QuestClassifier::HostileCall::kSetPlayerEnemy, QuestClassifier::HostileCall::kAddToFaction }) {
			if (QuestClassifier::CallName(call) == a_name) {
				return static_cast<int>(call);
			}
		}
		return -1;
	}

	Judged FromRecorded(const QuestFacts::Recorded& a_r)
	{
		Judged j{ a_r.quest, a_r.stage, a_r.moves, a_r.wait };
		for (const auto& row : a_r.hostile) {
			const auto space = row.find(' ');
			const auto how = row.find(' ', space + 1);
			j.hostile.emplace(static_cast<Form>(std::stoul(row.substr(0, space), nullptr, 16)), CallNumber(row.substr(space + 1, how - space - 1)));
		}
		return j;
	}

	Judged FromVerdict(Form a_quest, int a_stage, const Verdict& a_v)
	{
		Judged j{ a_quest, a_stage, a_v.moves, a_v.wait };
		for (const auto& row : a_v.hostile) {
			j.hostile.emplace(row.faction, static_cast<int>(row.call));
		}
		return j;
	}

	// How verdicts stand against today's hand rows (StageRules.h RULES and HOSTILE).
	struct Against
	{
		std::size_t              stages = 0;
		std::size_t              movesBoth = 0, movesDerivedOnly = 0, movesHandOnly = 0;
		std::size_t              waitsSame = 0, waitsDiffer = 0;  // of the stages with a RULES row or a derived wait
		std::size_t              hostileBoth = 0, hostileDerivedOnly = 0, hostileHandOnly = 0;
		std::vector<std::string> differences;
	};

	Against Compare(const std::vector<Judged>& a_judged)
	{
		Against against;
		for (const auto& j : a_judged) {
			const auto file = static_cast<std::uint8_t>(j.quest >> 24);
			const auto quest = j.quest & 0xFFFFFF;
			if (file > 3) {
				continue;  // not a master's: no hand rows
			}
			++against.stages;
			const auto  where = Where(j.quest, j.stage);
			const auto* rule = StageRules::Find(static_cast<StageRules::File>(file), quest, static_cast<std::uint16_t>(j.stage));
			const bool  handMoves = rule && (rule->flags & StageRules::kMoves);
			if (handMoves && j.moves) {
				++against.movesBoth;
			} else if (j.moves) {
				++against.movesDerivedOnly;
				against.differences.push_back(std::format("{}: moves derived only ({})", where, *j.moves));
			} else if (handMoves) {
				++against.movesHandOnly;
				against.differences.push_back(std::format("{}: moves by hand only", where));
			}
			const int handWait = rule ? rule->wait : 0;
			if (rule || j.wait) {
				if (handWait == j.wait) {
					++against.waitsSame;
				} else {
					++against.waitsDiffer;
					against.differences.push_back(std::format("{}: wait {} by hand, {} derived", where, handWait, j.wait));
				}
			}
			std::set<std::tuple<Form, int>> hand;
			for (const auto& h : StageRules::HOSTILE) {
				if (h.file == file && h.quest == quest && h.stage == j.stage) {
					hand.emplace(static_cast<Form>(h.factionFile) << 24 | h.faction, static_cast<int>(h.call));
				}
			}
			for (const auto& row : j.hostile) {
				if (hand.contains(row)) {
					++against.hostileBoth;
				} else {
					++against.hostileDerivedOnly;
					against.differences.push_back(std::format("{}: hostile {:08X} derived only", where, std::get<0>(row)));
				}
			}
			for (const auto& row : hand) {
				if (!j.hostile.contains(row)) {
					++against.hostileHandOnly;
					against.differences.push_back(std::format("{}: hostile {:08X} by hand only", where, std::get<0>(row)));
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

	// A mod's quest as the walk sees it, made up for these tests in the facts format: ModQuest (05000800) with its own
	// script and fragments, ModOther (05000900) whose stage 10 fades the screen out, a scene of ModQuest's, and two
	// factions of the mod's.
	constexpr std::string_view MOD = R"(facts 1
quest 05000800 ModQuest 2 0000 10
quest 05000900 ModOther 2 0000 -
prop 05000800 ModRaiderFaction 05000A00
prop 05000800 ModScene 05000B00
faction 05000A00 ModRaiderFaction
faction 05000A01 ModGunnerFaction
scene 05000B00 ModScene 05000800 - 110
script ModQuestScript Quest
type ::ModRaiderFaction_var faction
type ::ModGunnerFaction_var faction
type ::PlayerFaction_var faction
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
function - TurnOn
param akFaction Faction
local ::nonevar None
i 23 SetEnemy akFaction ::nonevar ::PlayerFaction_var False False
function - Riot
local ::nonevar None
i 23 SetEnemy ::ModRaiderFaction_var ::nonevar ::PlayerFaction_var False False
i 23 SetEnemy ::ModGunnerFaction_var ::nonevar ::PlayerFaction_var False False
script Fragments:Quests:QF_ModQuest_05000800 Quest
type ::Marker_var objectreference
type ::ModOther_var quest
type ::ModScene_var scene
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
function - Fragment_Stage_0110_Item_00
local ::temp0 actor
local ::nonevar None
i 25 game GetPlayer ::temp0
i 23 MoveTo ::temp0 ::nonevar ::Marker_var
function - Fragment_Stage_0115_Item_00
local ::nonevar None
i 23 Start ::ModScene_var ::nonevar
function - Fragment_Stage_0120_Item_00
local kmyQuest ModQuestScript
local ::nonevar None
i 23 TurnOn kmyQuest ::nonevar ::ModRaiderFaction_var
function - Fragment_Stage_0130_Item_00
local kmyQuest ModQuestScript
local ::temp0 Bool
local ::nonevar None
i 23 IsReady kmyQuest ::temp0
i 22 ::temp0 2
i 23 Riot kmyQuest ::nonevar
i 26 None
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
fragment 05000800 110 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0110_Item_00
fragment 05000800 115 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0115_Item_00
fragment 05000800 120 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0120_Item_00
fragment 05000800 130 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0130_Item_00
fragment 05000900 10 Fragments:Quests:QF_ModOther_05000900 - Fragment_Stage_0010_Item_00
)";
	constexpr Form MOD_QUEST = 0x05000800;

	// The full facts of every shared quest's stage, recorded by questscan (-Facts -Quests all) from the installed game into
	// the build folder, with the .pex it read; again when tools/questscan.cs is newer than them or F4MP_QUESTFACTS_RERECORD
	// is set. None (a_why says why) without Windows or the game: its Data folder is F4MP_FO4_DATA's, or Steam's default.
	struct LocalFacts
	{
		std::filesystem::path facts;
		std::filesystem::path pex;
	};

	std::optional<LocalFacts> RecordLocal(std::string& a_why)
	{
#ifndef _WIN32
		a_why = "not on Windows";
		return std::nullopt;
#else
		static std::optional<LocalFacts> recorded;
		static std::string               why;
		static bool                      tried = false;
		if (tried) {
			a_why = why;
			return recorded;
		}
		tried = true;
		const auto root = SourceTree::Root();
		const std::filesystem::path data = Env("F4MP_FO4_DATA").value_or(R"(C:\Program Files (x86)\Steam\steamapps\common\Fallout 4\Data)");
		std::error_code             ec;
		if (!root) {
			a_why = why = "the repository was not found";
			return std::nullopt;
		}
		if (!std::filesystem::exists(data / "Fallout4.esm", ec)) {
			a_why = why = std::format("no Fallout 4 at {} (set F4MP_FO4_DATA to its Data folder)", data.string());
			return std::nullopt;
		}
		const auto dir = *root / "build" / "questfacts";
		const auto cs = *root / "tools" / "questscan.cs";
		LocalFacts out{ dir / "QuestFacts.txt", dir / "pex" };
		const bool fresh = std::filesystem::exists(out.facts, ec) && std::filesystem::last_write_time(out.facts, ec) > std::filesystem::last_write_time(cs, ec) &&
		                   !Env("F4MP_QUESTFACTS_RERECORD");
		if (!fresh) {
			std::filesystem::create_directories(dir, ec);
			const auto quote = [](const std::filesystem::path& a_path) {
				std::string text = "'";
				for (const char c : a_path.string()) {
					text += c == '\'' ? std::string{ "''" } : std::string{ c };
				}
				return text + "'";
			};
			const auto script = std::format(
				"$ErrorActionPreference = 'Stop'; Add-Type -TypeDefinition (Get-Content -Raw {}) -ReferencedAssemblies System.Core -Language CSharp; "
				"$t = [FactScan]::Run({}, [string[]]@('all'), {}, $true); [IO.File]::WriteAllText({}, $t); Move-Item -Force {} {}",
				quote(cs), quote(data), quote(out.pex), quote(dir / "QuestFacts.tmp"), quote(dir / "QuestFacts.tmp"), quote(out.facts));
			// -EncodedCommand: the script as UTF-16LE in base64, so nothing in it needs quoting for the command line
			std::string bytes;
			for (const char c : script) {
				bytes += c;
				bytes += '\0';
			}
			static constexpr char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
			std::string           encoded;
			for (std::size_t k = 0; k < bytes.size(); k += 3) {
				const std::uint32_t n = static_cast<std::uint8_t>(bytes[k]) << 16 | (k + 1 < bytes.size() ? static_cast<std::uint8_t>(bytes[k + 1]) << 8 : 0) |
				                        (k + 2 < bytes.size() ? static_cast<std::uint8_t>(bytes[k + 2]) : 0);
				encoded += B64[n >> 18 & 63];
				encoded += B64[n >> 12 & 63];
				encoded += k + 1 < bytes.size() ? B64[n >> 6 & 63] : '=';
				encoded += k + 2 < bytes.size() ? B64[n & 63] : '=';
			}
			Test::Print("  recording the game's quest facts into %s (questscan -Facts -Quests all)\n", dir.string().c_str());
			const auto command = "powershell -NoProfile -NonInteractive -EncodedCommand " + encoded + " > \"" + (dir / "record.log").string() + "\" 2>&1";
			if (std::system(command.c_str()) != 0 || !std::filesystem::exists(out.facts, ec)) {
				Test::Fail(__FILE__, __LINE__, std::format("questscan -Facts failed: see {}", (dir / "record.log").string()));
				a_why = why = "the recording failed";
				return std::nullopt;
			}
		}
		recorded = out;
		return recorded;
#endif
	}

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

TEST("quest classifier: questscan's verdicts on the recorded base-game stages are today's hand rows, but for the hand-tuned waits")
{
	const auto fixture = Committed();
	REQUIRE(fixture);
	REQUIRE(fixture->verdicts.size() >= 16);
	std::vector<Judged> judged;
	for (const auto& r : fixture->verdicts) {
		judged.push_back(FromRecorded(r));
	}
	const auto against = Compare(judged);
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
	CHECK(against.movesBoth >= 7);
	CHECK(against.hostileBoth >= 12);
}

TEST("quest classifier: each hand HOSTILE row of a recorded stage turns a faction that a call the stage reaches touches")
{
	const auto fixture = Committed();
	REQUIRE(fixture);
	std::size_t rows = 0;
	for (const auto& r : fixture->verdicts) {
		for (const auto& h : StageRules::HOSTILE) {
			if (h.file != r.quest >> 24 || h.quest != (r.quest & 0xFFFFFF) || h.stage != r.stage) {
				continue;
			}
			++rows;
			const auto faction = std::format("{:08X}", static_cast<Form>(h.factionFile) << 24 | h.faction);
			const bool touched = std::ranges::any_of(r.calls, [&](const std::string& c) {
				return (c.starts_with("SetEnemy ") || c.starts_with("SetPlayerEnemy ") || c.starts_with("AddToFaction ")) && c.contains(faction);
			});
			if (!touched) {
				Test::Fail(__FILE__, __LINE__, std::format("{}: no call reached touches {}", Where(r.quest, r.stage), faction));
			}
		}
		CHECK(!r.calls.empty());
	}
	CHECK(rows >= 12);
}

TEST("quest classifier: the recorded verdicts say how: the Combat Zone's second faction with the first, Sierra's AddToFaction, MQ202 through MQ203's script")
{
	const auto fixture = Committed();
	REQUIRE(fixture);
	const auto find = [&](Form a_quest, int a_stage) -> const QuestFacts::Recorded& {
		const auto it = std::ranges::find_if(fixture->verdicts, [&](const QuestFacts::Recorded& r) { return r.quest == a_quest && r.stage == a_stage; });
		if (it == fixture->verdicts.end()) {
			Test::Fail(__FILE__, __LINE__, std::format("{} not recorded", Where(a_quest, a_stage)));
			throw Test::Abort{};
		}
		return *it;
	};
	const auto& cz = find(0x0002074B, 200);
	CHECK(cz.hostileChain && cz.hostileChain->starts_with("250 -> "));
	CHECK(cz.hostile == (std::vector<std::string>{ "00117D52 kSetEnemy property", "00247303 kSetEnemy with-first" }));
	CHECK(cz.wait == 10 && !cz.moves);
	CHECK(find(0x0002074B, 100).hostile.empty());
	CHECK(find(0x03035790, 10).hostile == std::vector<std::string>{ "00106C2F kAddToFaction property" });
	CHECK(find(0x000229E9, 300).moves == "MQ203 10 -> mq203script.StartQuest -> MQ203Script.StartQuest: FadeOutGame");
	CHECK(find(0x000229E9, 200).moves.value_or("").starts_with("the scene MQ202_010_MemoryLounger -> MQ202 300 -> "));
	CHECK(find(0x03027704, 20).hostile.size() == 4);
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


TEST("quest classifier: a mod's stage that starts a scene moves the player when a stage the scene sets does")
{
	CHECK(JudgeOne(MOD, MOD_QUEST, 115).moves ==
		  "the scene ModScene -> ModQuest 110 -> Fragments:Quests:QF_ModQuest_05000800.Fragment_Stage_0110_Item_00: MoveTo Marker");
}

TEST("quest classifier: a faction a mod's stage passes to its script's function is found by the argument")
{
	const auto v = JudgeOne(MOD, MOD_QUEST, 120);
	CHECK(v.hostileChain == "ModQuestScript.TurnOn -> ModQuestScript.TurnOn: SetEnemy akFaction PlayerFaction");
	REQUIRE(v.hostile.size() == 1);
	CHECK(QuestClassifier::RowText(v.hostile[0]) == "05000A00 kSetEnemy argument");
}

TEST("quest classifier: a second faction turned only where the first is, in a function a stage may call, comes with the first")
{
	const auto v = JudgeOne(MOD, MOD_QUEST, 130);
	REQUIRE(v.hostile.size() == 2);
	CHECK(QuestClassifier::RowText(v.hostile[0]) == "05000A00 kSetEnemy property");
	CHECK(QuestClassifier::RowText(v.hostile[1]) == "05000A01 kSetEnemy with-first");
}

TEST("quest classifier: on the installed game's every shared quest stage, each verdict is questscan's, word for word (skipped without the game)")
{
	std::string why;
	const auto  local = RecordLocal(why);
	if (!local) {
		Test::Print("  skipped: %s\n", why.c_str());
		return;
	}
	const auto fixture = Load(local->facts);
	REQUIRE(fixture);
	REQUIRE(fixture->verdicts.size() > 1000);
	Classifier          classifier{ fixture->world };  // one, judging in questscan's order: the walk's caches make some chains depend on it
	std::vector<Judged> judged;
	std::size_t         differ = 0;
	for (const auto& r : fixture->verdicts) {
		const auto v = classifier.Judge(r.quest, r.stage);
		const auto rows = Rows(v);
		if (v.moves != r.moves || v.wait != r.wait || v.hostileChain != r.hostileChain || rows != r.hostile) {
			if (++differ <= 20) {
				Test::Fail(__FILE__, __LINE__, std::format("{}: questscan says moves '{}' wait {} hostile '{}' ({} rows), the classifier moves '{}' wait {} hostile '{}' ({} rows)",
					Where(r.quest, r.stage), r.moves.value_or("-"), r.wait, r.hostileChain.value_or("-"), r.hostile.size(), v.moves.value_or("-"), v.wait, v.hostileChain.value_or("-"), rows.size()));
			}
		}
		judged.push_back(FromVerdict(r.quest, r.stage, v));
	}
	Test::Print("  %zu stages judged, %zu differ from questscan\n", judged.size(), differ);
	CHECK(differ == 0);
	Report("every shared quest's stage", Compare(judged));
	// MS01's 0 moves the player to its start marker, as its hand row says; the scan's rule leaves a stage 0 that is no
	// start-up stage out of the tables (a quickstart's way), and the verdict says so: that row was added by hand.
	Classifier fresh{ fixture->world };
	const auto ms01 = fresh.Judge(0x000229F6, 0);
	CHECK(ms01.leftOut && ms01.moves);
	CHECK(!fresh.Judge(0x000229F6, 40).leftOut);
}

TEST("pex reader: the installed game's scripts the walk reads are read as questscan read them (skipped without the game)")
{
	std::string why;
	const auto  local = RecordLocal(why);
	if (!local) {
		Test::Print("  skipped: %s\n", why.c_str());
		return;
	}
	const auto fixture = Load(local->facts);
	REQUIRE(fixture);
	std::size_t scripts = 0, functions = 0;
	const auto  text = [](const Pex::Instr& a_i) {
		auto line = std::to_string(a_i.op);
		for (const auto& a : a_i.args) {
			line += " " + a;
		}
		return line;
	};
	for (const auto& entry : std::filesystem::directory_iterator{ local->pex }) {
		if (entry.path().extension() != ".pex") {
			continue;
		}
		const auto  bytes = SourceTree::Read(entry.path());
		std::string error;
		const auto  script = Pex::Read(std::as_bytes(std::span{ bytes }), &error);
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
				const auto read = std::ranges::find_if(script->functions, [&](const Pex::Function& g) {
					return QuestFacts::Same(g.object, obj.name) && QuestFacts::Same(g.state, f->state) && QuestFacts::Same(g.name, f->name);
				});
				if (read == script->functions.end()) {
					Test::Fail(__FILE__, __LINE__, std::format("{}.{}: not read", obj.name, f->name));
					continue;
				}
				++functions;
				bool same = read->params == f->params && read->code.size() == f->code.size();
				for (std::size_t k = 0; same && k < f->code.size(); ++k) {
					same = text(QuestFacts::Reduce(read->code[k])) == text(f->code[k]);
				}
				if (!same) {
					Test::Fail(__FILE__, __LINE__, std::format("{}.{}: read otherwise than questscan read it", obj.name, f->name));
				}
			}
		}
	}
	Test::Print("  %zu scripts, %zu functions read as questscan read them\n", scripts, functions);
	CHECK(scripts > 100);
}
