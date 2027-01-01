#include "Test.h"

#include "GameFiles.h"
#include "SourceTree.h"
#include "game/QuestClassifierReport.h"
#include "game/QuestFilter.h"
#include "game/RadiantRules.h"
#include "game/StageRules.h"

#include "PexReader.h"
#include "PlayerCalls.h"
#include "PluginDoors.h"
#include "PluginFills.h"
#include "PluginTalks.h"
#include "QuestClassifier.h"
#include "QuestFacts.h"
#include "QuestReading.h"
#include "SceneClassifier.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

// The quest classifier on facts shaped as the game's memory gives them (src/game/QuestClassifierGame.cpp), not as questscan's
// walk records them: quests with the scripts bound to them, the fragment script known only from the game's fragment table,
// form IDs by load order, no faction's editor ID, and the scripts read by the reader the plugin uses (common/QuestReading.h).
// On made-up quests everywhere, and on the installed game's whole load order where it is (tools/questfacts.cs reads it; its
// output holds the game's scripts and stays in the build folder).

namespace
{
	using QuestClassifier::Classifier;
	using QuestFacts::Form;
	using QuestReading::Sources;

	// ---- a .pex from the facts format's script lines -----------------------------------------------------------------

	class PexText
	{
	public:
		explicit PexText(std::string_view a_text)
		{
			std::istringstream lines{ std::string{ a_text } };
			for (std::string line; std::getline(lines, line);) {
				std::istringstream       words{ line };
				std::vector<std::string> w;
				for (std::string word; words >> word;) {
					w.push_back(word);
				}
				if (w.empty()) {
					continue;
				}
				if (w[0] == "script") {
					name = w[1];
					parent = w.size() > 2 ? w[2] : "";
				} else if (w[0] == "type") {
					types.emplace_back(w[1], w[2]);
					values.push_back(w.size() > 3 ? w[3] : "None");
				} else if (w[0] == "function") {
					functions.push_back({ w.size() > 2 ? w[2] : w[1], w.size() > 2 && w[1] != "-" ? w[1] : "", {}, {}, {} });
				} else if (w[0] == "setter") {
					functions.push_back({ w[1], "", {}, {}, {}, true });  // of the property of that name
				} else if (w[0] == "param") {
					functions.back().params.emplace_back(w[1], w[2]);
				} else if (w[0] == "local") {
					functions.back().locals.emplace_back(w[1], w[2]);
				} else {
					functions.back().code.push_back({ w.begin() + 1, w.end() });
				}
			}
		}

		std::vector<std::byte> Bytes()
		{
			// the body first: it gathers the strings
			U16(1);  // objects
			Name(name);
			U32(0);
			Name(parent);
			Name("");
			U8(0);
			U32(0);
			Name("");
			U16(0);  // structs
			U16(static_cast<std::uint16_t>(types.size()));
			for (std::size_t k = 0; k < types.size(); ++k) {
				Name(types[k].first);
				Name(types[k].second);
				U32(0);
				Value(values[k]);
				U8(0);
			}
			U16(static_cast<std::uint16_t>(std::ranges::count(functions, true, &Function::setter)));  // properties
			for (const auto& f : functions) {
				if (f.setter) {
					Name(f.name);
					Name("Int");
					Name("");
					U32(0);
					U8(2);  // written by its setter
					Body(f);
				}
			}
			std::vector<std::string> states{ "" };
			for (const auto& f : functions) {
				if (!f.setter && std::ranges::find(states, f.state) == states.end()) {
					states.push_back(f.state);
				}
			}
			U16(static_cast<std::uint16_t>(states.size()));
			for (const auto& state : states) {
				const auto in = [&](const Function& f) { return !f.setter && f.state == state; };
				Name(state);
				U16(static_cast<std::uint16_t>(std::ranges::count_if(functions, in)));
				for (const auto& f : functions) {
					if (in(f)) {
						Name(f.name);
						Body(f);
					}
				}
			}
			auto body = std::move(_out);
			_out.clear();
			U32(0xFA57C0DE);
			U8(3);
			U8(9);
			U16(2);
			U32(0);
			U32(0);
			for (int k = 0; k < 3; ++k) {
				Text("");
			}
			U16(static_cast<std::uint16_t>(_strings.size()));
			for (const auto& s : _strings) {
				Text(s);
			}
			U8(0);   // no debug info
			U16(0);  // user flags
			_out.insert(_out.end(), body.begin(), body.end());
			return std::move(_out);
		}

		std::string name;

	private:
		struct Function
		{
			std::string                                      name, state;
			std::vector<std::pair<std::string, std::string>> params, locals;
			std::vector<std::vector<std::string>>            code;
			bool                                             setter = false;
		};

		// a function after its name
		void Body(const Function& f)
		{
			Name("None");
			Name("");
			U32(0);
			U8(0);
			U16(static_cast<std::uint16_t>(f.params.size()));
			for (const auto& [var, type] : f.params) {
				Name(var);
				Name(type);
			}
			U16(static_cast<std::uint16_t>(f.locals.size()));
			for (const auto& [var, type] : f.locals) {
				Name(var);
				Name(type);
			}
			U16(static_cast<std::uint16_t>(f.code.size()));
			for (const auto& i : f.code) {
				const int op = std::stoi(i[0]);
				U8(static_cast<std::uint8_t>(op));
				const std::size_t fixed = op == Pex::kCallParent ? 2 : 3;
				const bool        call = op == Pex::kCallMethod || op == Pex::kCallParent || op == Pex::kCallStatic;
				for (std::size_t k = 1; k < i.size(); ++k) {
					Value(i[k]);
					if (call && k == fixed) {
						U8(3);
						U32(static_cast<std::uint32_t>(i.size() - 1 - fixed));
					}
				}
			}
		}

		void U8(std::uint8_t a) { _out.push_back(static_cast<std::byte>(a)); }
		void U16(std::uint16_t a)
		{
			U8(static_cast<std::uint8_t>(a));
			U8(static_cast<std::uint8_t>(a >> 8));
		}
		void U32(std::uint32_t a)
		{
			U16(static_cast<std::uint16_t>(a));
			U16(static_cast<std::uint16_t>(a >> 16));
		}
		void Text(std::string_view a_text)
		{
			U16(static_cast<std::uint16_t>(a_text.size()));
			for (const char c : a_text) {
				U8(static_cast<std::uint8_t>(c));
			}
		}
		void Name(const std::string& a_name)
		{
			auto at = std::ranges::find(_strings, a_name);
			if (at == _strings.end()) {
				_strings.push_back(a_name);
				at = _strings.end() - 1;
			}
			U16(static_cast<std::uint16_t>(at - _strings.begin()));
		}
		void Value(const std::string& a_value)
		{
			if (a_value == "None") {
				U8(0);
			} else if (a_value.front() == '"') {
				U8(2);
				Name(a_value.substr(1, a_value.size() - 2));
			} else if (a_value == "True" || a_value == "False") {
				U8(5);
				U8(a_value == "True");
			} else if ((a_value[0] >= '0' && a_value[0] <= '9') || a_value[0] == '-') {
				U8(3);
				U32(static_cast<std::uint32_t>(std::stoi(a_value)));
			} else {
				U8(1);
				Name(a_value);
			}
		}

		std::string                                      parent;
		std::vector<std::pair<std::string, std::string>> types;
		std::vector<std::string>                         values;  // what the file gives each to begin with
		std::vector<Function>                            functions;
		std::vector<std::string>                         _strings;
		std::vector<std::byte>                           _out;
	};

	// ---- facts and scripts, as the game's reader hands them over -----------------------------------------------------

	struct Shaped
	{
		QuestFacts::World                                                       world;
		std::map<Form, Sources>                                                 sources;
		std::map<std::string, std::vector<std::byte>, QuestFacts::CaseLess> scripts;

		// reads the scripts reachable from a_quests, as QuestClassifierGame's worker does
		QuestReading::Reader Read(const std::vector<Form>& a_quests, bool a_values = true)
		{
			world.factions.clear();  // the game keeps no faction's editor ID
			for (auto& [form, quest] : world.quests) {
				QuestReading::Note(sources[form], quest);
			}
			for (const auto& [form, scene] : world.scenes) {
				if (scene.quest && !scene.script.empty()) {
					sources[scene.quest].dialogueScripts.push_back(scene.script);
				}
			}
			for (const auto& [form, info] : world.infos) {
				if (info.quest && !info.script.empty()) {
					sources[info.quest].dialogueScripts.push_back(info.script);
				}
			}
			QuestReading::Reader reader{ world, sources, { .values = a_values } };
			for (const auto form : a_quests) {
				reader.Quest(form);
			}
			reader.Run([&](std::string_view a_name, std::string&) -> std::optional<std::vector<std::byte>> {
				const auto it = scripts.find(a_name);
				return it == scripts.end() ? std::nullopt : std::optional{ it->second };
			});
			reader.Finish();
			return reader;
		}
	};

	Shaped Made(std::string_view a_facts, std::initializer_list<std::string_view> a_scripts)
	{
		std::string error;
		auto        fixture = QuestFacts::Parse(a_facts, error);
		if (!fixture) {
			Test::Fail(__FILE__, __LINE__, error);
			throw Test::Abort{};
		}
		Shaped shaped{ std::move(fixture->world), {}, {} };
		for (const auto native : { "Quest", "Game", "Actor", "ObjectReference", "ReferenceAlias", "Faction" }) {
			shaped.scripts[native] = PexText{ std::format("script {} ScriptObject\n", native) }.Bytes();  // the game has these files too
		}
		for (const auto text : a_scripts) {
			PexText script{ text };
			shaped.scripts[script.name] = script.Bytes();
		}
		return shaped;
	}

	// a mod's quest whose property names say nothing of what they hold
	constexpr std::string_view MOD = R"(facts 1
quest 07000800 MyQuest 2 0000 -
quest 07000900 MyOther 2 0000 -
prop 07000800 Marker 07000A10
prop 07000800 BadGuys 07000A00
prop 07000800 NextOne 07000900
faction 07000A00 -
faction 0001C21C -
script-quest MyQuestScript 07000800
)";
	constexpr std::string_view MOD_FRAGMENTS = R"(script Fragments:Quests:QF_MyQuest_07000800 Quest
type ::Marker_var ObjectReference
type ::BadGuys_var Faction
type ::PlayerFaction_var Faction
type ::NextOne_var Quest
function Fragment_Stage_0010_Item_00
local ::temp0 Actor
local ::nonevar None
i 25 Game GetPlayer ::temp0
i 23 MoveTo ::temp0 ::nonevar ::Marker_var 0 0 0 True
function Fragment_Stage_0020_Item_00
local ::nonevar None
i 23 SetEnemy ::BadGuys_var ::nonevar ::PlayerFaction_var False False
function Fragment_Stage_0030_Item_00
local ::nonevar None
i 23 SetStage ::NextOne_var ::nonevar 5
)";
	constexpr std::string_view OTHER_FRAGMENTS = R"(script Fragments:Quests:QF_MyOther_07000900 Quest
