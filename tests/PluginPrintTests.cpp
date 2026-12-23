#include "Test.h"

#include "GameFiles.h"
#include "PluginPrint.h"
#include "SourceTree.h"
#include "StoryPlanner.h"

#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// A quest's fingerprint comes from the plugins' files and the script files alone (common/PluginPrint.h): the same files give the
// same one whatever a running game or a save has done to the quest, and another version of the quest gives another.

namespace
{
	using PluginDoors::Key;
	using PluginPrint::Loaded;

	std::string U16(std::uint32_t a_v) { return { static_cast<char>(a_v), static_cast<char>(a_v >> 8) }; }
	std::string U32(std::uint32_t a_v) { return U16(a_v) + U16(a_v >> 16); }
	std::string Text(const std::string& a_text) { return U16(static_cast<std::uint32_t>(a_text.size())) + a_text; }
	std::string Field(const std::string& a_type, const std::string& a_data) { return a_type + U16(static_cast<std::uint32_t>(a_data.size())) + a_data; }
	std::string Record(const std::string& a_type, std::uint32_t a_form, const std::string& a_data, std::uint32_t a_flags = 0)
	{
		return a_type + U32(static_cast<std::uint32_t>(a_data.size())) + U32(a_flags) + U32(a_form) + std::string(8, '\0') + a_data;
	}

	struct Made
	{
		std::string                scripts = "Big:TheQuest";  // the one bound to it
		std::string                fragments = "Fragments:Quests:QF_Big";
		std::uint16_t              flags = 0x110;
		char                       type = 7;
		std::vector<std::uint16_t> stages{ 10, 50, 100 }, objectives{ 10 };
		std::string                fill = Field("ALFR", U32(0x200));
		std::string                name = "The big job";

		std::string Bytes() const
		{
			const auto script = [](const std::string& a_name) { return Text(a_name) + std::string(1, '\0') + U16(0); };
			auto       vmad = U16(6) + U16(2) + U16(1) + script(scripts);
			vmad += '\x03' + U16(1) + script(fragments) + U16(10) + U16(0) + U32(0) + '\x01' + Text(fragments) + Text("Fragment_Stage_0010_Item_00") + U16(0);
			auto out = Field("EDID", "BG_Job") + Field("VMAD", vmad) + Field("FULL", name) + Field("DNAM", U16(flags) + std::string(6, '\0') + type + std::string(3, '\0'));
			for (const auto stage : stages) {
				out += Field("INDX", U16(stage) + U16(0));
			}
			for (const auto objective : objectives) {
				out += Field("QOBJ", U16(objective));
			}
			return out + Field("ALST", U32(4)) + fill + Field("ALED", "");
		}
	};

	std::string File(const std::vector<std::string>& a_masters, const std::string& a_records)
	{
		std::string masters;
		for (const auto& master : a_masters) {
			masters += Field("MAST", master + '\0');
		}
		return Record("TES4", 0, masters) + "GRUP" + U32(static_cast<std::uint32_t>(a_records.size() + 24)) + "QUST" + U32(0) + std::string(8, '\0') + a_records;
	}

	const Key QUEST{ "big.esm", 0x800 };

	struct Game
	{
		std::map<std::string, std::string>   files;  // by their names in small letters
		std::vector<Loaded>                  loaded;
		std::map<std::string, std::uint64_t> scripts;  // a script's file, the same for any not named here
		int                                  unread = 0;

		std::map<Key, PluginPrint::Print> Prints(const std::set<Key>& a_quests = { QUEST })
		{
			return PluginPrint::Read(a_quests, loaded, [&](const std::string& a_name) -> std::unique_ptr<std::istream> {
				const auto it = files.find(a_name);
				return it == files.end() ? nullptr : std::make_unique<std::istringstream>(it->second); }, [&](const std::string&) { ++unread; });
		}
		std::uint64_t Value()
		{
			const auto prints = Prints();
			const auto it = prints.find(QUEST);
			return it == prints.end() ? 0 : PluginPrint::Value(it->second, [&](const std::string& a_name) {
				const auto script = scripts.find(a_name);
				return script == scripts.end() ? std::uint64_t{ 1 } : script->second;
			});
		}
	};

