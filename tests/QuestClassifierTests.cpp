#include "Test.h"

#include "SourceTree.h"
#include "game/StageRules.h"

#include "PexReader.h"
#include "QuestClassifier.h"
#include "QuestFacts.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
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
	// script and fragments, ModOther (05000900) whose start-up stage 10 fades the screen out, a script of free functions
	// (ModUtil) and one extending ModQuest's (ModChildScript), a scene of ModQuest's, and two
	// factions of the mod's.
	constexpr std::string_view MOD = R"(facts 1
quest 05000800 ModQuest 2 0000 10
quest 05000900 ModOther 2 0000 10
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
script ModChildScript ModQuestScript
function - Calm
local ::nonevar None
i 24 ToggleControls ::nonevar 0
script ModUtil -
function - Hide
local ::nonevar None
i 25 game DisablePlayerControls ::nonevar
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
function - Fragment_Stage_0140_Item_00
local ::nonevar None
i 23 SetEnemy ::ModGunnerFaction_var ::nonevar ::PlayerFaction_var False False
function - Fragment_Stage_0150_Item_00
local ::nonevar None
i 23 Start ::ModOther_var ::nonevar
function - Fragment_Stage_0160_Item_00
local ::nonevar None
i 25 ModUtil Hide ::nonevar
function - Fragment_Stage_0170_Item_00
local kmyChild ModChildScript
local ::nonevar None
i 23 Calm kmyChild ::nonevar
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
fragment 05000800 140 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0140_Item_00
fragment 05000800 150 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0150_Item_00
fragment 05000800 160 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0160_Item_00
fragment 05000800 170 Fragments:Quests:QF_ModQuest_05000800 - Fragment_Stage_0170_Item_00
fragment 05000900 10 Fragments:Quests:QF_ModOther_05000900 - Fragment_Stage_0010_Item_00
)";
	constexpr Form MOD_QUEST = 0x05000800;

	// The full facts of every shared quest's stage, recorded by questscan (-Facts -Quests all) from the installed game into
	// the build folder, with the .pex it read; again when tools/questscan.cs is newer than them or F4MP_QUESTFACTS_RERECORD
	// is set. None (a_why says why) without Windows or the game with its four masters: its Data folder is F4MP_FO4_DATA's, else
	// questscan.ps1's default, else Steam's.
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
		std::error_code ec;
		if (!root) {
			a_why = why = "the repository was not found";
			return std::nullopt;
		}
		// questscan reads the four masters and their scripts' archives (GearScan.MASTERS): every one must be there
		static constexpr std::string_view MASTERS[] = { "Fallout4.esm", "Fallout4 - Misc.ba2", "DLCCoast.esm", "DLCCoast - Main.ba2", "DLCRobot.esm",
			"DLCRobot - Main.ba2", "DLCNukaWorld.esm", "DLCNukaWorld - Main.ba2" };
		const auto missing = [&](const std::filesystem::path& a_data) -> std::optional<std::string_view> {
			for (const auto file : MASTERS) {
				if (!std::filesystem::exists(a_data / file, ec)) {
					return file;
				}
			}
			return std::nullopt;
		};
		// F4MP_FO4_DATA's, else questscan.ps1's default, else Steam's
		std::vector<std::filesystem::path> places;
		if (const auto set = Env("F4MP_FO4_DATA")) {
			places.emplace_back(*set);
		} else {
			places.emplace_back(R"(F:\SteamLibrary\steamapps\common\Fallout 4\Data)");
			places.emplace_back(R"(C:\Program Files (x86)\Steam\steamapps\common\Fallout 4\Data)");
		}
		const auto found = std::ranges::find_if(places, [&](const std::filesystem::path& a_data) { return !missing(a_data); });
		if (found == places.end()) {
			a_why = why = std::format("no Fallout 4 with all four masters and their archives at {} ({} missing; set F4MP_FO4_DATA to its Data folder)",
				places.front().string(), *missing(places.front()));
			return std::nullopt;
		}
		const auto data = *found;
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
			"Hello", "::nonevar", "None", "Busy", "Group1", "MyStruct", "aiValue", "AutoProp", "::AutoProp_var" };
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
		w.Put<std::uint16_t>(1);  // property groups: Group1 of MyScript, with Count and AutoProp
		w.Put<std::uint16_t>(0);
		w.Put<std::uint16_t>(17);
		w.Put<std::uint16_t>(5);
		w.Put<std::uint32_t>(0);
		w.Put<std::uint16_t>(2);
		w.Put<std::uint16_t>(4);
		w.Put<std::uint16_t>(20);
		w.Put<std::uint16_t>(1);  // struct orders: MyStruct's member
		w.Put<std::uint16_t>(0);
		w.Put<std::uint16_t>(18);
		w.Put<std::uint16_t>(1);
		w.Put<std::uint16_t>(19);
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
		w.Put<std::uint16_t>(1);  // structs: MyStruct, its aiValue a float of 1.5 by default
		w.Put<std::uint16_t>(18);
		w.Put<std::uint16_t>(1);
		w.Put<std::uint16_t>(19);
		w.Put<std::uint16_t>(3);
		w.Put<std::uint32_t>(0);
		w.Float(1.5f);
		w.Put<std::uint8_t>(0);
		w.Put<std::uint16_t>(5);
		w.Put<std::uint16_t>(1);  // variables
		w.Put<std::uint16_t>(2);
		w.Put<std::uint16_t>(3);
		w.Put<std::uint32_t>(0);
		w.Int(7);
		w.Put<std::uint8_t>(0);
		w.Put<std::uint16_t>(2);  // properties: AutoProp (auto, its variable ::AutoProp_var), then Count
		w.Put<std::uint16_t>(20);
		w.Put<std::uint16_t>(3);
		w.Put<std::uint16_t>(5);
		w.Put<std::uint32_t>(0);
		w.Put<std::uint8_t>(7);  // auto, so its getter and setter flags say nothing
		w.Put<std::uint16_t>(21);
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
	using Views = std::vector<std::string_view>;
	using Pairs = std::vector<std::pair<std::string_view, std::string_view>>;
	// its struct, property group and struct order read past; the auto property's type kept, its getter and setter flags not read
	CHECK(script->objects[0].types == (Pairs{ { "::Count_var", "Int" }, { "AutoProp", "Int" }, { "Count", "Int" } }));
	REQUIRE(script->functions.size() == 2);  // the property's getter and setter are read past
	const auto& f = script->functions[0];
	CHECK(f.object == "MyScript" && f.state.empty() && f.name == "DoIt");
	CHECK(f.params == Views{ "aiArg" });
	CHECK(f.types.size() == 3);
	REQUIRE(f.code.size() == 4);
	CHECK(f.code[0].op == Pex::kCallStatic && f.code[0].args == (Views{ "game", "GetPlayer", "::temp0" }));
	CHECK(f.code[1].op == Pex::kCallMethod && f.code[1].args == (Views{ "MoveTo", "::temp0", "::nonevar", "0.5", "\"Hello\"" }));
	CHECK(f.code[2].args == (Views{ "::temp0", "-3", "True" }));
	CHECK(f.code[3].op == Pex::kReturn && f.code[3].args == Views{ "None" });
	// views into the one string table, not copies
	CHECK(f.code[0].args[2].data() == f.code[1].args[1].data() && f.code[0].args[2].data() == script->strings[8].data());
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
	std::size_t         differ = 0, unknown = 0, steps = 0;
	int                 depth = 0;
	for (const auto& r : fixture->verdicts) {
		const auto v = classifier.Judge(r.quest, r.stage);
		unknown += v.unknown;
		steps = std::max(steps, v.steps);
		depth = std::max(depth, v.depth);
		const auto rows = Rows(v);
		if (v.moves != r.moves || v.wait != r.wait || v.hostileChain != r.hostileChain || rows != r.hostile) {
			if (++differ <= 20) {
				Test::Fail(__FILE__, __LINE__, std::format("{}: questscan says moves '{}' wait {} hostile '{}' ({} rows), the classifier moves '{}' wait {} hostile '{}' ({} rows)",
					Where(r.quest, r.stage), r.moves.value_or("-"), r.wait, r.hostileChain.value_or("-"), r.hostile.size(), v.moves.value_or("-"), v.wait, v.hostileChain.value_or("-"), rows.size()));
			}
		}
		judged.push_back(FromVerdict(r.quest, r.stage, v));
	}
	Test::Print("  %zu stages judged, %zu differ from questscan, %zu stopped short; at most %zu steps and %d deep for a stage\n", judged.size(), differ, unknown, steps, depth);
	CHECK(differ == 0);
	CHECK(unknown == 0);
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
	const auto  text = [](const QuestFacts::Instr& a_i) {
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
				bool same = std::ranges::equal(read->params, f->params) && read->code.size() == f->code.size();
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

TEST("quest classifier: a mod's stage that turns a faction its quest has no property for finds it by its editor ID")
{
	const auto v = JudgeOne(MOD, MOD_QUEST, 140);
	REQUIRE(v.hostile.size() == 1);
	CHECK(QuestClassifier::RowText(v.hostile[0]) == "05000A01 kSetEnemy edid");
}

TEST("quest classifier: a mod's stage moves the player through another quest it starts, a free function, and a parent's function")
{
	CHECK(JudgeOne(MOD, MOD_QUEST, 150).moves == "ModOther 10 -> Fragments:Quests:QF_ModOther_05000900.Fragment_Stage_0010_Item_00: FadeOutGame");
	CHECK(JudgeOne(MOD, MOD_QUEST, 160).moves == "ModUtil.Hide -> ModUtil.Hide: DisablePlayerControls");
	CHECK(JudgeOne(MOD, MOD_QUEST, 170).moves ==
		  "ModChildScript.Calm -> ModQuestScript.ToggleControls -> ModQuestScript.ToggleControls: DisablePlayerControls");
}

namespace
{
	// A .pex made up from instructions written as the facts write them ("23 MoveTo ::temp0 ::nonevar ::Marker_var"): an
	// argument in double quotes is a string, True or False a bool, None none, a whole number an int, one with a point (or
	// Infinity, NaN) a float, anything else an identifier; a call's count of passed arguments is put in. One object.
	struct Asm
	{
		struct Fn
		{
			std::string                                      name;
			std::vector<std::pair<std::string, std::string>> params;
			std::vector<std::pair<std::string, std::string>> locals;
			std::vector<std::string>                         code;
		};

		std::string     object;
		std::string     parent;
		std::vector<Fn> functions;

		std::vector<std::byte> Bytes() const
		{
			std::vector<std::string>      strings;
			std::map<std::string, std::uint16_t> index;
			const auto                    id = [&](const std::string& a_text) {
                const auto [it, added] = index.try_emplace(a_text, static_cast<std::uint16_t>(strings.size()));
                if (added) {
                    strings.push_back(a_text);
                }
                return it->second;
			};
			PexWriter body;
			const auto arg = [&](std::string_view a) {
				float      x = 0;
				int        n = 0;
				const auto whole = std::from_chars(a.data(), a.data() + a.size(), n);
				if (a.starts_with('"')) {
					body.Text(id(std::string{ a.substr(1, a.size() - 2) }));
				} else if (a == "True" || a == "False") {
					body.Bool(a == "True");
				} else if (a == "None") {
					body.None();
				} else if (whole.ec == std::errc{} && whole.ptr == a.data() + a.size()) {
					body.Int(n);
				} else if (a == "Infinity" || a == "-Infinity" || a == "NaN" ||
						   (a.find('.') != std::string_view::npos && std::from_chars(a.data(), a.data() + a.size(), x).ec == std::errc{})) {
					body.Float(a == "Infinity" ? HUGE_VALF : a == "-Infinity" ? -HUGE_VALF : a == "NaN" ? std::nanf("") : x);
				} else {
					body.Ident(id(std::string{ a }));
				}
			};
			body.Put<std::uint16_t>(1);  // objects
			body.Put<std::uint16_t>(id(object));
			body.Put<std::uint32_t>(0);
			body.Put<std::uint16_t>(id(parent));
			body.Put<std::uint16_t>(id(""));
			body.Put<std::uint8_t>(0);
			body.Put<std::uint32_t>(0);
			body.Put<std::uint16_t>(id(""));
			body.Put<std::uint16_t>(0);  // structs
			body.Put<std::uint16_t>(0);  // variables
			body.Put<std::uint16_t>(0);  // properties
			body.Put<std::uint16_t>(1);  // states: the empty one
			body.Put<std::uint16_t>(id(""));
			body.Put<std::uint16_t>(static_cast<std::uint16_t>(functions.size()));
			for (const auto& f : functions) {
				body.Put<std::uint16_t>(id(f.name));
				body.Put<std::uint16_t>(id("None"));
				body.Put<std::uint16_t>(id(""));
				body.Put<std::uint32_t>(0);
				body.Put<std::uint8_t>(0);
				body.Put<std::uint16_t>(static_cast<std::uint16_t>(f.params.size()));
				for (const auto& [n, t] : f.params) {
					body.Put<std::uint16_t>(id(n));
					body.Put<std::uint16_t>(id(t));
				}
				body.Put<std::uint16_t>(static_cast<std::uint16_t>(f.locals.size()));
				for (const auto& [n, t] : f.locals) {
					body.Put<std::uint16_t>(id(n));
					body.Put<std::uint16_t>(id(t));
				}
				body.Put<std::uint16_t>(static_cast<std::uint16_t>(f.code.size()));
				for (const auto& line : f.code) {
					std::vector<std::string_view> words;
					for (std::size_t at = 0; at < line.size();) {
						const auto end = std::min(line.find(' ', at), line.size());
						words.emplace_back(std::string_view{ line }.substr(at, end - at));
						at = end + 1;
					}
					const auto op = static_cast<std::uint8_t>(std::stoi(std::string{ words[0] }));
					body.Put<std::uint8_t>(op);
					const std::size_t fixed = Pex::ARGS[op];
					for (std::size_t k = 1; k < words.size(); ++k) {
						if (k == fixed + 1 && (op == Pex::kCallMethod || op == Pex::kCallParent || op == Pex::kCallStatic)) {
							body.Int(static_cast<std::int32_t>(words.size() - 1 - fixed));
						}
						arg(words[k]);
					}
					if (words.size() == fixed + 1 && (op == Pex::kCallMethod || op == Pex::kCallParent || op == Pex::kCallStatic)) {
						body.Int(0);
					}
				}
			}
			PexWriter w;
			w.Put<std::uint32_t>(0xFA57C0DE);
			w.Put<std::uint8_t>(3);
			w.Put<std::uint8_t>(9);
			w.Put<std::uint16_t>(2);
			w.Put<std::uint64_t>(0);
			w.W("made.psc");
			w.W("");
			w.W("");
			w.Put<std::uint16_t>(static_cast<std::uint16_t>(strings.size()));
			for (const auto& s : strings) {
				w.W(s);
			}
			w.Put<std::uint8_t>(0);   // no debug info
			w.Put<std::uint16_t>(0);  // user flags
			w.bytes.insert(w.bytes.end(), body.bytes.begin(), body.bytes.end());
			return w.bytes;
		}
	};

	// a quest of a mod (05000800, its faction 05000A00 as ModRaiderFaction) whose stage 10 runs a_fragment of a_asm's
	// script, judged with a_log told where the walk stopped short
	Verdict JudgeMade(const std::vector<Asm>& a_scripts, std::string_view a_fragment, std::vector<std::string>* a_log = nullptr)
	{
		std::vector<std::vector<std::byte>> files;
		std::vector<Pex::Script>            scripts;
		for (const auto& a : a_scripts) {
			files.push_back(a.Bytes());
			std::string error;
			auto        script = Pex::Read(files.back(), &error);
			if (!script) {
				Test::Fail(__FILE__, __LINE__, std::format("{}: {}", a.object, error));
				throw Test::Abort{};
			}
			scripts.push_back(std::move(*script));
		}
		const auto  facts = std::format("facts 1\nquest 05000800 ModQuest 2 0000 -\nprop 05000800 ModRaiderFaction 05000A00\nfaction 05000A00 ModRaiderFaction\n"
										"fragment 05000800 10 {} - {}\n",
			 a_scripts.front().object, a_fragment);
		std::string error;
		const auto  fixture = QuestFacts::Parse(facts, error, scripts);
		if (!fixture) {
			Test::Fail(__FILE__, __LINE__, error);
			throw Test::Abort{};
		}
		Classifier classifier{ fixture->world, [&](std::string_view a_line) {
								  if (a_log) {
									  a_log->emplace_back(a_line);
								  }
							  } };
		return classifier.Judge(MOD_QUEST, 10);
	}
}

TEST("pex reader: a made-up script cut short anywhere, or with any byte changed, is read or refused, never crashes")
{
	const auto  bytes = MadeUpPex();
	std::string error;
	for (std::size_t n = 0; n < bytes.size(); ++n) {
		if (Pex::Read(std::span{ bytes }.first(n), &error)) {
			Test::Fail(__FILE__, __LINE__, std::format("read when cut to {} bytes of {}", n, bytes.size()));
		}
	}
	std::size_t read = 0;
	for (std::size_t at = 0; at < bytes.size(); ++at) {
		for (const auto change : { std::byte{ 0xFF }, std::byte{ 0x01 }, std::byte{ 0x80 } }) {
			auto changed = bytes;
			changed[at] ^= change;
			if (const auto script = Pex::Read(changed, &error)) {
				++read;
				std::size_t args = 0;
				for (const auto& f : script->functions) {
					for (const auto& i : f.code) {
						for (const auto a : i.args) {
							args += a.size();  // every view in bounds (the address sanitizer's build checks it)
						}
					}
				}
				CHECK(args < 1000000);
			}
		}
	}
	Test::Print("  %zu of %zu changed scripts still read\n", read, 3 * bytes.size());
}

TEST("pex reader: a script that names one long string from every argument holds it once, and a world won't copy it a thousand times")
{
	// 60,000 characters, named by 20,000 arguments of 3 bytes: 1.2 GB were each copied
	PexWriter w;
	w.Put<std::uint32_t>(0xFA57C0DE);
	w.Put<std::uint8_t>(3);
	w.Put<std::uint8_t>(9);
	w.Put<std::uint16_t>(2);
	w.Put<std::uint64_t>(0);
	w.W("");
	w.W("");
	w.W("");
	w.Put<std::uint16_t>(4);
	w.W("Big");
	w.W("");
	w.W(std::string(60000, 'x'));
	w.W("F");
	w.Put<std::uint8_t>(0);
	w.Put<std::uint16_t>(0);
	w.Put<std::uint16_t>(1);  // objects
	w.Put<std::uint16_t>(0);
	w.Put<std::uint32_t>(0);
	w.Put<std::uint16_t>(1);
	w.Put<std::uint16_t>(1);
	w.Put<std::uint8_t>(0);
	w.Put<std::uint32_t>(0);
	w.Put<std::uint16_t>(1);
	w.Put<std::uint16_t>(0);
	w.Put<std::uint16_t>(0);
	w.Put<std::uint16_t>(0);
	w.Put<std::uint16_t>(1);  // states
	w.Put<std::uint16_t>(1);
	w.Put<std::uint16_t>(1);
	w.Put<std::uint16_t>(3);  // F
	w.Put<std::uint16_t>(1);
	w.Put<std::uint16_t>(1);
	w.Put<std::uint32_t>(0);
	w.Put<std::uint8_t>(0);
	w.Put<std::uint16_t>(0);
	w.Put<std::uint16_t>(0);
	w.Put<std::uint16_t>(1);  // one callstatic, passing the string 20,000 times
	w.Put<std::uint8_t>(Pex::kCallStatic);
	w.Ident(2);
	w.Ident(2);
	w.Ident(2);
	constexpr int passed = 20000;
	w.Int(passed);
	for (int k = 0; k < passed; ++k) {
		w.Ident(2);
	}
	std::string error;
	auto        script = Pex::Read(w.bytes, &error);
	REQUIRE(script);
	REQUIRE(script->functions.size() == 1 && script->functions[0].code.size() == 1);
	const auto& args = script->functions[0].code[0].args;
	CHECK(args.size() == 3 + passed);
	CHECK(std::ranges::all_of(args, [&](std::string_view a) { return a.data() == script->strings[2].data() && a.size() == 60000; }));
	std::vector<Pex::Script> scripts;
	scripts.push_back(std::move(*script));
	CHECK(scripts[0].functions[0].code[0].args[0].data() == scripts[0].strings[2].data());  // a move keeps the views good
	CHECK(!QuestFacts::Parse("facts 1\n", error, scripts) && error.contains("would take more than"));
}

TEST("quest classifier: a call chain past the depth limit, or a stage past the step budget, gives an unknown verdict and says so")
{
	const auto chain = [](int a_length) {
		Asm a{ "Chain", "Quest" };
		for (int k = 0; k < a_length; ++k) {
			a.functions.push_back({ std::format("F{}", k), {}, { { "::nonevar", "None" } }, { std::format("23 F{} self ::nonevar", k + 1) } });
		}
		a.functions.push_back({ std::format("F{}", a_length), {}, { { "::nonevar", "None" } }, { "25 game DisablePlayerControls ::nonevar" } });
		return a;
	};
	std::vector<std::string> log;
	const auto               shallow = JudgeMade({ chain(40) }, "F0", &log);
	CHECK(!shallow.unknown && shallow.moves && shallow.moves->ends_with("Chain.F40: DisablePlayerControls"));
	CHECK(shallow.depth == 42 && log.empty());
	const auto deep = JudgeMade({ chain(200) }, "F0", &log);
	CHECK(deep.unknown && !deep.moves && deep.depth == QuestClassifier::kDepth);
	REQUIRE(log.size() == 1);
	CHECK(log[0].contains("calls more than 64 deep") && log[0].contains("05000800 stage 10"));
}

TEST("quest classifier: a function found to do nothing is remembered: 2^30 ways through a lattice of calls take a few steps")
{
	Asm a{ "Lattice", "Quest" };
	constexpr int layers = 30;
	for (int k = 0; k < layers; ++k) {
		for (const char* side : { "A", "B" }) {
			a.functions.push_back({ std::format("{}{}", side, k), {}, { { "::nonevar", "None" } },
				{ std::format("23 A{} self ::nonevar", k + 1), std::format("23 B{} self ::nonevar", k + 1) } });
		}
	}
	a.functions.push_back({ std::format("A{}", layers), {}, {}, { "26 None" } });
	a.functions.push_back({ std::format("B{}", layers), {}, {}, { "26 None" } });
	std::vector<std::string> log;
	const auto               v = JudgeMade({ a }, "A0", &log);
	CHECK(!v.unknown && !v.moves && !v.hostileChain && log.empty());
	CHECK(v.steps < 1000);
	Test::Print("  %zu steps\n", v.steps);
}

TEST("quest classifier: which instructions every run passes is found in one pass: a function of 60,000 judged at once")
{
	Asm::Fn big{ "Big", {}, { { "::temp0", "Bool" }, { "::nonevar", "None" } } };
	for (int k = 0; k < 30000; ++k) {
		big.code.push_back("22 ::temp0 2");
		big.code.push_back("25 game Hello ::nonevar");
	}
	big.code.push_back("23 SetEnemy ::ModRaiderFaction_var ::nonevar ::PlayerFaction_var False False");
	Asm        a{ "Huge", "Quest", { big } };
	const auto start = std::chrono::steady_clock::now();
	const auto v = JudgeMade({ a }, "Big");
	const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	Test::Print("  judged in %.2f s\n", seconds);
	REQUIRE(v.hostile.size() == 1);
	CHECK(QuestClassifier::RowText(v.hostile[0]) == "05000A00 kSetEnemy property");
	CHECK(seconds < 10);  // a search for each instruction took minutes
}

TEST("quest classifier: a script that extends itself, or two that extend each other, end the look for a variable's type")
{
	// Frob's script is looked for by ::x_var's type, up the scripts each extends
	const std::vector<std::string> code = { "23 Frob ::x_var ::nonevar", "25 game Hello ::nonevar" };
	const auto self = JudgeMade({ Asm{ "Loop", "Loop", { { "F", {}, { { "::nonevar", "None" } }, code } } } }, "F");
	CHECK(!self.moves && !self.unknown);
	const auto pair = JudgeMade({ Asm{ "A", "B", { { "F", {}, { { "::nonevar", "None" } }, code } } }, Asm{ "B", "A" } }, "F");
	CHECK(!pair.moves && !pair.unknown);
}

TEST("quest classifier: a wait of a negative time, -Infinity or NaN is 0, and a long one 255")
{
	const auto wait = [](std::string_view a_seconds) {
		return JudgeMade({ Asm{ "W", "Quest", { { "F", {}, { { "::nonevar", "None" } }, { std::format("25 utility Wait ::nonevar {}", a_seconds) } } } } }, "F").wait;
	};
	CHECK(wait("-1.0") == 0);
	CHECK(wait("-Infinity") == 0);
	CHECK(wait("NaN") == 0);
	CHECK(wait("Infinity") == 255);
	CHECK(wait("30.0") == 255);
	CHECK(wait("1.5") == 15);
}

TEST("quest classifier: a jump by any offset a file can hold lands in the function or ends it")
{
	const auto moves = [](std::vector<std::string> a_code) {
		return JudgeMade({ Asm{ "J", "Quest", { { "F", {}, { { "::temp0", "Bool" }, { "::nonevar", "None" } }, std::move(a_code) } } } }, "F").moves;
	};
	CHECK(!moves({ "20 2147483647", "25 game DisablePlayerControls ::nonevar" }));
	CHECK(!moves({ "20 -2147483648", "25 game DisablePlayerControls ::nonevar" }));
	CHECK(moves({ "22 ::temp0 2147483647", "25 game DisablePlayerControls ::nonevar" }) == "J.F: DisablePlayerControls");
	CHECK(moves({ "21 ::temp0 -2147483648", "25 game DisablePlayerControls ::nonevar" }) == "J.F: DisablePlayerControls");
	CHECK(moves({ "25 game Hello ::nonevar", "20 -1" }) == std::nullopt);  // a loop: no run ends, still judged
}