function Fragment_Stage_0005_Item_00
local ::nonevar None
i 25 Game FadeOutGame ::nonevar True True 1 1
)";
	constexpr std::string_view OWN_SCRIPT = "script MyQuestScript Quest\n";

	Shaped ModQuests()
	{
		auto shaped = Made(MOD, { MOD_FRAGMENTS, OTHER_FRAGMENTS, OWN_SCRIPT });
		// what the game says of them: one script bound, the fragment script only in the table
		shaped.sources[0x07000800].bound = { "MyQuestScript" };
		for (const int stage : { 10, 20, 30 }) {
			shaped.sources[0x07000800].fragments.push_back({ stage, 0, "Fragments:Quests:QF_MyQuest_07000800", std::format("Fragment_Stage_{:04}_Item_00", stage) });
		}
		shaped.sources[0x07000900].fragments.push_back({ 5, 0, "Fragments:Quests:QF_MyOther_07000900", "Fragment_Stage_0005_Item_00" });
		return shaped;
	}

	void Fragment10(Shaped& a_shaped) { a_shaped.sources[0x07000800].fragments.push_back({ 10, 0, "MyFragments", "Fragment_Stage_0010_Item_00" }); }

	// ---- the installed game ------------------------------------------------------------------------------------------

	struct GameQuest
	{
		std::string      plugin;
		bool             objectives = false;
		std::vector<int> stages;
		QuestFilter::Untyped untyped;
	};

	struct Installed
	{
		Shaped                    shaped;
		std::map<Form, GameQuest> quests;
	};

	std::vector<std::string> Split(std::string_view a_text, char a_at)
	{
		std::vector<std::string> parts;
		if (a_text == "-") {
			return parts;
		}
		for (std::size_t p = 0; p <= a_text.size();) {
			const auto stop = std::min(a_text.find(a_at, p), a_text.size());
			parts.emplace_back(a_text.substr(p, stop - p));
			p = stop + 1;
		}
		return parts;
	}

	Form Hex(const std::string& a_text) { return static_cast<Form>(std::stoul(a_text, nullptr, 16)); }

	std::optional<std::filesystem::path> Record(std::string& a_why, const std::filesystem::path& a_mod = {})
	{
		const auto root = SourceTree::Root();
		const auto data = GameFiles::Data(a_why);
		if (!root || !data) {
			return std::nullopt;
		}
		const auto      dir = *root / "build" / "questfacts" / (a_mod.empty() ? "game" : "mod");
		const auto      scan = *root / "tools" / "questscan.cs", facts = *root / "tools" / "questfacts.cs";
		std::error_code ec;
		const auto      made = std::filesystem::last_write_time(dir / "scripts.bin", ec);
		if (ec || made < std::filesystem::last_write_time(scan) || made < std::filesystem::last_write_time(facts) || GameFiles::Env("F4MP_QUESTFACTS_RERECORD") || !a_mod.empty()) {
			// The tests can run as several processes at once (--part), and two of them wrote the same files here. One records, and one
			// that waited for it takes what it made. Recorded beside and moved, scripts.bin last: a process that looks meanwhile
			// finds it fresh only when everything is there. Each has its own folder and log, as cmd lets no second one write to a log
			// it has open.
			const auto own = dir / std::format("recording-{}", std::chrono::steady_clock::now().time_since_epoch().count());
			std::filesystem::create_directories(own, ec);
			Test::Print("  reading the game's load order into %s\n", dir.string().c_str());
			const auto scripts = GameFiles::Quoted(dir / "scripts.bin");
			const auto theirs = a_mod.empty() ? std::format("if ((Test-Path {}) -and (Get-Item {}).LastWriteTime -gt $asked) {{ exit 0 }}; ", scripts, scripts) : std::string{};
			std::string moves;
			for (const auto name : { "world.txt", "game.txt", "scripts.bin" }) {
				moves += std::format("; Move-Item -Force {} {}", GameFiles::Quoted(own / name), GameFiles::Quoted(dir / name));
			}
			const auto script = std::format(
				"$ErrorActionPreference = 'Stop'; $asked = Get-Date; $one = New-Object Threading.Mutex($false, 'F4MPTests-questfacts'); "
				"try {{ [void]$one.WaitOne() }} catch [Threading.AbandonedMutexException] {{ }}; {}"
				"Add-Type -Path {},{} -ReferencedAssemblies System.Core; [GameFacts]::Run({}, {}, [string[]]@({})){}",
				theirs, GameFiles::Quoted(scan), GameFiles::Quoted(facts), GameFiles::Quoted(*data), GameFiles::Quoted(own), a_mod.empty() ? std::string{} : GameFiles::Quoted(a_mod), moves);
			if (!GameFiles::PowerShell(script, own / "record.log")) {
				Test::Fail(__FILE__, __LINE__, std::format("questfacts.cs failed: see {}", (own / "record.log").string()));
				a_why = "the recording failed";
				return std::nullopt;
			}
			std::filesystem::remove_all(own, ec);
		}
		return dir;
	}

	// Where the masters with hand tables stand in the load order: its place, then StageRules::File. Not the same on a PC without
	// every add-on, or with other plugins. LoadOrder fills it from the plugins its quests name.
	std::map<Form, Form>& MasterPlaces()
	{
		static std::map<Form, Form> places;
		return places;
	}

	// The load order's facts; a_dialogue false: no scene, topic or line (what the first shadow runs had)
	std::optional<Installed> LoadOrder(std::string& a_why, const std::filesystem::path& a_mod = {})
	{
		const auto dir = Record(a_why, a_mod);
		if (!dir) {
			return std::nullopt;
		}
		std::string error;
		auto        fixture = QuestFacts::Parse(SourceTree::Read(*dir / "world.txt"), error);
		if (!fixture) {
			Test::Fail(__FILE__, __LINE__, "world.txt: " + error);
			a_why = error;
			return std::nullopt;
		}
		Installed          in{ { std::move(fixture->world), {}, {} }, {} };
		std::istringstream lines{ SourceTree::Read(*dir / "game.txt") };
		for (std::string line; std::getline(lines, line);) {
			if (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			const auto w = Split(line, ' ');
			if (w.size() == 8 && w[0] == "quest") {
				auto& q = in.quests[Hex(w[1])];
				q.plugin = w[2];
				q.objectives = w[3] != "0";
				q.untyped.objectives = std::stoul(w[3]);
				q.untyped.journal = w[6] != "0";
				for (const auto& s : Split(w[4], ',')) {
					q.stages.push_back(std::stoi(s));
				}
				in.shaped.sources[Hex(w[1])].bound = Split(w[5], ',');
			} else if (w.size() == 6 && w[0] == "row") {
				in.shaped.sources[Hex(w[1])].fragments.push_back({ std::stoi(w[2]), std::stoi(w[3]), w[4], w[5] });
			}
		}
		MasterPlaces().clear();
		for (const auto& [form, q] : in.quests) {
			static constexpr std::array<std::string_view, 4> MASTERS{ "Fallout4.esm", "DLCCoast.esm", "DLCRobot.esm", "DLCNukaWorld.esm" };  // in StageRules::File's order
			if (const auto at = std::ranges::find_if(MASTERS, [&](std::string_view a_name) { return QuestFacts::Same(a_name, q.plugin); }); at != MASTERS.end()) {
				MasterPlaces()[form >> 24] = static_cast<Form>(at - MASTERS.begin());
			}
		}
		for (auto& [form, q] : in.quests) {
			const auto& facts = in.shaped.world.quests.at(form);
			q.untyped.type = static_cast<std::int8_t>(facts.type);
			q.untyped.flags = facts.flags;
		}
		for (const auto& [form, scene] : in.shaped.world.scenes) {
			if (const auto it = in.quests.find(scene.quest); it != in.quests.end() && std::ranges::any_of(scene.actions, [](const QuestFacts::SceneAction& a) { return a.kind == QuestFacts::ActionKind::kPlayerDialogue; })) {
				it->second.untyped.talks = true;
			}
		}
		const auto  bin = SourceTree::Read(*dir / "scripts.bin");
		std::size_t at = 0;
		while (at + 6 <= bin.size()) {
			std::uint16_t n = 0;
			std::uint32_t size = 0;
			std::memcpy(&n, bin.data() + at, 2);
			auto name = bin.substr(at + 2, n);
			std::ranges::replace(name, '\\', ':');
			std::memcpy(&size, bin.data() + at + 2 + n, 4);
			const auto* bytes = reinterpret_cast<const std::byte*>(bin.data() + at + 6 + n);
			in.shaped.scripts[name].assign(bytes, bytes + size);
			at += std::size_t{ 6 } + n + size;
		}
		return in;
	}

	// StageRules::File << 24 | local for a master's form, by its place in the load order LoadOrder read; others as they are
	Form MasterKey(Form a_form)
	{
		const auto& files = MasterPlaces();
		const auto  it = files.find(a_form >> 24);
		return it == files.end() ? (a_form >> 24 < 0xFE ? a_form | 0x80000000u : a_form) : it->second << 24 | (a_form & 0xFFFFFF);
	}

	QuestClassifierReport::Judged JudgedOf(Form a_quest, int a_stage, const QuestClassifier::Verdict& a_v)
	{
		QuestClassifierReport::Judged j{ MasterKey(a_quest), a_stage, a_v.moves, a_v.wait };
		j.unknown = a_v.unknown;
		for (const auto& row : a_v.hostile) {
			j.hostile.emplace(MasterKey(row.faction), static_cast<int>(row.call));
			if (row.sure) {
				j.sure.emplace(MasterKey(row.faction), static_cast<int>(row.call));
			}
		}
		return j;
	}

	// What the door properties of the load order's scripts hold, from the installed files as the game's reader takes them
	void NoteDoors(Installed& a_in, const std::filesystem::path& a_mod = {})
	{
		std::string           why;
		const auto            data = GameFiles::Data(why);
		std::set<std::string> plugins;
		for (const auto& [form, q] : a_in.quests) {
			plugins.insert(q.plugin);
		}
		std::size_t doors = 0, told = 0, load = 0;
		for (const auto& plugin : plugins) {
			for (auto& door : PluginDoors::Find(plugin, [&](const std::string& a_name) -> std::unique_ptr<std::istream> {
					 const bool mod = !a_mod.empty() && QuestFacts::Same(a_mod.filename().string(), a_name);
					 auto       file = std::make_unique<std::ifstream>(mod ? a_mod : *data / a_name, std::ios::binary);
					 return *file ? std::unique_ptr<std::istream>{ std::move(file) } : nullptr;
				 })) {
				++doors;
				told += door.told;
				load += door.teleports;
				a_in.shaped.world.doors[door.script + "." + door.property].push_back({ door.told, door.teleports, std::move(door.scripts) });
			}
		}
		Test::Print("  %zu door properties in %zu plugins, %zu told, %zu of them load doors\n", doors, plugins.size(), told, load);
	}

	// the quests shadow mode judges, as Gather and Work pick them: the masters' and the other plugins'
	std::pair<std::vector<Form>, std::vector<Form>> Judged(const Installed& a_in)
	{
		std::pair<std::vector<Form>, std::vector<Form>> lists;
		for (const auto& [form, q] : a_in.quests) {
			const auto& facts = a_in.shaped.world.quests.at(form);
			if (!q.stages.empty() && QuestFilter::Watched({ form, static_cast<std::int8_t>(facts.type), q.objectives, facts.editorId })) {
				(MasterKey(form) >> 24 <= 3 ? lists.first : lists.second).push_back(form);
			}
		}
		return lists;
	}
}

TEST("quest classifier: a mod's quest as the game holds it (its fragment script in the fragment table only, never bound) gives its moves and hostile rows")
{
	auto shaped = ModQuests();
	const auto reader = shaped.Read({ 0x07000800 });
	CHECK(reader.read >= 2);
	Classifier classifier{ shaped.world };
	const auto moves = classifier.Judge(0x07000800, 10);
	CHECK(moves.moves);
	CHECK(!moves.unknown);
	const auto hostile = classifier.Judge(0x07000800, 20);
	REQUIRE(hostile.hostile.size() == 1);
	CHECK(hostile.hostile[0].faction == 0x07000A00);
	CHECK(!hostile.unknown);
	// the quest it sets a stage of is told by what its property holds: NextOne is no quest's editor ID
	const auto through = classifier.Judge(0x07000800, 30);
	CHECK(through.moves);
}

TEST("quest classifier: a stage that may start a quest whose scenes aren't in memory is unknown, never without effect")
{
	const auto judge = [](std::set<Form> a_away) {
		auto shaped = ModQuests();
		shaped.sources[0x07000900].fragments.clear();  // its stage 5 runs nothing: only its scenes could move anyone
		shaped.world.scenesAway = std::move(a_away);
		shaped.Read({ 0x07000800 });
		Classifier classifier{ shaped.world };
		return classifier.Judge(0x07000800, 30);
	};
	const auto here = judge({});
	CHECK(!here.moves);
	CHECK(!here.unknown);
	const auto away = judge({ 0x07000900 });
	CHECK(!away.moves);
	CHECK(away.unknown);
	CHECK(!judge({ 0x07000800 }).unknown);  // its own quest runs as the stage is set: nothing starts with it
}

TEST("quest classifier: a stage that calls into another quest's script turns that quest's faction")
{
	const auto judge = [](std::string_view a_more, bool a_split = false) {
		auto shaped = Made(std::string{ R"(facts 1
quest 07000800 MyQuest 2 0000 -
quest 07000900 MyOther 2 0000 -
prop 07000800 Theirs 07000900
faction 07000A00 -
faction 07000B00 -
script-quest MyOtherScript 07000900
)" } + std::string{ a_more },
			{ R"(script MyFragments Quest
type ::Theirs_var MyOtherScript
function Fragment_Stage_0010_Item_00
local ::nonevar None
i 23 CoverBlown ::Theirs_var ::nonevar
)",
				R"(script MyOtherScript Quest
type ::Guards_var Faction
function CoverBlown
local ::nonevar None
i 23 SetPlayerEnemy ::Guards_var ::nonevar True
)" });
		Fragment10(shaped);
		shaped.sources[0x07000900].bound = { "MyOtherScript" };
		if (a_split) {
			auto& other = shaped.world.quests.at(0x07000900);
			QuestReading::Hold(other.properties, other.split, "Guards", { 0x07000A00 });
			QuestReading::Hold(other.properties, other.split, "Guards", { 0x07000B00 });
		}
		shaped.Read({ 0x07000800, 0x07000900 });
		Classifier classifier{ shaped.world };
		return classifier.Judge(0x07000800, 10);
	};
	const auto told = judge(R"(prop 07000900 Guards 07000A00
)");
	REQUIRE(told.hostile.size() == 1);
	CHECK(told.hostile[0].faction == 0x07000A00);
	// a property of the same name in the quest whose stage it is, is another one
	const auto twice = judge(R"(prop 07000800 Guards 07000B00
prop 07000900 Guards 07000A00
)");
	REQUIRE(twice.hostile.size() == 1);
	CHECK(twice.hostile[0].faction == 0x07000A00);
	// and what the record doesn't give stays unnamed, with the call known
	const auto untold = judge("");
	CHECK(untold.hostile.empty());
	CHECK(untold.hostileChain);
	CHECK(!untold.unknown);
	// held by two of its scripts with different factions: neither's, and the verdict says that it doesn't know
	const auto split = judge("", true);
	CHECK(split.hostileChain && split.hostile.empty() && split.unknown);
	CHECK(judge("faction 07000C00 Guards\n", true).unknown);  // nor by what a faction is called alone
}