	// Big.esm is the second plugin, after Fallout4.esm, whose record it must not be taken for.
	Game With(const Made& a_quest, std::uint32_t a_records = 40)
	{
		Game game;
		game.files["big.esm"] = File({ "Fallout4.esm" }, Record("QUST", 0x01000800, a_quest.Bytes()) + Record("QUST", 0x00000800, Made{ .scripts = "Other" }.Bytes()));
		game.loaded = { { "Fallout4.esm", {}, 900 }, { "Big.esm", { "Fallout4.esm" }, a_records } };
		return game;
	}
	void Patch(Game& a_game, const std::string& a_name, const Made& a_quest)
	{
		a_game.files[PluginDoors::Detail::Lower(a_name)] = File({ "Fallout4.esm", "Big.esm" }, Record("QUST", 0x01000800, a_quest.Bytes()));
		a_game.loaded.push_back({ a_name, { "Fallout4.esm", "Big.esm" }, 3 });
	}
}

TEST("plugin print: a quest is told by its record and its scripts, and another version of it is another")
{
	const auto same = With({}).Value();
	REQUIRE(same != 0);
	CHECK(With({}).Value() == same);
	const auto prints = With({}).Prints();
	CHECK(prints.size() == 1);
	CHECK(prints.at(QUEST).scripts == (std::set<std::string>{ "big:thequest", "fragments:quests:qf_big" }));
	CHECK(prints.at(QUEST).others.empty());

	// a translation, and a script's name in other letters, is the same quest
	CHECK(With({ .name = "Der grosse Auftrag" }).Value() == same);
	CHECK(With({ .scripts = "BIG:thequest" }).Value() == same);
	// another place in the load order too
	auto later = With({});
	later.loaded.insert(later.loaded.begin() + 1, Loaded{ "Between.esp", { "Fallout4.esm" }, 7 });
	CHECK(later.Value() == same);

	const std::vector<Made> others{ { .scripts = "Big:TheQuest2" }, { .fragments = "Fragments:Quests:QF_Big2" }, { .flags = 0x118 }, { .flags = 0x10 }, { .type = 1 }, { .stages = { 10, 50 } },
		{ .stages = { 10, 50, 101 } }, { .objectives = { 10, 20 } }, { .fill = Field("ALUA", U32(0x200)) }, { .fill = Field("ALFR", U32(0x200)) + Field("ALCO", U32(0x300)) } };
	std::set<std::uint64_t> values{ same };
	for (const auto& other : others) {
		values.insert(With(other).Value());
	}
	CHECK(values.size() == others.size() + 1);
	CHECK(!values.contains(0));
	CHECK(!values.contains(With({}, 41).Value()));  // the plugin has another count of records
	auto script = With({});
	script.scripts["big:thequest"] = 2;  // the same name, another file
	CHECK(!values.contains(script.Value()));
}

TEST("plugin print: another plugin's change of a quest counts, and one that changes nothing told doesn't, in any order")
{
	const auto same = With({}).Value();
	auto       cosmetic = With({});
	Patch(cosmetic, "Names.esp", { .name = "Another name" });
	CHECK(cosmetic.Value() == same);

	auto changed = With({});
	Patch(changed, "Fix.esp", { .stages = { 10, 50, 60, 100 } });
	CHECK(changed.Value() != same && changed.Value() != 0);

	auto one = With({}), two = With({});
	Patch(one, "Fix.esp", { .stages = { 10, 50, 60, 100 } });
	Patch(one, "More.esp", { .scripts = "Big:More" });
	Patch(two, "More.esp", { .scripts = "Big:More" });
	Patch(two, "Fix.esp", { .stages = { 10, 50, 60, 100 } });
	CHECK(one.Value() == two.Value());
	CHECK(one.Value() != changed.Value());
	CHECK(one.Prints().at(QUEST).scripts.contains("big:more"));
}