TEST("quest classifier: looking for the fragments among the bound scripts, as the first shadow runs did, finds none and says \"no effect\"")
{
	auto shaped = ModQuests();
	for (auto& [form, sources] : shaped.sources) {
		sources.fragments.clear();
	}
	shaped.Read({ 0x07000800 });
	Classifier classifier{ shaped.world };
	const auto v = classifier.Judge(0x07000800, 10);
	CHECK(!v.moves);
	CHECK(!v.unknown);  // the false "no effect": why the fragment table is read
}

TEST("quest classifier: on the installed game's load order, shaped as the game holds it, against the hand tables (skipped without the game)")
{
	std::string why;
	auto        in = LoadOrder(why);
	if (!in) {
		Test::Print("  skipped: %s\n", why.c_str());
		return;
	}
	const auto [masters, mods] = Judged(*in);
	Test::Print("  %zu quests, %zu of the masters' shared and %zu of the other plugins'\n", in->quests.size(), masters.size(), mods.size());
	const auto against = [&](Installed& a_in) {
		Classifier                     classifier{ a_in.shaped.world };
		QuestClassifierReport::Against a;
		for (const auto form : masters) {
			for (const int stage : a_in.quests.at(form).stages) {
				QuestClassifierReport::Add(a, JudgedOf(form, stage, classifier.Judge(form, stage)));
			}
		}
		return a;
	};
	auto all = masters;
	all.insert(all.end(), mods.begin(), mods.end());
	// the first shadow runs' reader: no fragment is in a bound script, so there is none; and no scenes
	{
		auto old = LoadOrder(why);
		REQUIRE(old);
		old->shaped.world.scenes.clear();
		old->shaped.world.topics.clear();
		old->shaped.world.infos.clear();
		old->shaped.world.dialogueRead = false;
		old->shaped.world.scenesRead = false;
		for (auto& [form, sources] : old->shaped.sources) {
			std::erase_if(sources.fragments, [&](const QuestFacts::StageFragment& r) { return std::ranges::none_of(sources.bound, [&](const std::string& b) { return QuestFacts::Same(b, r.script); }); });
		}
		old->shaped.Read(all, false);
		const auto a = against(*old);
		Test::Print("  fragments looked for in the bound scripts: %s\n", QuestClassifierReport::Summary(a).c_str());
		CHECK(a.movesBoth == 0);
		if (in->quests.size() == 1938) {  // as the game's own log had it on this load order (2026-12-12)
			CHECK(masters.size() == 345);
			CHECK(a.stages == 5768);
		}
		// it finds nothing, so each hand row of these stages stands alone, however many the tables hold by now
		std::size_t moves = 0, noWait = 0, waits = 0, hostile = 0;
		for (const auto form : masters) {
			const auto file = static_cast<StageRules::File>(MasterKey(form) >> 24);
			const auto quest = MasterKey(form) & 0xFFFFFF;
			for (const int stage : old->quests.at(form).stages) {
				if (const auto* rule = StageRules::Find(file, quest, static_cast<std::uint16_t>(stage))) {
					moves += (rule->flags & StageRules::kMoves) != 0;
					++(rule->wait > 0 ? waits : noWait);
				}
				std::set<std::tuple<std::uint32_t, int>> rows;
				for (const auto& h : StageRules::HostileOf(file, quest, static_cast<std::uint16_t>(stage))) {
					rows.emplace(static_cast<std::uint32_t>(h.factionFile) << 24 | h.faction, static_cast<int>(h.call));
				}
				hostile += rows.size();
			}
		}
		CHECK(moves > 190);
		CHECK(hostile > 300);
		CHECK(a.movesHandOnly == moves);
		CHECK(a.waitsSame == noWait);
		CHECK(a.waitsDiffer == waits);
		CHECK(a.hostileHandOnly == hostile);
		CHECK(a.hostileBoth == 0);
	}
	{
		auto named = LoadOrder(why);
		REQUIRE(named);
		named->shaped.Read(all, false);
		Test::Print("  properties told by their names only: %s\n", QuestClassifierReport::Summary(against(*named)).c_str());
	}
	const auto handOnly = [](const QuestClassifierReport::Against& a) {
		std::set<std::string> rows;
		std::ranges::copy_if(a.differences, std::inserter(rows, rows.end()), [](const std::string& d) { return d.ends_with("moves by hand only"); });
		return rows;
	};
	std::set<std::string> before;
	{
		auto undoored = LoadOrder(why);
		REQUIRE(undoored);
		undoored->shaped.Read(all);
		before = handOnly(against(*undoored));
	}
	NoteDoors(*in);
	const auto reader = in->shaped.Read(all);
	Test::Print("  %zu scripts read (%zu MB of facts), %zu with no file, %zu refused, %zu past a limit\n", reader.read, reader.held >> 20, reader.missing, reader.failed, reader.skipped);
	const auto now = against(*in);
	Test::Print("  as the game holds them: %s\n", QuestClassifierReport::Summary(now).c_str());
	CHECK(now.movesBoth >= 180);
	// what the doors' records say takes none of the hand rows' moves away but MS07c 230's, a row that is wrong itself: the
	// bunker's door only opens where it stands (the hand row stays in charge all the same)
	for (const auto& row : handOnly(now)) {
		if (!before.contains(row) && !row.contains("0229FE stage 230:")) {
			Test::Fail(__FILE__, __LINE__, row);
		}
	}
	// The stages the reader finds that have no kMoves row, each read in the game's scripts (2026-12-22). One that comes or goes is
	// named here.
	if (in->quests.size() == 1938 && masters.size() == 345) {
		std::set<std::string> expected{
			"0229EA stage 100",   // MQ203: Amari's voice-over scene sets 120
			"0229EA stage 120",   // IntroDone pauses the memory with its look on the screen (a SOLO row's, no move)
			"0229F7 stage 17",    // MS02: Freeze takes the controls. Its row is kOwn, not kMoves: with the warhead's blast it is each player's own
			"0229F7 stage 900",   // MS02: the warhead's first scene sets 17, which takes the controls
			"0229FE stage 0",     // MS07c: quickstarts, MoveTo of the player (kDebug rows)
			"0229FE stage 1",
			"0229FE stage 190",
			"022A02 stage 920",   // MS11: Ironsides' countdown sets 950
			"022A02 stage 930",   // the same scene
			"022A02 stage 950",   // the launch: who is near is killed, with the crash on the screen
			"06B500 stage 5",     // MQ204: not so in the game. Only if its MQ203 1100 started MQ203 anew, and through a timer whose
			"06B500 stage 10",    // number its script adds up (RestartMemory), which the reader can't tell
		};
		for (const auto& d : now.differences) {
			if (d.contains(": moves derived only")) {
				if (const auto where = d.substr(3, d.find(':') - 3); expected.erase(where) == 0) {
					Test::Fail(__FILE__, __LINE__, "new: " + d);
				}
			}
		}
		for (const auto& where : expected) {
			Test::Fail(__FILE__, __LINE__, "found no more: " + where);
		}
	}
	CHECK(now.hostileBoth >= 215);
	std::ofstream report{ *SourceTree::Root() / "build" / "questfacts" / "game" / "report.txt" };
	for (const auto& d : now.differences) {
		report << d << "\n";
	}
	Classifier                         classifier{ in->shaped.world };
	const std::set<Form>               ours(all.begin(), all.end());
	SceneClassifier::Reader            talk{ in->shaped.world, classifier, &ours };
	std::map<std::string, std::size_t> kinds;
	for (const auto& [form, v] : talk.Scenes()) {
		++kinds[std::string{ SceneClassifier::KindName(v.kind) }];
		report << std::format("scene {:08X} {}\n", form, SceneClassifier::Words(v));
	}
	for (const auto& [kind, count] : kinds) {
		Test::Print("  scenes, %s: %zu\n", kind.c_str(), count);
	}
	for (const auto& [form, q] : in->quests) {
		if (q.plugin == "ccBGSFO4115-X02.esl" && in->shaped.world.quests.at(form).editorId == "ccBGSFO4115_DM_Quest") {
			CHECK(!classifier.Judge(form, 100).moves);  // opens a gate, which was taken for a door that moves the player
		}
	}
	std::map<std::string, std::size_t> reasons;
	std::size_t                        talked = 0, watched = 0, untold = 0;
	QuestClassifierReport::TalkAgainst rows;
	for (const auto form : all) {
		const auto& q = in->quests.at(form);
		for (const int stage : q.stages) {
			const auto v = classifier.Judge(form, stage);
			const auto t = talk.Stage(form, stage);
			if (t) {
				const bool advance = t->kind == SceneClassifier::Kind::kTalkAdvance;
				++(advance ? talked : t->kind == SceneClassifier::Kind::kUnknown ? untold : watched);
				QuestClassifierReport::AddTalk(rows, MasterKey(form), stage, advance);
			}
			if (v.unknown) {
				++reasons[v.why];
			}
			report << std::format("{} {:08X} {} stage {}: {}{}\n", q.plugin, form, in->shaped.world.quests.at(form).editorId, stage, QuestClassifierReport::Words(v),
				t ? "; dialogue: " + SceneClassifier::Words(*t) : "");
		}
	}
	Test::Print("  %zu lines judged, %zu unknown; %zu stages talk-advance, %zu watched-advance, %zu unknown\n", talk.lines, talk.unknownLines, talked, watched, untold);
	Test::Print("  the masters': %s\n", QuestClassifierReport::TalkSummary(rows).c_str());
	for (const auto& [reason, count] : reasons) {
		report << std::format("unknown {}: {}\n", count, reason);
	}
	Test::Print("  %zu reasons for an unknown stage\n", reasons.size());
}

namespace
{
	// One quest whose stage runs one function of its own script, and what a stage of it does then: F() is the code given.
	// the fragment script is in the fragment table only, as the game has it
	QuestClassifier::Verdict JudgeCode(std::string_view a_code, std::string_view a_more = {}, std::string_view a_facts = {})
	{
		auto shaped = Made(std::format(R"(facts 1
quest 07000800 MyQuest 2 0000 -
prop 07000800 Hero 00000014
prop 07000800 WayOut 07000D00
{})",
							   a_facts),
			{ std::format(R"(script MyParent Quest
type ::Hero_var actor
function - Inherited
local ::nonevar None
i 23 MoveTo ::Hero_var ::nonevar ::Marker_var 0.0 0.0 0.0 True
)"),
				std::format(R"(script MyFragments MyParent
type ::Marker_var objectreference
type ::WayOut_var objectreference
type ::Black_var imagespacemodifier
type ::Layer_var inputenablelayer
type Count Int
type Someone actor
function - Fragment_Stage_0010_Item_00
local ::temp0 actor
local ::temp1 Bool
local ::temp2 Int
local ::temp3 objectreference
local ::nonevar None
{}{}
)",
					a_code, a_more) });
		Fragment10(shaped);
		shaped.Read({ 0x07000800 });
		Classifier classifier{ shaped.world };
		return classifier.Judge(0x07000800, 10);
	}
}

TEST("quest classifier: a script's variable is never known, and a local only what every way to the branch wrote")
{
	const std::string take = "i 25 game DisablePlayerControls ::nonevar\n";
	// Count == 1, with Count written once, to 0, after it: an earlier run or another script may have made it 1.
	CHECK(JudgeCode("i 15 ::temp1 Count 1\ni 22 ::temp1 2\n" + take + "i 13 Count 0\n").moves);
	// A temporary compared, then given a call's result: what the branch reads is the call's.
	CHECK(JudgeCode("i 15 ::temp1 1 0\ni 23 IsDead Someone ::temp1\ni 22 ::temp1 2\n" + take).moves);
	// A local written 0 on one way and left on the other.
	CHECK(JudgeCode("i 23 IsDead Someone ::temp1\ni 22 ::temp1 2\ni 13 ::temp2 0\ni 15 ::temp1 ::temp2 1\ni 22 ::temp1 2\n" + take).moves);
	// The index an array's search writes.
	CHECK(JudgeCode("i 13 ::temp2 0\ni 34 List ::temp2 Someone 0\ni 15 ::temp1 ::temp2 1\ni 22 ::temp1 2\n" + take).moves);
	// Told on every way: the branch isn't taken.
	CHECK(!JudgeCode("i 13 ::temp2 0\ni 15 ::temp1 ::temp2 1\ni 22 ::temp1 2\n" + take).moves);
	// The same one twice: each reads its own.
	CHECK(JudgeCode("i 13 ::temp2 0\ni 15 ::temp1 ::temp2 1\ni 22 ::temp1 2\ni 26 None\ni 13 ::temp2 1\ni 15 ::temp1 ::temp2 1\ni 22 ::temp1 2\n" + take).moves);
}