TEST("plugin print: a file that can't be read to its end gives none, and a record only by its bytes still tells two versions apart")
{
	auto whole = With({});
	whole.Value();
	CHECK(whole.unread == 0);
	const auto full = whole.files["big.esm"];
	for (std::size_t n = 0; n < full.size(); n += 7) {
		auto cut = With({});
		cut.files["big.esm"] = full.substr(0, n);
		const bool none = cut.Value() == 0 && cut.unread == 1;
		CHECK(none || full.substr(n, 4) == "GRUP");  // cut before its only group, it is a whole plugin without quests
	}
	auto gone = With({});
	gone.files.clear();
	CHECK(gone.Value() == 0 && gone.unread == 1);
	auto patched = With({});
	Patch(patched, "Fix.esp", {});
	patched.files["fix.esp"].resize(patched.files["fix.esp"].size() - 5);
	CHECK(patched.Value() == 0 && patched.unread == 1);

	const auto packed = [](const std::string& a_bytes) {
		auto game = With({});
		game.files["big.esm"] = File({ "Fallout4.esm" }, Record("QUST", 0x01000800, a_bytes, PluginFile::COMPRESSED));
		return game.Value();
	};
	CHECK(packed("some bytes") != 0);
	CHECK(packed("some bytes") == packed("some bytes"));
	CHECK(packed("some bytes") != packed("other bytes"));

	// script data that runs past its field
	const auto broken = [](char a_last) {
		auto game = With({});
		game.files["big.esm"] = File({ "Fallout4.esm" }, Record("QUST", 0x01000800, Field("VMAD", U16(6) + U16(2) + U16(9) + a_last)));
		return game.Value();
	};
	CHECK(broken('a') != 0 && broken('a') == broken('a') && broken('a') != broken('b'));
}

TEST("plugin print: the game makes a quest's fingerprint from the files, and asks nothing of the running quest")
{
	const auto source = SourceTree::Read("src/game/QuestClassifierGame.cpp");
	const auto part = [&](std::string_view a_from, std::string_view a_to) {
		const auto from = source.find(a_from);
		REQUIRE(from != std::string::npos);
		const auto to = source.find(a_to, from);
		REQUIRE(to != std::string::npos);
		return source.substr(from, to - from);
	};
	// a script object bound to a quest by a script that had it in hand made the same files differ at a rejoin
	for (const auto& text : { part("PluginDoors::Key> KeyOf(", "ReadRules("), part("bool Fingerprints(", "void Stop()") }) {
		for (const std::string_view live : { "BoundTo(", "StageFragments(", "TESQuest", "VM()", "aliases", "sources" }) {
			if (text.find(live) != std::string::npos) {
				Test::Fail(__FILE__, __LINE__, std::format("a fingerprint is made with {}", live));
			}
		}
	}
	std::size_t given = 0;
	for (auto at = source.find(".fingerprint = "); at != std::string::npos; at = source.find(".fingerprint = ", at + 1)) {
		++given;
	}
	CHECK(given == 1);
	CHECK(part("const auto prints = PrintsOf(compared, plugins);", "QuestReading::Reader reader").find("quest.fingerprint = it->second;") != std::string::npos);
}

TEST("plugin print: a mod kept outside the game, F4MP_QUESTFACTS_MOD its plugin's path: each of its quests has one (skipped without it)")
{
	const auto mod = GameFiles::Env("F4MP_QUESTFACTS_MOD");
	if (!mod) {
		Test::Print("  skipped: F4MP_QUESTFACTS_MOD is not set\n");
		return;
	}
	const std::filesystem::path path{ *mod };
	const auto                  name = PluginDoors::Detail::Lower(path.filename().string());
	std::set<Key>               quests;
	{
		std::ifstream file{ path, std::ios::binary };
		REQUIRE(PluginDoors::Detail::Records(file, name, { "QUST" }, { "QUST" }, [&](const std::string&, const Key& a_self, const std::vector<char>*, const auto&) {
			if (a_self.plugin == name) {
				quests.insert(a_self);
			}
		}));
	}
	const auto open = [&](const std::string&) -> std::unique_ptr<std::istream> { return std::make_unique<std::ifstream>(path, std::ios::binary); };
	const auto prints = PluginPrint::Read(quests, { { path.filename().string(), {}, 1 } }, open);
	CHECK(!quests.empty());
	CHECK(prints.size() == quests.size());
	std::size_t scripted = 0;
	for (const auto& [key, print] : prints) {
		scripted += !print.scripts.empty();
	}
	Test::Print("  %zu quests, %zu of them with scripts\n", prints.size(), scripted);
}