TEST("quest classifier: what the hooks leave out of a caught-up stage the classifier tells of it, each call of the shared list")
{
	const std::string player = "i 25 game GetPlayer ::temp0\n";
	const auto        moves = [&](const std::string& a_code) { return JudgeCode(player + a_code).moves.value_or("-"); };
	CHECK(moves("i 23 SnapIntoInteraction ::temp0 ::temp1 ::Marker_var\n").ends_with("SnapIntoInteraction Marker"));
	CHECK(moves("i 23 SetPosition ::temp0 ::nonevar 0.0 0.0 0.0\n") != "-");
	CHECK(moves("i 23 TranslateTo ::temp0 ::nonevar 0.0 0.0 0.0\n") != "-");
	CHECK(moves("i 23 MoveToNearestNavmeshLocation ::temp0 ::nonevar\n") != "-");
	CHECK(moves("i 23 SetRestrained ::temp0 ::nonevar True\n") != "-");
	CHECK(moves("i 25 game SetPlayerAIDriven ::nonevar True\n") != "-");
	CHECK(moves("i 25 game SetPlayerAIDriven ::nonevar False\n") == "-");
	CHECK(moves("i 23 Apply ::Black_var ::nonevar 1.0\n") != "-");
	CHECK(moves("i 23 EnableMovement ::Layer_var ::nonevar False\n") != "-");
	CHECK(moves("i 23 EnableMovement ::Layer_var ::nonevar True\n") == "-");
	CHECK(moves("i 23 SnapIntoInteraction Someone ::temp1 ::Marker_var\n") == "-");  // an NPC's
	CHECK(moves("i 23 Apply Someone ::nonevar 1.0\n") == "-");                        // some other script's Apply
	CHECK(!JudgeCode(player + "i 23 SnapIntoInteraction ::temp0 ::temp1 ::Marker_var\n").travels);  // a seat beside them: nobody else is brought
	CHECK(JudgeCode(player + "i 23 MoveToNode ::temp0 ::nonevar ::Marker_var \"n\"\n").travels);
	CHECK(moves("i 23 PopTo ::Black_var ::nonevar ::Clear_var 1.0\n") == "-");  // takes its own off: the call that put it on is told
	CHECK(moves("i 23 DisablePlayerControls ::Layer_var ::nonevar False False False False False False False False False False False\n") == "-");
	CHECK(moves("i 23 DisablePlayerControls ::Layer_var ::nonevar False True False False False False False False False False False\n") != "-");
	CHECK(moves("i 23 EnablePlayerControls ::Layer_var ::nonevar True True\n") == "-");
	CHECK(moves("i 25 game FadeOutGame ::nonevar False True 0.0 1.0 False\n") == "-");
	// Every row that moves or takes is known to the walk: none can be left out and not told.
	for (const auto& call : PlayerCalls::CALLS) {
		if ((call.kind != PlayerCalls::Kind::kMoves && call.kind != PlayerCalls::Kind::kTakes) || call.on == PlayerCalls::On::kFirst || call.back == PlayerCalls::GivesBack::kItself) {
			continue;
		}
		const auto on = call.type == "ImageSpaceModifier" ? "::Black_var" : call.type == "InputEnableLayer" ? "::Layer_var" : "::temp0";
		const auto first = call.when == PlayerCalls::When::kFalse ? "False" : "True";
		const auto found = moves(call.global ? std::format("i 25 {} {} ::nonevar {}\n", call.type, call.name, first) : std::format("i 23 {} {} ::nonevar {}\n", call.name, on, first));
		if (found == "-") {
			Test::Fail(__FILE__, __LINE__, std::format("{}.{} is left out and not told", call.type, call.name));
		}
	}
}

TEST("quest classifier: the player is known as a parameter, as an inherited property of another name, and through their alias; someone it can't tell is said")
{
	const std::string move = "function - Send\nparam akWho actor\nlocal ::nonevar None\ni 23 MoveTo akWho ::nonevar ::Marker_var 0.0 0.0 0.0 True\n";
	CHECK(JudgeCode("i 25 game GetPlayer ::temp0\ni 23 Send self ::nonevar ::temp0\n", move).travels);
	const auto npc = JudgeCode("i 23 Send self ::nonevar Someone\n", move);
	CHECK(!npc.travels);
	CHECK(npc.unknown);  // whom a script variable holds, it can't tell once it is passed on
	CHECK(JudgeCode("i 23 Inherited self ::nonevar\n").travels);
	CHECK(JudgeCode("i 23 TryToMoveTo ::Alias_Player_var ::nonevar ::Marker_var\n").moves);
	CHECK(!JudgeCode("i 23 MoveTo Someone ::nonevar ::Marker_var\n").travels);
}

TEST("quest classifier: a function called by its name and a timer's event are followed, an event sent makes the verdict unknown")
{
	const std::string fade = "function - Later\nlocal ::nonevar None\ni 25 game FadeOutGame ::nonevar True True 0.0 1.0 True\n";
	CHECK(JudgeCode("i 23 CallFunctionNoWait self ::nonevar \"Later\" None\n", fade).moves);
	const auto lost = JudgeCode("i 23 CallFunction self ::nonevar ::temp1 None\n", fade);
	CHECK(lost.unknown);
	const std::string timer = "function - OnTimer\nparam aiTimerID Int\nlocal ::temp1 Bool\nlocal ::nonevar None\ni 15 ::temp1 aiTimerID 7\ni 22 ::temp1 2\ni 25 game FadeOutGame ::nonevar True True 0.0 1.0 True\n";
	CHECK(JudgeCode("i 23 StartTimer self ::nonevar 5.0 7\n", timer).moves);
	CHECK(!JudgeCode("i 23 StartTimer self ::nonevar 5.0 8\n", timer).moves);
	CHECK(JudgeCode("i 23 SendCustomEvent self ::nonevar \"Done\" None\n").unknown);
}

TEST("quest classifier: a timer named by a variable that never changes runs its own branch of the event only")
{
	// a_types: the script's variables; a_start: which timer the stage starts; a_more: another function of the script
	const auto judge = [](std::string_view a_types, std::string_view a_start, std::string_view a_more = {}) {
		auto shaped = Made("facts 1\nquest 07000800 MyQuest 2 0000 -\n", { std::format(R"(script MyFragments Quest
{}function - Fragment_Stage_0010_Item_00
local ::nonevar None
i 23 StartTimer self ::nonevar 2.0 {}
function - OnTimer
param aiTimerID Int
local ::temp1 Bool
local ::nonevar None
i 15 ::temp1 aiTimerID Swap
i 21 ::temp1 4
i 15 ::temp1 aiTimerID Launch
i 22 ::temp1 2
i 25 game FadeOutGame ::nonevar True True 0.0 1.0 True
{})", a_types, a_start, a_more) });
		Fragment10(shaped);
		shaped.Read({ 0x07000800 });
		Classifier classifier{ shaped.world };
		return classifier.Judge(0x07000800, 10).moves.has_value();
	};
	const std::string_view fixed = "type Swap Int 10\ntype Launch Int 30\n";
	CHECK(judge(fixed, "Launch"));
	CHECK(!judge(fixed, "Swap"));
	CHECK(!judge(fixed, "99"));
	// one with no value in the file, one the script writes and one a function calls its own aren't known
	CHECK(judge("type Swap Int\ntype Launch Int 30\n", "Swap"));
	CHECK(judge(fixed, "Swap", "function - Other\ni 13 Swap 30\n"));
	CHECK(judge(fixed, "Swap", "function - Other\nlocal ::nonevar None\ni 23 GetStage self Swap\n"));
	CHECK(judge(fixed, "Swap", "function - Other\nlocal Swap Int\ni 13 Swap 30\n"));
	// nor what is written from outside: in another state of the script, or through a property's setter, whatever the letters' case
	CHECK(judge(fixed, "Swap", "function Busy Other\ni 13 swap 30\n"));
	CHECK(judge(fixed, "Swap", "setter SwapTimer\nparam value Int\ni 13 swap value\n"));
	CHECK(!judge(fixed, "Swap", "setter Elsewhere\nparam value Int\ni 13 Another value\n"));
}

TEST("quest classifier: a timer's number held by a property isn't taken for fixed, the plugin or another script may have set it")
{
	// the property's variable has 10 in the file, the plugin's record or a script that has a reference may make it 30
	const auto judge = [](std::string_view a_var, std::string_view a_script, std::string_view a_child) {
		auto shaped = Made("facts 1\nquest 07000800 MyQuest 2 0000 -\n", { std::format(R"(script {} Quest
type {} Int 10
function - Begin
local ::nonevar None
i 23 StartTimer self ::nonevar 2.0 {}
function - OnTimer
param aiTimerID Int
local ::temp1 Bool
local ::nonevar None
i 15 ::temp1 aiTimerID 30
i 22 ::temp1 2
i 25 game FadeOutGame ::nonevar True True 0.0 1.0 True
)", a_script, a_var, a_var), std::string{ a_child } });
		Fragment10(shaped);
		shaped.Read({ 0x07000800 });
		Classifier classifier{ shaped.world };
		return classifier.Judge(0x07000800, 10).moves.has_value();
	};
	const std::string calls = "function - Fragment_Stage_0010_Item_00\nlocal ::nonevar None\ni 23 Begin self ::nonevar\n";
	const std::string child = "script MyFragments MyBase\n" + calls;
	CHECK(judge("::Swap_var", "MyBase", child));
	CHECK(!judge("Swap", "MyBase", child));
	// a script that extends it and sets the property
	CHECK(judge("::Swap_var", "MyBase", child + "function - Other\ni 29 Swap self 30\n"));
	// one of the same name in a script that extends it is that script's own
	CHECK(!judge("Swap", "MyBase", "script MyFragments MyBase\ntype Swap Int 30\n" + calls + "function - Other\ni 13 Swap 30\n"));
}

TEST("quest classifier: a load door is one by its record, whatever its property is called")
{
	auto shaped = Made(R"(facts 1
quest 07000800 MyQuest 2 0000 -
)",
		{ R"(script MyFragments Quest
type ::WayOut_var objectreference
function - Fragment_Stage_0010_Item_00
local ::temp0 actor
local ::temp1 Bool
local ::nonevar None
i 25 game GetPlayer ::temp0
i 23 Activate ::WayOut_var ::temp1 ::temp0 False
)" });
	Fragment10(shaped);
	shaped.Read({ 0x07000800 });
	const auto judge = [&](std::vector<QuestFacts::World::Door> a_doors) {
		shaped.world.doors.clear();
		if (!a_doors.empty()) {
			shaped.world.doors["MyFragments.WayOut"] = std::move(a_doors);
		}
		Classifier classifier{ shaped.world };
		return classifier.Judge(0x07000800, 10);
	};
	const auto untold = judge({});
	CHECK(!untold.travels && untold.unknown);  // nothing says what it is
	const auto opens = judge({ { true, false, {} } });
	CHECK(!opens.travels && !opens.moves && !opens.unknown);
	const auto scripted = judge({ { true, false, { "SomeScript" } } });
	CHECK(!scripted.travels && scripted.unknown);
	CHECK(judge({ { true, true, {} } }).travels.value_or("").ends_with("the player through WayOut"));
}

TEST("quest classifier: what the player is made to activate through an alias is told by its record too, and is unsure where nothing tells it")
{
	auto shaped = Made(R"(facts 1
quest 07000800 MyQuest 2 0000 -
)",
		{ R"(script MyFragments Quest
type ::Alias_Exit_var referencealias
function - Fragment_Stage_0010_Item_00
local ::temp0 objectreference
local ::temp1 Bool
local ::temp2 actor
local ::nonevar None
i 23 GetReference ::Alias_Exit_var ::temp0
i 25 game GetPlayer ::temp2
i 23 Activate ::temp0 ::temp1 ::temp2 False
function - Fragment_Stage_0020_Item_00
param akWhat objectreference
local ::temp0 objectreference
local ::temp1 Bool
local ::temp2 actor
i 23 GetLinkedRef ::temp3 ::temp0
i 25 game GetPlayer ::temp2
i 23 Activate ::temp0 ::temp1 ::temp2 False
)" });
	Fragment10(shaped);
	shaped.sources[0x07000800].fragments.push_back({ 20, 0, "MyFragments", "Fragment_Stage_0020_Item_00" });
	shaped.Read({ 0x07000800 });
	const auto judge = [&](int a_stage) {
		Classifier classifier{ shaped.world };
		return classifier.Judge(0x07000800, a_stage);
	};
	CHECK(judge(10).unknown && !judge(10).moves);
	CHECK(judge(20).unknown);  // whatever a call gave
	shaped.world.doors["MyFragments.Alias_Exit"] = { { true, true, {} } };
	CHECK(judge(10).travels.value_or("").ends_with("the player through Alias_Exit"));
	shaped.world.doors["MyFragments.Alias_Exit"] = { { true, false, {} } };
	CHECK(!judge(10).unknown && !judge(10).moves);
	CHECK(judge(20).unknown);
}

TEST("quest classifier: a stage set by the native itself is a stage set, and a global function called by its name is unsure")
{
	const auto judge = [](std::string_view a_call) {
		auto shaped = Made("facts 1\nquest 07000800 MyQuest 2 0000 -\n", { std::format(R"(script MyFragments Quest
function - Fragment_Stage_0010_Item_00
local ::temp0 Bool
local ::nonevar None
{}
function - Fragment_Stage_0020_Item_00
local ::nonevar None
i 25 game FastTravel ::nonevar ::Marker_var
)", a_call) });
		Fragment10(shaped);
		shaped.sources[0x07000800].fragments.push_back({ 20, 0, "MyFragments", "Fragment_Stage_0020_Item_00" });
		shaped.Read({ 0x07000800 });
		Classifier classifier{ shaped.world };
		return classifier.Judge(0x07000800, 10);
	};
	CHECK(judge("i 23 SetStage self ::temp0 20").travels);
	CHECK(judge("i 23 SetCurrentStageID self ::temp0 20").travels);
	CHECK(judge("i 23 SetCurrentStageID ::Other_var ::temp0 20").unknown);
	CHECK(!judge("i 23 SetObjectiveDisplayed self ::nonevar 20").unknown);
	CHECK(judge("i 25 Utility CallGlobalFunction ::nonevar \"A\" \"B\" ::nonevar").unknown);
	CHECK(judge("i 25 utility CallGlobalFunctionNoWait ::nonevar \"A\" \"B\" ::nonevar").unknown);
}

TEST("quest reading: a property two scripts of a quest hold with different forms is neither's")
{
	QuestFacts::Quest quest;
	const auto        hold = [&](std::string_view a_name, std::vector<Form> a_forms) { QuestReading::Hold(quest.properties, quest.split, a_name, std::move(a_forms)); };
	hold("Same", { 0x07000801 });
	hold("same", { 0x07000801 });
	hold("Target", { 0x07000801 });
	hold("Other", {});  // empty in one
	hold("Other", { 0x07000802 });
	CHECK(quest.properties.size() == 3 && quest.split.empty());
	hold("target", { 0x07000802 });
	CHECK(!quest.properties.contains("Target") && quest.split.contains("Target"));
	hold("Target", { 0x07000801 });  // a third script agrees with the first
	CHECK(!quest.properties.contains("Target"));
	CHECK(quest.properties.size() == 2);

	// a stage that sets a stage of the quest it holds, or starts it: unsure, not the first script's quest and not nothing
	for (const std::string_view call : { "i 23 SetStage ::Target_var ::temp0 20", "i 23 Start ::Target_var ::temp0" }) {
		const auto judge = [&](bool a_split) {
			auto shaped = Made("facts 1\nquest 07000800 MyQuest 2 0000 -\nquest 07000801 One 2 0000 -\nquest 07000802 Two 2 0000 -\n",
				{ std::format("script MyFragments Quest\ntype ::Target_var Quest\nfunction - Fragment_Stage_0010_Item_00\nlocal ::temp0 Bool\n{}\n", call) });
			Fragment10(shaped);
			auto& mine = shaped.world.quests.at(0x07000800);
			QuestReading::Hold(mine.properties, mine.split, "Target", { 0x07000801 });
			if (a_split) {
				QuestReading::Hold(mine.properties, mine.split, "Target", { 0x07000802 });
			}
			shaped.Read({ 0x07000800 });
			Classifier classifier{ shaped.world };
			return classifier.Judge(0x07000800, 10).unknown;
		};
		CHECK(!judge(false));
		CHECK(judge(true));
	}
}

TEST("quest classifier: a stage, a scene or a line that takes the player somewhere is told from one that only takes the controls or the screen")
{
	std::string error;
	const auto  fixture = QuestFacts::Parse(R"(facts 1
quest 07000800 MyQuest 2 0000 -
scene 07000B00 MyScene 07000800 SF_MyScene -
scene 07000B01 Starts 07000800 SF_Starts -
topic 07000C00 07000800 2 17
info 07000C01 07000C00 TIF_Travels Fragment_End - - -
info 07000C02 07000C00 TIF_Sets Fragment_End - - -
info 07000C03 07000C00 TIF_Fades Fragment_End - - -
info 07000C04 07000C00 TIF_Helper Fragment_End - - -
dialogue-read
script MyQuestScript Quest
type ::Marker_var objectreference
function - TakeThem
local ::nonevar None
i 25 game FastTravel ::nonevar ::Marker_var
script Fragments:Quests:QF_MyQuest_07000800 Quest
type ::Marker_var objectreference
function - Fragment_Stage_0010_Item_00
local ::nonevar None
i 25 game FadeOutGame ::nonevar True True 0.0 1.0 False
function - Fragment_Stage_0020_Item_00
local ::nonevar None
i 25 game FadeOutGame ::nonevar True True 0.0 1.0 False
i 25 game FastTravel ::nonevar ::Marker_var
function - Fragment_Stage_0030_Item_00
local ::temp0 actor
local ::nonevar None
i 25 game DisablePlayerControls ::nonevar
i 25 game GetPlayer ::temp0
i 23 MoveTo ::temp0 ::nonevar ::Marker_var 0.0 0.0 0.0 True
script SF_MyScene Scene
type ::Marker_var objectreference
function - Fragment_End
local ::temp0 actor
local ::nonevar None
i 25 game GetPlayer ::temp0
i 23 MoveTo ::temp0 ::nonevar ::Marker_var 0.0 0.0 0.0 True
script SF_Starts Scene
type ::MyScene_var scene
function - Fragment_End
local ::nonevar None
i 23 Start ::MyScene_var ::nonevar
script TIF_Travels TopicInfo
type ::Marker_var objectreference
function - Fragment_End
local ::nonevar None
i 25 game FastTravel ::nonevar ::Marker_var
script TIF_Sets TopicInfo
function - Fragment_End
local ::temp0 quest
local ::nonevar None
i 23 GetOwningQuest self ::temp0
i 23 SetStage ::temp0 ::nonevar 20
script TIF_Fades TopicInfo
function - Fragment_End
local ::nonevar None
i 25 game FadeOutGame ::nonevar True True 0.0 1.0 False
script TIF_Helper TopicInfo
function - Fragment_End
local kmyQuest MyQuestScript
local ::nonevar None
i 23 TakeThem kmyQuest ::nonevar
fragment 07000800 10 Fragments:Quests:QF_MyQuest_07000800 - Fragment_Stage_0010_Item_00
fragment 07000800 20 Fragments:Quests:QF_MyQuest_07000800 - Fragment_Stage_0020_Item_00
fragment 07000800 30 Fragments:Quests:QF_MyQuest_07000800 - Fragment_Stage_0030_Item_00
)",
		error);
	if (!fixture) {
		Test::Fail(__FILE__, __LINE__, error);
		return;
	}
	Classifier classifier{ fixture->world };
	CHECK(classifier.Judge(0x07000800, 10).moves);
	CHECK(!classifier.Judge(0x07000800, 10).travels);
	CHECK(classifier.Judge(0x07000800, 20).travels.value_or("").ends_with("FastTravel Marker"));
	CHECK(classifier.Judge(0x07000800, 30).moves.value_or("").ends_with("DisablePlayerControls"));  // questscan's: the first thing found
	CHECK(classifier.Judge(0x07000800, 30).travels.value_or("").ends_with("MoveTo Marker"));
	CHECK(classifier.JudgeScene(0x07000B00).travels);
	CHECK(!classifier.JudgeScene(0x07000B01).travels);  // the scene it starts moves them, and is listed itself
	CHECK(classifier.JudgeLine(0x07000C01).travels);
	CHECK(!classifier.JudgeLine(0x07000C02).travels);  // its stage does, which a friend's game is given
	CHECK(!classifier.JudgeLine(0x07000C03).travels);
	CHECK(classifier.JudgeLine(0x07000C04).travels.value_or("").ends_with("FastTravel Marker"));  // through its quest's script
}

TEST("quest classifier: quest by quest, what our rules by hand say of the game's own next to what the data tells, as a table (skipped without the game)")
{
	std::string why;
	auto        in = LoadOrder(why);
	if (!in) {
		Test::Print("  skipped: %s\n", why.c_str());
		return;
	}
	std::vector<Form> rows;
	for (const auto& [form, q] : in->quests) {
		if (MasterKey(form) >> 24 <= 3) {
			rows.push_back(form);
		}
	}
	NoteDoors(*in);
	std::set<Form> read;
	for (const auto form : rows) {
		const auto& q = in->quests.at(form);
		const auto  key = MasterKey(form);
		const auto  file = static_cast<std::uint8_t>(key >> 24);
		if (!q.stages.empty() && (QuestFilter::Watched({ key & 0xFFFFFF, q.untyped.type, q.untyped.objectives > 0, in->shaped.world.quests.at(form).editorId }) || QuestFilter::IsSafe(file, key & 0xFFFFFF) ||
									 QuestFilter::IsSilent(file, key & 0xFFFFFF) || QuestFilter::IsCompanionQuest(file, key & 0xFFFFFF) || RadiantRules::IsRadiant(file, key & 0xFFFFFF))) {
			read.insert(form);
		}
	}
	in->shaped.Read({ read.begin(), read.end() });
	// the goals questscan finds in the game's own quests are found by the walk a quest mod gets
	{
		Classifier                                                  finder{ in->shaped.world };
		std::ofstream                                               list{ *SourceTree::Root() / "build" / "questfacts" / "game" / "goals.txt" };
		std::set<std::tuple<int, std::uint32_t, int, int>>          counted;
		std::size_t                                                 harmless = 0, known = 0;
		for (const auto form : read) {
			const auto key = MasterKey(form);
			std::vector<QuestClassifier::NoGoal> dropped, harms;
			for (const auto& goal : finder.Goals(form, in->quests.at(form).stages, &dropped, &harms)) {
				list << std::format("{:08X} {} stage {} objective {} next {} {}\n", form, in->shaped.world.quests.at(form).editorId, goal.stage, goal.objective, goal.next, goal.rule == QuestClassifier::GoalRule::kCounted ? "counted" : goal.rule == QuestClassifier::GoalRule::kOwnOrder ? "own order" : "harmless");
				if (goal.rule == QuestClassifier::GoalRule::kCounted) {
					counted.emplace(static_cast<int>(key >> 24), key & 0xFFFFFF, goal.stage, goal.objective);
				} else {
					++harmless;
				}
			}
			for (const auto& [stage, does] : dropped) {
				list << std::format("nogoal {} stage {}: {}\n", in->shaped.world.quests.at(form).editorId, stage, does);
			}
			for (const auto& [stage, does] : harms) {
				const bool row = std::ranges::any_of(StageRules::OPEN_GOALS, [&](const auto& r) { return static_cast<std::uint32_t>(r.file) == key >> 24 && r.quest == (key & 0xFFFFFF) && r.stage == stage; });
				list << std::format("harm {} stage {}: {}{}\n", in->shaped.world.quests.at(form).editorId, stage, does, row ? " (a hand row)" : "");
			}
		}
		for (const auto& row : StageRules::OPEN_GOALS) {
			const bool found = counted.contains({ row.file, row.quest, row.stage, row.objective });
			known += found;
			if (!found) {
				Test::Fail(__FILE__, __LINE__, std::format("not found: file {} quest {:06X} stage {} objective {}", row.file, row.quest, row.stage, row.objective));
			}
		}
		Test::Print("  goals: %zu of questscan's %zu found, %zu counted in all, %zu harmless\n", known, std::size(StageRules::OPEN_GOALS), counted.size(), harmless);
	}
	// quest by quest, what the rules by hand say and what the data tells: for a person to read (build/questfacts/game)
	std::ofstream table{ *SourceTree::Root() / "build" / "questfacts" / "game" / "by-quest.tsv" };
	table << "quest\tid\ttype\tby hand\tby itself\tstages\tmoves by both\tmoves by hand only\tmoves by itself only\thostile by both\thostile by hand only\thostile by itself only\twaits differ\tunknown\n";
	std::map<std::string, std::map<std::uint32_t, PluginFills::Quest>> fills;
	const auto        data = GameFiles::Data(why);
	std::map<std::string, std::size_t> kinds;
	Classifier        byQuest{ in->shaped.world };
	for (const auto& [form, q] : in->quests) {
		const auto key = MasterKey(form);
		const auto file = static_cast<std::uint8_t>(key >> 24);
		const auto local = key & 0xFFFFFF;
		if (key >> 24 > 3) {
			continue;
		}
		if (!fills.contains(q.plugin)) {
			std::ifstream in2{ *data / q.plugin, std::ios::binary };
			fills[q.plugin] = PluginFills::Read(in2, q.plugin).value_or(std::map<std::uint32_t, PluginFills::Quest>{});
		}
		const auto& facts = in->shaped.world.quests.at(form);
		const auto  radiant = RadiantRules::ShareOf(file, local);
		const auto  byHand = radiant == RadiantRules::Share::kShared                                                                    ? "by its run"
		                     : radiant == RadiantRules::Share::kLeftAlone || QuestFilter::IsPerGame(file, local)                             ? "each game's own"
		                     : QuestFilter::Watched({ local, q.untyped.type, q.untyped.objectives > 0, facts.editorId })                     ? "by its stages"
		                     : QuestFilter::IsSafe(file, local) || QuestFilter::IsSilent(file, local) || QuestFilter::IsCompanionQuest(file, local) ? "by its stages (listed)"
		                                                                                                                                         : "no";
		auto content = q.untyped;
		content.type = 0;
		const auto it = fills[q.plugin].find(local);
		const bool each = it != fills[q.plugin].end() && it->second.EachGames() && it->second.objectives > 0;
		const bool story = (q.untyped.type == 0 || QuestFilter::IsSharedType(q.untyped.type)) && QuestFilter::IsUntypedStory(content);
		const auto byItself = each ? "by its run" : story ? "by its stages" : "no";
		if (byHand == std::string_view{ "no" } && !story) {
			continue;
		}
		++kinds[std::format("{} / {}", byHand, byItself)];
		const auto judgedHere = read.contains(form);
		QuestClassifierReport::Against a;
		if (judgedHere) {
			for (const int stage : q.stages) {
				QuestClassifierReport::Add(a, JudgedOf(form, stage, byQuest.Judge(form, stage)));
			}
		}
		table << std::format("{}\t{} {:06X}\t{}\t{}\t{}\t{}", facts.editorId, q.plugin, local, q.untyped.type, byHand, byItself, judgedHere ? std::to_string(q.stages.size()) : "not judged");
		table << std::format("\t{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\n", a.movesBoth, a.movesHandOnly, a.movesDerivedOnly, a.hostileBoth, a.hostileHandOnly, a.hostileDerivedOnly, a.waitsDiffer, a.unknown);
	}
	std::ofstream reasons{ *SourceTree::Root() / "build" / "questfacts" / "game" / "by-quest-differences.txt" };
	for (const auto form : read) {
		for (const int stage : in->quests.at(form).stages) {
			const auto                     v = byQuest.Judge(form, stage);
			QuestClassifierReport::Against a;
			QuestClassifierReport::Add(a, JudgedOf(form, stage, v));
			for (const auto& d : a.differences) {
				reasons << in->shaped.world.quests.at(form).editorId << " " << d << " | " << QuestClassifierReport::Words(v) << "\n";
			}
		}
	}
	for (const auto& [kind, count] : kinds) {
		Test::Print("  shared, by hand / by itself: %s: %zu\n", kind.c_str(), count);
	}
}

TEST("quest classifier: the installed game's scenes and lines that take the player somewhere with no stage doing it, listed (skipped without the game)")
{
	std::string why;
	auto        in = LoadOrder(why);
	if (!in) {
		Test::Print("  skipped: %s\n", why.c_str());
		return;
	}
	const auto [masters, mods] = Judged(*in);
	auto all = masters;
	all.insert(all.end(), mods.begin(), mods.end());
	for (const auto& [form, q] : in->quests) {
		if (MasterKey(form) >> 24 > 3 && QuestFilter::IsUntypedStory(q.untyped)) {
			all.push_back(form);  // Vault 88's
		}
	}
	in->shaped.Read(all);
	const std::set<Form> shared(masters.begin(), masters.end());
	const auto&          world = in->shaped.world;
	Classifier           classifier{ world };
	std::ofstream        report{ *SourceTree::Root() / "build" / "questfacts" / "game" / "travels.txt" };
	std::size_t          ours = 0, others = 0, unknown = 0;
	const auto           note = [&](const char* a_what, Form a_form, Form a_quest, const QuestClassifier::Talk& a_talk) {
		if (a_talk.effects.unknown) {
			unknown += shared.contains(a_quest);
		}
		if (!a_talk.travels) {
			return;
		}
		++(shared.contains(a_quest) ? ours : others);
		const auto* q = world.QuestOf(a_quest);
		report << std::format("{} {} {:08X} of {:08X} {}: {}; sets", shared.contains(a_quest) ? "shared" : "not-shared", a_what, a_form, a_quest, q ? q->editorId : "?", *a_talk.travels);
		for (const auto& [quest, stage] : a_talk.sets) {
			report << std::format(" {:08X}:{}", quest, stage);
		}
		report << "\n";
	};
	for (const auto& [form, scene] : world.scenes) {
		note("scene", form, scene.quest, classifier.JudgeScene(form));
	}
	for (const auto& [form, info] : world.infos) {
		note("line", form, info.quest, classifier.JudgeLine(form));
	}
	for (const auto form : all) {
		for (const int stage : in->quests.at(form).stages) {
			const auto v = classifier.Judge(form, stage);
			if (v.travels) {
				report << std::format("stage {:08X} {} {}: {}\n", form, world.quests.at(form).editorId, stage, *v.travels);
			}
			if (MasterKey(form) >> 24 > 3) {
				report << std::format("story {:08X} {} {}: {}\n", form, world.quests.at(form).editorId, stage, QuestClassifierReport::Words(v));
			}
		}
	}
	Test::Print("  %zu scenes and lines of shared quests, %zu of others; %zu of the shared quests' could not be told\n", ours, others, unknown);
}

TEST("scene classifier: NPCs alone speak only when every speaker is told: one filled from another alias may be the player, so the scene and its stage are unknown")
{
	std::string error;
	const auto  fixture = QuestFacts::Parse(R"(facts 1
quest 07000800 MyQuest 2 0000 -
scene 07000B00 Told 07000800 - 10
scene-detail 07000B00 0 -
scene-speaker 07000B00 1 unique
scene-action 07000B00 0 1 - - - -
scene 07000B01 Untold 07000800 - 20
scene-detail 07000B01 0 -
scene-speaker 07000B01 2 unknown
scene-action 07000B01 0 2 - - - -
dialogue-read
)",
		error);
	REQUIRE(fixture);
	Classifier                    classifier{ fixture->world };
	const SceneClassifier::Reader talk{ fixture->world, classifier };
	CHECK(talk.Scene(0x07000B00)->kind == SceneClassifier::Kind::kWatchedAdvance);
	CHECK(talk.Scene(0x07000B01)->kind == SceneClassifier::Kind::kUnknown);
	CHECK(SceneClassifier::Words(*talk.Scene(0x07000B01)).find("who speaks can't be told") != std::string::npos);
	CHECK(talk.Stage(0x07000800, 10)->kind == SceneClassifier::Kind::kWatchedAdvance);
	CHECK(talk.Stage(0x07000800, 20)->kind == SceneClassifier::Kind::kUnknown);
}

TEST("quest filter: a story filed under no type is told by an objective, a journal or a conversation the player answers in, and running once")
{
	using QuestFilter::IsUntypedStory;
	CHECK(IsUntypedStory({ 0, 0x100, 8, true, false }));   // a journal
	CHECK(IsUntypedStory({ 0, 0x100, 17, false, true }));  // no journal, the player answers in its scenes
	CHECK(IsUntypedStory({ 0, 0x011, 18, true, true }));   // starts with the game, never repeats
	CHECK(!IsUntypedStory({ 0, 0x100, 1, false, false }));  // an event with a marker: an airdrop
	CHECK(!IsUntypedStory({ 0, 0x100, 0, true, true }));   // nothing to do: a companion's talks, a place's people
	CHECK(!IsUntypedStory({ 0, 0x019, 2, true, false }));  // the followers' own quest: started with the game, repeatable
	CHECK(!IsUntypedStory({ 0, 0x400, 7, true, true }));   // a radiant job
	CHECK(!IsUntypedStory({ 6, 0x100, 1, true, true }));   // miscellaneous: a pointer to another quest
	CHECK(!IsUntypedStory({ 7, 0x100, 1, true, true }));   // shared by its type already
}

TEST("quest filter: a mod's repeatable jobs are in the plan by themselves, and what is left out says why")
{
	using QuestFilter::InPlan;
	using QuestFilter::WhyNoStory;
	// America Rising 2's, as its file has them
	CHECK(InPlan({ 7, 0x400, 2, true, true }));    // AR_RQ01: a journal, and it can run again
	CHECK(InPlan({ 7, 0x000, 3, false, true }));   // AR_RQ04: no journal, the player answers in its scenes
	CHECK(InPlan({ 0, 0x100, 8, true, false }));   // a story, as before
	CHECK(InPlan({ 0, 0x400, 7, true, true }));    // a job filed under no type
	CHECK(QuestFilter::RunsAgain(0x400) && !QuestFilter::RunsAgain(0x500) && !QuestFilter::RunsAgain(0x011));
	// Whether it runs is no part of it: a job that runs now is a job, and a story started with the game a story.
	CHECK(InPlan({ 0, QuestFilter::RecordFlags(0x401), 7, true, true }) && QuestFilter::RunsAgain(QuestFilter::RecordFlags(0x401)));
	CHECK(!QuestFilter::RunsAgain(QuestFilter::RecordFlags(0x010)) && !QuestFilter::RunsAgain(QuestFilter::RecordFlags(0x011)));
	// A main story whose author left "runs once" off picks nothing and no event hands it out: shared as a story, late joiners too.
	CHECK(!QuestFilter::RunsByRuns(0x000, false, false));
	CHECK(QuestFilter::RunsByRuns(0x000, true, false) && QuestFilter::RunsByRuns(0x400, false, true) && !QuestFilter::RunsByRuns(0x100, true, true));
	const QuestFilter::Untyped encounter{ 6, 0x000, 1, false, false }, event{ 0, 0x000, 1, false, false }, tracker{ 0, 0x019, 2, true, false };
	for (const auto& quest : { encounter, event, tracker }) {
		CHECK(!InPlan(quest) && !WhyNoStory(quest).empty());
	}
	CHECK(!InPlan({ 0, 0x100, 0, true, true }) && WhyNoStory({ 0, 0x100, 0, true, true }).empty());  // nothing to do in it: no word of it
	CHECK(WhyNoStory({ 7, 0x400, 2, true, true }).empty());
}

TEST("quest filter: of the installed game's quests of no type, the rule lets in only those a list shares today, and all of Vault 88's story (skipped without the game)")
{
	std::string why;
	const auto  in = LoadOrder(why);
	if (!in) {
		Test::Print("  skipped: %s\n", why.c_str());
		return;
	}
	std::size_t untyped = 0, let = 0, vault = 0, missed = 0;
	bool        vaultHere = false;  // the add-on with Vault 88 is installed
	for (const auto& [form, q] : in->quests) {
		const auto& facts = in->shaped.world.quests.at(form);
		vaultHere |= facts.editorId.starts_with("DLC06");
		if (facts.type != 0) {
			continue;
		}
		const auto key = MasterKey(form);
		const auto file = static_cast<std::uint8_t>(key >> 24);
		const bool story = QuestFilter::IsUntypedStory(q.untyped);
		if (key >> 24 > 3) {
			vault += story && facts.editorId.starts_with("DLC06");
			continue;
		}
		++untyped;
		let += story;
		const auto local = key & 0xFFFFFF;
		const bool listed = QuestFilter::IsSafe(file, local) || QuestFilter::IsCompanionQuest(file, local) || QuestFilter::Watched({ form, 0, q.objectives, facts.editorId });
		if (story && !listed) {
			Test::Fail(__FILE__, __LINE__, "let in, though nothing shares it: " + facts.editorId);
		}
		missed += !story && q.objectives && QuestFilter::IsSafe(file, local);
	}
	Test::Print("  %zu quests of no type in the story masters: %zu let in, %zu of SAFE's with objectives left out; %zu of Vault 88's let in\n", untyped, let, missed, vault);
	CHECK(let >= 25);
	CHECK(vault == (vaultHere ? 8u : 0u));
}

TEST("quest classifier: a mod kept outside the game, F4MP_QUESTFACTS_MOD its plugin's path: its stories, stage by stage (skipped without it)")
{
	const auto  mod = GameFiles::Env("F4MP_QUESTFACTS_MOD");
	std::string why = "F4MP_QUESTFACTS_MOD is not set";
	auto        in = mod ? LoadOrder(why, *mod) : std::nullopt;
	if (!in) {
		Test::Print("  skipped: %s\n", why.c_str());
		return;
	}
	const auto        plugin = std::filesystem::path{ *mod }.filename().string();
	std::vector<Form> ours;
	for (const auto& [form, q] : in->quests) {
		const auto& facts = in->shaped.world.quests.at(form);
		if (q.plugin == plugin && (QuestFilter::IsUntypedStory(q.untyped) || QuestFilter::Watched({ form, q.untyped.type, q.objectives, facts.editorId }))) {
			ours.push_back(form);
		}
	}
	NoteDoors(*in, *mod);
	in->shaped.Read(ours);
	const auto&             world = in->shaped.world;
	Classifier              classifier{ world };
	const std::set<Form>    set(ours.begin(), ours.end());
	SceneClassifier::Reader talk{ world, classifier, &set };
	std::ofstream           report{ *SourceTree::Root() / "build" / "questfacts" / "mod" / "report.txt" };
	for (const auto& [form, v] : talk.Scenes()) {
		report << std::format("scene {:08X} {:08X} {}\n", form, v.quest, SceneClassifier::Words(v));
	}
	std::size_t total[8] = {};
	for (const auto form : ours) {
		const auto& q = in->quests.at(form);
		std::size_t n[8] = {};  // stages, moves, hostile for sure, hostile maybe, waits, set by talking, by watching or untold, unknown
		for (const int stage : q.stages) {
			const auto v = classifier.Judge(form, stage);
			const auto t = talk.Stage(form, stage);
			const bool sure = std::ranges::any_of(v.hostile, [](const auto& r) { return r.sure; });
			++n[0];
			n[1] += v.moves.has_value();
			n[2] += sure;
			n[3] += !sure && v.hostileChain;
			n[4] += v.wait > 0;
			n[5] += t && t->kind == SceneClassifier::Kind::kTalkAdvance;
			n[6] += t && t->kind != SceneClassifier::Kind::kTalkAdvance;
			n[7] += v.unknown;
			// America Rising 2: a door bar lifted, and the way through the Institute's teleporter
			if (plugin == "AmericaRising2.esm" && world.quests.at(form).editorId == "AR_MQ102" && stage == 120) {
				CHECK(!v.moves);
			}
			if (plugin == "AmericaRising2.esm" && world.quests.at(form).editorId == "AR_MQ206Enclave" && stage == 2000) {
				CHECK(v.travels);
			}
			report << std::format("{:08X} {} stage {}: {}{}\n", form, world.quests.at(form).editorId, stage, QuestClassifierReport::Words(v), t ? "; dialogue: " + SceneClassifier::Words(*t) : "");
		}
		std::vector<QuestClassifier::NoGoal> dropped, harms;
		for (const auto& goal : classifier.Goals(form, q.stages, &dropped, &harms)) {
			report << std::format("goal {:08X} {} stage {} objective {} next {} {}\n", form, world.quests.at(form).editorId, goal.stage, goal.objective, goal.next, goal.rule == QuestClassifier::GoalRule::kCounted ? "counted" : goal.rule == QuestClassifier::GoalRule::kOwnOrder ? "own order" : "harmless");
		}
		for (const auto& [stage, does] : dropped) {
			report << std::format("nogoal {} stage {}: {}\n", world.quests.at(form).editorId, stage, does);
		}
		for (const auto& [stage, does] : harms) {
			report << std::format("harm {} stage {}: {}\n", world.quests.at(form).editorId, stage, does);
		}
		report << std::format("quest {:08X} {} type {} stages {} moves {} hostile {} maybe {} waits {} talk {} watched {} unknown {}\n", form, world.quests.at(form).editorId, q.untyped.type, n[0], n[1],
			n[2], n[3], n[4], n[5], n[6], n[7]);
		for (std::size_t k = 0; k < 8; ++k) {
			total[k] += n[k];
		}
	}
	Test::Print("  %zu quests: %zu stages, %zu move, %zu hostile, %zu maybe hostile, %zu wait, %zu set by talking, %zu by watching or untold, %zu unknown\n", ours.size(), total[0], total[1], total[2],
		total[3], total[4], total[5], total[6], total[7]);
}

TEST("quest classifier: the conversations read from a plugin's file are the ones questfacts.cs reads, for every plugin installed")
{
	std::string why;
	const auto  data = GameFiles::Data(why);
	const auto  in = LoadOrder(why);
	if (!data || !in) {
		Test::Print("  skipped: %s\n", why.c_str());
		return;
	}
	std::map<std::string, std::set<std::uint32_t>> talk;
	std::set<std::string>                          plugins;
	for (const auto& [form, q] : in->quests) {
		plugins.insert(q.plugin);
		if (q.untyped.talks) {
			talk[q.plugin].insert((form >> 24) == 0xFE ? form & 0xFFF : form & 0xFFFFFF);
		}
	}
	std::size_t quests = 0;
	for (const auto& plugin : plugins) {
		std::ifstream file{ *data / plugin, std::ios::binary };
		const auto    found = PluginTalks::Read(file);
		CHECK(found.whole);
		quests += found.quests.size();
		if (plugin.find("Fallout4.esm") == std::string::npos) {  // the add-ons lay scenes under its quests
			CHECK(found.quests == talk[plugin]);
		} else {
			CHECK(std::ranges::includes(talk[plugin], found.quests));
		}
	}
	Test::Print("  %zu quests of %zu plugins\n", quests, plugins.size());
}

namespace
{
	// The goals found in a quest whose stages run these, each "stage: code", its own functions after them. A stage given again
	// has another entry.
	std::vector<QuestClassifier::Goal> GoalsOf(const std::vector<std::pair<int, std::string>>& a_stages, const std::string& a_functions = {}, std::vector<QuestClassifier::NoGoal>* a_dropped = nullptr)
	{
		std::string text = "script MyFragments Quest\ntype Count Int\ntype ::Hero_var actor\ntype ::Caps_var form\ntype ::Friend_var actor\ntype ::Talk_var scene\ntype ::Note_var message\ntype ::Ding_var sound\ntype ::Spot_var referencealias\ntype ::Word_var keyword\ntype ::Other_var quest\ntype ::Lost_var Lost\n";
		std::map<int, int> items;
		for (const auto& [stage, code] : a_stages) {
			text += std::format("function - Fragment_Stage_{:04}_Item_{:02}\nlocal ::temp0 actor\nlocal ::temp1 Bool\nlocal ::temp2 Int\nlocal ::nonevar None\n{}", stage, items[stage]++, code);
		}
		text += a_functions;
		auto shaped = Made("facts 1\nquest 07000800 MyQuest 2 0000 -\nprop 07000800 Hero 00000014\n", { text });
		for (const auto native : { "Debug", "Utility", "Message", "Sound", "ReferenceAlias", "Keyword", "Actor", "Scene" }) {
			shaped.scripts[native] = PexText{ std::format("script {} ScriptObject\n", native) }.Bytes();
		}
		std::vector<int> stages;
		items.clear();
		for (const auto& [stage, code] : a_stages) {
			const int item = items[stage]++;
			shaped.sources[0x07000800].fragments.push_back({ stage, item, "MyFragments", std::format("Fragment_Stage_{:04}_Item_{:02}", stage, item) });
			stages.push_back(stage);
		}
		shaped.Read({ 0x07000800 });
		Classifier classifier{ shaped.world };
		return classifier.Goals(0x07000800, stages, a_dropped);
	}

	std::string Shows(int a_objective) { return std::format("i 23 SetObjectiveDisplayed self ::nonevar {} True False\n", a_objective); }
	std::string Closes(int a_objective) { return std::format("i 23 SetObjectiveCompleted self ::nonevar {} True\n", a_objective); }
	std::string Sets(int a_stage) { return std::format("i 23 SetStage self ::temp1 {}\n", a_stage); }
	std::string Calls(std::string_view a_function) { return std::format("i 23 {} self ::nonevar\n", a_function); }
	std::string Asks(int a_stage) { return std::format("i 23 GetStageDone self ::temp1 {}\ni 22 ::temp1 2\n", a_stage); }

	constexpr auto COUNTED = QuestClassifier::GoalRule::kCounted;
	constexpr auto HARMLESS = QuestClassifier::GoalRule::kHarmless;
	const std::string COUNT = "function - Placed\nlocal ::temp2 Int\nlocal ::nonevar None\nlocal ::temp1 Bool\ni 1 ::temp2 Count 1\ni 13 Count ::temp2\n" + Sets(120);
}

TEST("quest goals: goals one stage shows together, each closed by a stage that leads to the same count, but the last")
{
	using Goals = std::vector<QuestClassifier::Goal>;
	CHECK((GoalsOf({ { 110, Shows(21) + Shows(22) + Shows(23) }, { 111, Closes(21) + Calls("Placed") }, { 112, Closes(22) + Calls("Placed") }, { 113, Closes(23) + Calls("Placed") }, { 120, "" } }, COUNT) ==
		   Goals{ { 111, 21, -1, COUNTED }, { 112, 22, -1, COUNTED }, { 113, 23, -1, HARMLESS } }));
	// shown together and setting the same next stage, with no function between
	const auto next = GoalsOf({ { 10, Shows(1) + Shows(2) }, { 20, Closes(1) + Sets(40) }, { 30, Closes(2) + Sets(40) }, { 40, "" } });
	REQUIRE(!next.empty());
	CHECK((next[0] == QuestClassifier::Goal{ 20, 1, -1, COUNTED }));
}

TEST("quest goals: a count or a check that several stages lead to is one, though no stage shows them together or they show nothing")
{
	using Goals = std::vector<QuestClassifier::Goal>;
	CHECK((GoalsOf({ { 10, Calls("Placed") }, { 20, Calls("Placed") }, { 120, "" } }, COUNT) == Goals{ { 10, -1, 120, COUNTED } }));
	const std::string both = "function - Both\nlocal ::temp1 Bool\nlocal ::nonevar None\n" + Asks(10) + Asks(20) + Sets(50);
	CHECK((GoalsOf({ { 10, Calls("Both") }, { 20, Calls("Both") }, { 50, "" } }, both) == Goals{ { 10, -1, 50, COUNTED } }));
	CHECK((GoalsOf({ { 10, Asks(20) + Sets(50) }, { 20, Asks(10) + Sets(50) }, { 50, "" } }) == Goals{ { 10, -1, 50, COUNTED } }));
	// the quest's script reached by a cast, as a fragment written by hand does
	const std::string cast = "i 14 ::temp0 self\ni 14 ::temp3 ::temp0\ni 23 Placed ::temp3 ::nonevar\n";
	CHECK((GoalsOf({ { 10, "local ::temp3 MyFragments\n" + cast }, { 20, "local ::temp3 MyFragments\n" + cast }, { 120, "" } }, COUNT) == Goals{ { 10, -1, 120, COUNTED } }));
	// one objective done or failed, through one function that ends the quest by a stage: two ways it can end
	CHECK((GoalsOf({ { 10, Closes(1) + Calls("Placed") }, { 20, Closes(1) + Calls("Placed") }, { 120, "" } }, COUNT) == Goals{ { 10, 1, -1, HARMLESS }, { 20, 1, -1, HARMLESS } }));
	// a tally that sets no stage leads nowhere
	CHECK(GoalsOf({ { 10, Calls("Tally") }, { 20, Calls("Tally") } }, "function - Tally\nlocal ::temp2 Int\ni 1 ::temp2 Count 1\ni 13 Count ::temp2\n").empty());
	// the higher of the two may show an objective of its own; a higher step that asks nothing after the lower one may not
	CHECK((GoalsOf({ { 10, Closes(1) + Asks(20) + Sets(50) }, { 20, Closes(2) + Shows(3) + Asks(10) + Sets(50) }, { 50, "" } }) == Goals{ { 10, 1, -1, COUNTED } }));
	CHECK(GoalsOf({ { 10, Asks(20) + Sets(50) }, { 20, Shows(3) + Sets(50) }, { 50, "" } }).empty());
	// a function that only does one thing after another counts nothing, nor do steps that ask nothing of each other
	CHECK(GoalsOf({ { 10, Calls("Next") }, { 20, Calls("Next") }, { 50, "" } }, "function - Next\nlocal ::temp1 Bool\nlocal ::nonevar None\n" + Sets(50)).empty());
	CHECK(GoalsOf({ { 10, Sets(50) }, { 20, Sets(50) }, { 50, "" } }).empty());
}

TEST("quest goals: one that takes something, moves somebody, ends the quest or shows the next step is no harmless one")
{
	using Goals = std::vector<QuestClassifier::Goal>;
	CHECK((GoalsOf({ { 10, Closes(1) } }) == Goals{ { 10, 1, -1, HARMLESS } }));
	CHECK(GoalsOf({ { 10, Closes(1) + Shows(2) } }).empty());
	CHECK(GoalsOf({ { 10, Closes(1) + Calls("Stop") } }).empty());
	CHECK(GoalsOf({ { 10, Closes(1) + Sets(20) }, { 20, Calls("Stop") } }).empty());
	CHECK(GoalsOf({ { 10, Closes(1) + "i 23 RemoveItem ::Hero_var ::nonevar ::Caps_var 5 False None\n" } }).empty());
	CHECK(GoalsOf({ { 10, Closes(1) + "i 25 game GetPlayer ::temp0\ni 23 RemoveAllItems ::temp0 ::nonevar None False False\n" } }).empty());
	CHECK(GoalsOf({ { 10, Closes(1) + "i 23 MoveTo ::Hero_var ::nonevar ::Hero_var 0.0 0.0 0.0 True\n" } }).empty());
	CHECK(GoalsOf({ { 10, Closes(1) + "i 23 Kill ::Friend_var ::nonevar None\n" } }).empty());  // nor anybody else
	CHECK(GoalsOf({ { 10, Closes(1) + "i 23 Start ::Talk_var ::nonevar\n" } }).empty());
	CHECK(GoalsOf({ { 10, Closes(1) + "i 23 SendCustomEvent self ::nonevar \"Done\" None\n" } }).empty());  // what that does, the walk can't tell
}

TEST("quest goals: a stage whose objective is shown only at a higher stage, or by an entry that sets a higher one, is a goal that comes after those")
{
	using Goals = std::vector<QuestClassifier::Goal>;
	constexpr auto    OWN = QuestClassifier::GoalRule::kOwnOrder;
	const std::string costs = "i 23 Disable ::Friend_var ::nonevar False\n";
	CHECK((GoalsOf({ { 20, Shows(1) + Sets(40) }, { 30, Closes(1) + costs }, { 40, "" } }) == Goals{ { 30, 1, 40, OWN, { 40 } } }));
	CHECK((GoalsOf({ { 20, Shows(1) + Sets(40) }, { 30, Closes(1) + costs }, { 40, Sets(50) }, { 50, "" } }) == Goals{ { 30, 1, 50, OWN, { 40 } } }));
	CHECK((GoalsOf({ { 30, Closes(1) + costs }, { 40, Shows(1) } }) == Goals{ { 30, 1, 40, OWN, { 40 } } }));
	CHECK((GoalsOf({ { 20, Shows(1) + Sets(40) }, { 30, Closes(1) + Shows(2) }, { 40, "" } }) == Goals{ { 30, 1, 40, OWN, { 40 } } }));  // the next step, shown in no other way
	CHECK((GoalsOf({ { 20, Shows(1) + Sets(40) }, { 30, Closes(1) }, { 40, "" } }) == Goals{ { 30, 1, -1, HARMLESS } }));
	std::vector<QuestClassifier::NoGoal> dropped;
	CHECK(GoalsOf({ { 20, Shows(1) + Sets(25) }, { 25, "" }, { 30, Closes(1) + costs }, { 40, "" } }, {}, &dropped).empty());  // 40 is a step after it
	CHECK(dropped.size() == 1);
	// shown before it as well, it has its usual place; and so it has if only itself leads on to the higher one
	CHECK(GoalsOf({ { 20, Shows(1) }, { 30, Closes(1) + Shows(2) }, { 40, Closes(2) + Shows(1) } }).empty());
	CHECK(GoalsOf({ { 20, Shows(1) }, { 30, Closes(1) + costs }, { 40, Shows(1) } }).empty());
	CHECK(GoalsOf({ { 20, Shows(1) + Sets(30) }, { 30, Closes(1) + Sets(40) + costs }, { 40, "" } }).empty());
	CHECK(GoalsOf({ { 20, Shows(1) + Sets(40) }, { 30, Closes(1) + Calls("Stop") }, { 40, "" } }).empty());  // it ends the quest
}

TEST("quest goals: a higher stage set by another entry, or only on a condition, doesn't make the stage that closes the objective a late one")
{
	using Goals = std::vector<QuestClassifier::Goal>;
	constexpr auto    OWN = QuestClassifier::GoalRule::kOwnOrder;
	const std::string costs = "i 23 Disable ::Friend_var ::nonevar False\n";
	// AR_SQ02 420: one entry shows the objective, the other sets 440, and their conditions are never both true
	CHECK(GoalsOf({ { 20, Shows(1) }, { 20, Sets(40) }, { 30, Closes(1) + costs }, { 40, "" } }).empty());
	CHECK(GoalsOf({ { 20, Sets(40) }, { 20, Shows(1) }, { 30, Closes(1) + costs }, { 40, "" } }).empty());
	CHECK(GoalsOf({ { 20, Shows(1) + Asks(10) + Sets(40) }, { 30, Closes(1) + costs }, { 40, "" } }).empty());
	CHECK(GoalsOf({ { 20, Shows(1) + Sets(40) }, { 20, Shows(1) }, { 30, Closes(1) + costs }, { 40, "" } }).empty());  // one entry shows it with no more
	CHECK((GoalsOf({ { 20, Shows(1) + Sets(40) }, { 20, Shows(1) + Sets(50) }, { 30, Closes(1) + costs }, { 40, "" }, { 50, "" } }) == Goals{ { 30, 1, 50, OWN, { 40, 50 } } }));
}

TEST("quest goals: a late goal's order reaches as far as the stages that set the one which shows its objective, on whatever condition")
{
	using Goals = std::vector<QuestClassifier::Goal>;
	constexpr auto    OWN = QuestClassifier::GoalRule::kOwnOrder;
	const std::string costs = "i 23 Disable ::Friend_var ::nonevar False\n";
	// DLC06MQ03: 150 sets 145 unless 110 is done, and 145 shows what 110 closes
	CHECK((GoalsOf({ { 110, Closes(60) + costs }, { 145, Shows(60) }, { 150, Asks(110) + Sets(145) } }) == Goals{ { 110, 60, 150, OWN, { 145, 150 } } }));
	CHECK((GoalsOf({ { 110, Closes(60) + costs }, { 145, Shows(60) }, { 150, Calls("Look") }, { 160, Sets(150) } }, "function - Look\nlocal ::temp1 Bool\nlocal ::nonevar None\n" + Asks(110) + Sets(145)) ==
		   Goals{ { 110, 60, 160, OWN, { 145, 150, 160 } } }));
	// one that sets it and is lower is no stage to wait for, nor is the closing one itself
	CHECK((GoalsOf({ { 100, Sets(145) }, { 110, Closes(60) + costs + Sets(145) }, { 145, Shows(60) } }) == Goals{ { 110, 60, 145, OWN, { 145 } } }));
}

TEST("quest goals: a late goal that kills somebody, takes an item of the player's, or starts or ends a quest is refused with what it does, and one that starts a scene is not")
{
	using Goals = std::vector<QuestClassifier::Goal>;
	constexpr auto OWN = QuestClassifier::GoalRule::kOwnOrder;
	const auto     late = [](const std::string& a_does, std::vector<QuestClassifier::NoGoal>* a_dropped = nullptr) {
        return GoalsOf({ { 30, Closes(1) + a_does }, { 40, Shows(1) }, { 60, Calls("Stop") } }, "function - Over\nlocal ::nonevar None\n" + Calls("Stop"), a_dropped);
	};
	for (const std::string does : { "i 23 Start ::Talk_var ::nonevar\n", "i 23 Stop ::Talk_var ::nonevar\n", "i 23 MoveTo ::Friend_var ::nonevar ::Hero_var 0.0 0.0 0.0 True\n" }) {
		CHECK((late(does) == Goals{ { 30, 1, 40, OWN, { 40 } } }));
	}
	for (const std::string does : { "i 23 Kill ::Friend_var ::nonevar None\n", "i 23 RemoveItem ::Hero_var ::nonevar ::Caps_var 5 False None\n", "i 23 Start ::Other_var ::temp1\n", "i 23 Stop ::Other_var ::nonevar\n",
			 "i 23 Over self ::nonevar\n", "i 23 SetStage self ::temp1 60\n" }) {
		std::vector<QuestClassifier::NoGoal> dropped;
		CHECK(late(does, &dropped).empty());
		REQUIRE(dropped.size() == 1);
		CHECK(dropped[0].stage == 30);
		CHECK(dropped[0].why.find("late by its quest's own order") != std::string::npos);
	}
}

TEST("quest goals: a late goal whose scripts go deeper than is read is refused, and the log says so, but one of a count stays")
{
	std::string deep;
	for (int n = 0; n < 200; ++n) {
		deep += std::format("function - Deep{}\nlocal ::nonevar None\n", n) + (n == 199 ? std::string{ "i 23 Kill ::Friend_var ::nonevar None\n" } : Calls(std::format("Deep{}", n + 1)));
	}
	std::vector<QuestClassifier::NoGoal> dropped;
	CHECK(GoalsOf({ { 30, Closes(1) + Calls("Deep0") }, { 40, Shows(1) } }, deep, &dropped).empty());
	REQUIRE(dropped.size() == 1);
	CHECK(dropped[0].why.find("late by its quest's own order, but it can't be read in full: ") != std::string::npos);
	const auto goals = GoalsOf({ { 110, Shows(21) + Shows(22) + Shows(23) }, { 111, Closes(21) + Calls("Placed") + Calls("Deep0") }, { 112, Closes(22) + Calls("Placed") }, { 113, Closes(23) + Calls("Placed") }, { 120, "" } }, COUNT + deep);
	CHECK(std::ranges::any_of(goals, [](const auto& g) { return g.stage == 111 && g.rule == COUNTED; }));
	// nor can a script that isn't there be read
	dropped.clear();
	CHECK(GoalsOf({ { 30, Closes(1) + "i 23 Help ::Lost_var ::nonevar\n" }, { 40, Shows(1) } }, {}, &dropped).empty());
	REQUIRE(dropped.size() == 1);
	CHECK(dropped[0].why.find("a call into Lost, which could not be read") != std::string::npos);
	// one that was read stays, though it sets a stage the code names by a value only the game knows, as Vault 88's desk does
	dropped.clear();
	CHECK((GoalsOf({ { 30, Closes(1) + "i 23 SetStage self ::temp1 Count\n" }, { 40, Shows(1) } }, {}, &dropped) == std::vector<QuestClassifier::Goal>{ { 30, 1, 40, QuestClassifier::GoalRule::kOwnOrder, { 40 } } }));
	CHECK(dropped.empty());
}

TEST("quest goals: one of a count that kills or ends the quest each time is refused, and what only the full count does is the count's")
{
	const auto of = [](const std::string& a_first, const std::string& a_next, const std::string& a_functions = COUNT, std::vector<QuestClassifier::NoGoal>* a_dropped = nullptr) {
		const auto goals = GoalsOf({ { 110, Shows(21) + Shows(22) + Shows(23) }, { 111, Closes(21) + Calls("Placed") + a_first }, { 112, Closes(22) + Calls("Placed") }, { 113, Closes(23) + Calls("Placed") }, { 120, a_next }, { 130, Calls("Stop") } },
			a_functions, a_dropped);
		std::vector<int> counted;
		for (const auto& goal : goals) {
			if (goal.rule == COUNTED) {
				counted.push_back(goal.stage);
			}
		}
		return counted;
	};
	const std::vector<int> all{ 111, 112 };
	const std::string      kill = "i 23 Kill ::Friend_var ::nonevar None\n";
	CHECK(of("", "") == all);
	CHECK(of("", Calls("Stop")) == all);  // the count's own end (AR_MQ207)
	CHECK(of("", kill) == all);
	std::vector<QuestClassifier::NoGoal> dropped;
	CHECK((of(kill, "", COUNT, &dropped) == std::vector<int>{ 112 }));
	CHECK(std::ranges::any_of(dropped, [](const auto& d) { return d.stage == 111 && d.why.find("Kill Friend") != std::string::npos; }));
	CHECK((of(Sets(130), "") == std::vector<int>{ 112 }));  // a stage only it sets ends the quest
	// in the function they share: each time, or once something holds
	const std::string head = "function - Placed\nlocal ::temp2 Int\nlocal ::nonevar None\nlocal ::temp1 Bool\ni 1 ::temp2 Count 1\ni 13 Count ::temp2\n" + Sets(120);
	CHECK(of("", "", head + kill).empty());
	CHECK(of("", "", head + Calls("Stop")).empty());
	CHECK(of("", "", head + Asks(120) + kill) == all);
	CHECK(of("", "", head + Asks(120) + Calls("Stop")) == all);
}

TEST("quest goals: only calls known to do no harm late make a harmless goal, and every other one is dropped with its name")
{
	using Goals = std::vector<QuestClassifier::Goal>;
	const Goals harmless{ { 10, 1, -1, HARMLESS } };
	for (const auto call : { "i 25 game GetPlayer ::temp0\ni 23 AddItem ::temp0 ::nonevar ::Caps_var 5 False", "i 23 GetValue ::Friend_var ::temp0 ::Caps_var", "i 23 IsDead ::Friend_var ::temp1",
			 "i 25 debug Trace ::nonevar \"late\" 0", "i 25 utility Wait ::nonevar 1.0", "i 23 Show ::Note_var ::temp2", "i 23 Play ::Ding_var ::temp2 ::Hero_var" }) {
		CHECK(GoalsOf({ { 10, Closes(1) + call + "\n" } }) == harmless);
	}
	for (const auto call : { "i 23 SetObjectiveFailed self ::nonevar 2 True", "i 23 SetObjectiveDisplayed self ::nonevar 2 False False" }) {  // closes a second one
		CHECK((GoalsOf({ { 10, Closes(1) + call + "\n" } }) == Goals{ { 10, 1, -1, HARMLESS }, { 10, 2, -1, HARMLESS } }));
	}
	for (const auto call : { "i 23 Disable ::Friend_var ::nonevar False", "i 23 Enable ::Friend_var ::nonevar False", "i 23 Delete ::Friend_var ::nonevar", "i 23 Reset ::Friend_var ::nonevar None",
			 "i 23 SetValue ::Friend_var ::nonevar ::Caps_var 1.0", "i 23 ForceRefTo ::Spot_var ::nonevar ::Friend_var", "i 23 Clear ::Spot_var ::nonevar",
			 "i 23 SendStoryEvent ::Word_var ::nonevar None None None 0 0", "i 23 SetPlayerTeammate ::Friend_var ::nonevar True False False", "i 23 SetEssential ::Friend_var ::nonevar True",
			 "i 23 AddToFaction ::Friend_var ::nonevar ::Caps_var", "i 23 StartTimer self ::nonevar 5.0 1", "i 23 KillActors ::Friend_var ::nonevar", "i 23 AddItem ::Friend_var ::nonevar ::Caps_var 5 False",
			 "i 23 SomethingNew ::Friend_var ::nonevar", "i 23 Show ::Friend_var ::nonevar", "i 23 SetObjectiveCompleted self ::nonevar 2 False",
			 "i 29 Open ::Friend_var True" }) {
		std::vector<QuestClassifier::NoGoal> dropped;
		CHECK(GoalsOf({ { 10, Closes(1) + call + "\n" } }, {}, &dropped).empty());
		REQUIRE(dropped.size() == 1);
		CHECK(dropped[0].stage == 10);
		const std::string_view named = std::string_view{ call }.substr(5);  // the log names the call, so it is dropped for that and not as one that can't be read
		CHECK(dropped[0].why.find(named.substr(0, named.find(' '))) != std::string::npos);
	}
	CHECK(GoalsOf({ { 10, Closes(1) + "i 25 game FadeOutGame ::nonevar True True 0.0 1.0 False\n" } }).empty());
	// in a function it calls, and in a stage it sets
	CHECK(GoalsOf({ { 10, Closes(1) + Calls("Tidy") } }, "function - Tidy\nlocal ::nonevar None\ni 23 Disable ::Friend_var ::nonevar False\n").empty());
	CHECK(GoalsOf({ { 10, Closes(1) + Sets(20) }, { 20, "i 23 Disable ::Friend_var ::nonevar False\n" } }).empty());
	CHECK((GoalsOf({ { 10, Closes(1) + Sets(20) }, { 20, Closes(2) } }) == Goals{ { 10, 1, -1, HARMLESS }, { 20, 2, -1, HARMLESS } }));
	// a stage it sets that shows an objective would open one the player is past
	CHECK((GoalsOf({ { 10, Closes(1) + Sets(20) }, { 20, Shows(2) }, { 30, Closes(2) } }) == Goals{ { 30, 2, -1, HARMLESS } }));
	CHECK(GoalsOf({ { 10, Closes(1) + Calls("Open") } }, "function - Open\nlocal ::nonevar None\n" + Shows(4)).empty());
}
