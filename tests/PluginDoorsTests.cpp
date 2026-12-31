#include "Test.h"

#include "PluginDoors.h"
#include "QuestClassifier.h"
#include "QuestFacts.h"
#include "StoryPlanner.h"
#include "game/ModStories.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// What a mod's own files tell, whatever the game holds in memory: which doors move who uses them (PluginDoors.h), and which
// quests are stories whatever the load order (game/ModStories.h). The plugins here are made up.

namespace
{
	std::string U16(std::uint32_t a_v) { return { static_cast<char>(a_v), static_cast<char>(a_v >> 8) }; }
	std::string U32(std::uint32_t a_v) { return U16(a_v) + U16(a_v >> 16); }
	std::string Text(const std::string& a_text) { return U16(static_cast<std::uint32_t>(a_text.size())) + a_text; }
	std::string Field(const std::string& a_type, const std::string& a_data) { return a_type + U16(static_cast<std::uint32_t>(a_data.size())) + a_data; }
	std::string Record(const std::string& a_type, std::uint32_t a_form, const std::string& a_data)
	{
		return a_type + U32(static_cast<std::uint32_t>(a_data.size())) + U32(0) + U32(a_form) + std::string(8, '\0') + a_data;
	}
	std::string Group(const std::string& a_label, std::uint32_t a_type, const std::string& a_data)
	{
		return "GRUP" + U32(static_cast<std::uint32_t>(a_data.size() + 24)) + a_label + U32(a_type) + std::string(8, '\0') + a_data;
	}
	const std::string HEAD = Record("TES4", 0, Field("MAST", std::string{ "Fallout4.esm" } + '\0'));

	std::string Object(const std::string& a_name, std::uint32_t a_form, int a_alias) { return Text(a_name) + "\x01\x01" + U16(0) + U16(static_cast<std::uint16_t>(a_alias)) + U32(a_form); }
	std::string Script(const std::string& a_name, const std::vector<std::string>& a_properties = {})
	{
		std::string s = Text(a_name) + '\0' + U16(static_cast<std::uint32_t>(a_properties.size()));
		for (const auto& p : a_properties) {
			s += p;
		}
		return s;
	}
	std::string Scripts(const std::vector<std::string>& a_scripts)
	{
		std::string s = U16(6) + U16(2) + U16(static_cast<std::uint32_t>(a_scripts.size()));
		for (const auto& one : a_scripts) {
			s += one;
		}
		return s;
	}
	std::string Ref(std::uint32_t a_form, std::uint32_t a_base, const std::string& a_more = {}) { return Record("REFR", a_form, Field("NAME", U32(a_base)) + a_more); }

	using Files = std::map<std::string, std::string>;
	PluginDoors::Open From(const Files& a_files)
	{
		return [&a_files](const std::string& a_name) -> std::unique_ptr<std::istream> {
			const auto it = a_files.find(a_name);
			return it == a_files.end() ? nullptr : std::make_unique<std::istringstream>(it->second);
		};
	}

	Files Doors()
	{
		const auto quest = Record("QUST", 0x01000800,
			Field("VMAD", Scripts({ Script("Plain") }) + '\x03' + U16(1) +
							  Script("QF_Doors", { Object("Alias_GateDoor", 0x01000800, 0), Object("Alias_DoorBar", 0x01000800, 2), Object("Alias_MagicDoor", 0x01000800, 4), Object("ChainedDoor", 0x01000904, -1),
													 Object("Alias_AnyDoor", 0x01000800, 5), Object("GoneDoor", 0x01000999, -1), Object("OthersDoor", 0x01000801, 0), Object("ParentDoor", 0x01000906, -1),
													 Object("Marker", 0x01000900, -1), Object("DeskDoor", 0x01000908, -1) }) +
							  U16(10) + U16(0) + U32(0) + '\x01' + Text("QF_Doors") + Text("Fragment_Stage_0010_Item_00") + U16(0)) +
				Field("ALST", U32(0)) + Field("ALFR", U32(0x01000900)) +
				Field("ALLS", U32(1)) + Field("ALFL", U32(0x01000A00)) +
				Field("ALST", U32(2)) + Field("ALFA", U32(1)) + Field("ALRT", U32(0x00078299)) +
				Field("ALLS", U32(3)) + Field("ALFL", U32(0x00000A01)) +
				Field("ALST", U32(4)) + Field("ALFA", U32(3)) + Field("ALRT", U32(0x00078299)) +
				Field("ALST", U32(5)));  // filled by conditions
		const auto place = [](std::uint32_t a_form, std::uint32_t a_tag, std::uint32_t a_ref) { return Record("LCTN", a_form, Field("LCSR", U32(a_tag) + U32(a_ref) + std::string(8, '\0'))); };
		Files files;
		files["big.esm"] = HEAD + Group("LCTN", 0, place(0x01000A00, 0x00078299, 0x01000901)) + Group("QUST", 0, quest) +
		                   Group("CELL", 0,
							   Group(U32(0), 2, Ref(0x01000900, 0x00000100) + Ref(0x01000901, 0x00000101, Field("VMAD", Scripts({ Script("BarScript") }))) +
													Ref(0x01000904, 0x00000100, Field("VMAD", Scripts({ Script("ChainScript") }))) + Ref(0x01000906, 0x00000100) +
													Ref(0x01000907, 0x00000100, Field("XAPR", U32(0x01000906) + U32(0))) + Ref(0x01000908, 0x00000102)));
		files["fallout4.esm"] = Record("TES4", 0, "") + Group("DOOR", 0, Record("DOOR", 0x100, "")) + Group("ACTI", 0, Record("ACTI", 0x101, Field("VMAD", Scripts({ Script("BarScript") })))) +
		                        Group("TERM", 0, Record("TERM", 0x102, "")) + Group("LCTN", 0, place(0x00000A01, 0x00078299, 0x00000902)) +
		                        Group("WRLD", 0, Ref(0x00000902, 0x00000100, Field("XTEL", U32(0x903) + std::string(28, '\0'))));
		return files;
	}
}

TEST("plugin doors: what a script's door properties hold, through an alias and a place's tagged references, across the plugins that made them")
{
	const auto                               files = Doors();
	std::map<std::string, PluginDoors::Door> doors;
	for (auto& d : PluginDoors::Find("Big.esm", From(files))) {
		doors.emplace(d.property, d);
	}
	CHECK(doors.size() == 10);
	CHECK(doors["Marker"].told && !doors["Marker"].teleports);  // not called a door, but its record is known: activating it opens it
	using Names = std::vector<std::string>;
	CHECK(doors["Alias_GateDoor"].told && !doors["Alias_GateDoor"].teleports && doors["Alias_GateDoor"].scripts.empty());
	CHECK(doors["Alias_GateDoor"].script == "QF_Doors");
	CHECK(doors["Alias_DoorBar"].told && !doors["Alias_DoorBar"].teleports && doors["Alias_DoorBar"].scripts == Names{ "BarScript" });
	CHECK(doors["Alias_MagicDoor"].told && doors["Alias_MagicDoor"].teleports);
	CHECK(doors["ChainedDoor"].told && doors["ChainedDoor"].scripts == Names{ "ChainScript" });
	for (const auto* untold : { "Alias_AnyDoor", "GoneDoor", "OthersDoor", "ParentDoor", "DeskDoor" }) {  // by conditions, nowhere, another quest's, one that activates others, a terminal
		CHECK(!doors[untold].told);
	}
}

TEST("plugin doors: a file that is missing, cut short or no plugin tells nothing, and nothing is read past its end")
{
	auto files = Doors();
	CHECK(PluginDoors::Find("Gone.esm", From(files)).empty());
	const auto whole = files["big.esm"];
	for (std::size_t n = 0; n < whole.size(); n += 3) {
		files["big.esm"] = whole.substr(0, n);
		const auto doors = PluginDoors::Find("Big.esm", From(files));
		CHECK(doors.size() <= 10);
		CHECK(std::ranges::none_of(doors, &PluginDoors::Door::told));  // what is missing may be another reference with the tag
	}
	files = Doors();
	files["fallout4.esm"].resize(files["fallout4.esm"].size() - 1);
	CHECK(std::ranges::none_of(PluginDoors::Find("Big.esm", From(files)), &PluginDoors::Door::told));
	files = Doors();
	files.erase("fallout4.esm");
	for (const auto& d : PluginDoors::Find("Big.esm", From(files))) {
		CHECK(!d.told);  // no base is known
	}
}

// The game reads from the disk, where a seek past the end succeeds: in memory it fails, and proves nothing of this.
TEST("plugin files: one on disk that ends inside what is skipped, or short of a group's end, isn't whole")
{
	const auto path = std::filesystem::temp_directory_path() / std::format("f4mp-plugin-{:08x}{:08x}.esp", std::random_device{}(), std::random_device{}());
	const auto last = Group("WRLD", 0, Record("WRLD", 0x01000B00, std::string(300, 'w')));
	const auto file = HEAD + Group("QUST", 0, Record("QUST", 0x01000800, Field("EDID", "q")) + Record("DLBR", 0x01000801, std::string(200, 'b'))) + last;
	const auto read = [&](std::size_t a_size, bool a_talks) {
		{
			std::ofstream out{ path, std::ios::binary | std::ios::trunc };
			out.write(file.data(), static_cast<std::streamsize>(a_size));
		}
		std::ifstream in{ path, std::ios::binary };
		return a_talks ? PluginTalks::Read(in).whole : PluginDoors::Detail::Records(in, "big.esp", { "QUST" }, { "QUST" }, [](const auto&...) {});
	};
	CHECK(read(file.size(), false));
	CHECK(read(file.size(), true));
	for (const std::size_t n : { file.size() - 1, file.size() - 299, file.size() - last.size() + 1, file.size() - last.size() - 1, file.size() - last.size() - 150, file.size() - last.size() - 224 }) {
		CHECK(!read(n, false));  // the last: all of the first record there, the second gone with its header
	}
	for (const std::size_t n : { file.size() - last.size() - 1, file.size() - last.size() - 150 }) {
		CHECK(!read(n, true));
	}
	// longer than one piece, with the end inside what is skipped after it
	{
		std::ofstream out{ path, std::ios::binary | std::ios::trunc };
		const auto big = HEAD + Group("CELL", 0, std::string(3 << 20, 'c'));
		out.write(big.data(), static_cast<std::streamsize>(big.size() - 5));
	}
	{
		std::ifstream in{ path, std::ios::binary };
		CHECK(!PluginDoors::Detail::Records(in, "big.esp", { "QUST" }, { "QUST" }, [](const auto&...) {}));
		in.clear();
		in.seekg(0);
		CHECK(!PluginTalks::Read(in).whole);
	}
	std::error_code error;
	std::filesystem::remove(path, error);
}

TEST("quest classifier: a door that only opens where it stands moves nobody; a load door, one whose script goes on, or one that can't be told does")
{
	std::string text = R"(facts 1
quest 07000800 MyQuest 0 0000 -
door Fragments:Quests:QF_MyQuest Alias_GateDoor 1 0 -
door Fragments:Quests:QF_MyQuest Alias_DoorBar 1 0 BarScript
door Fragments:Quests:QF_MyQuest Alias_MagicDoor 1 1 -
door Fragments:Quests:QF_MyQuest Alias_ChainDoor 1 0 ChainScript
door Fragments:Quests:QF_MyQuest Alias_LostDoor 0 0 -
door Fragments:Quests:QF_MyQuest Alias_SealedDoor 1 0 NoSuchScript
door Fragments:Quests:QF_MyQuest Alias_TwoDoor 1 0 -
door Fragments:Quests:QF_MyQuest Alias_TwoDoor 1 1 -
script BarScript ObjectReference
function - OnActivate
local ::nonevar None
i 23 Lock self ::nonevar False
script ChainScript ObjectReference
function - OnActivate
local ::temp0 objectreference
local ::temp1 Bool
i 23 GetLinkedRef self ::temp0
i 23 Activate ::temp0 ::temp1 akActionRef False
script Fragments:Quests:QF_MyQuest Quest
)";
	const std::vector<std::pair<std::string, bool>> all{ { "Alias_GateDoor", false }, { "Alias_DoorBar", false }, { "Alias_MagicDoor", true }, { "Alias_ChainDoor", true }, { "Alias_LostDoor", true },
		{ "Alias_SealedDoor", true }, { "Alias_TwoDoor", true }, { "Alias_UnheardDoor", true } };
	for (const auto& [name, moves] : all) {
		text += "type ::" + name + "_var referencealias\n";
	}
	for (std::size_t k = 0; k < all.size(); ++k) {
		text += "function - Fragment_Stage_00" + std::to_string(k + 1) + "0_Item_00\nlocal ::temp0 objectreference\nlocal ::temp1 actor\nlocal ::temp2 Bool\ni 23 GetRef ::" + all[k].first +
		        "_var ::temp0\ni 25 game GetPlayer ::temp1\ni 23 Activate ::temp0 ::temp2 ::temp1 False\n";
	}
	for (const auto& [stage, name] : { std::pair{ 90, "Alias_DoorBar" }, std::pair{ 100, "Alias_MagicDoor" } }) {
		text += std::format("function - Held{}\nlocal thisDoor objectreference\nlocal ::temp0 objectreference\nlocal ::temp1 actor\nlocal ::temp2 Bool\ni 23 GetRef ::{}_var ::temp0\ni 13 thisDoor ::temp0\ni 25 game GetPlayer ::temp1\n"
							"i 23 Activate thisDoor ::temp2 ::temp1 False\nfragment 07000800 {} Fragments:Quests:QF_MyQuest - Held{}\n",
			stage, name, stage, stage);
	}
	for (std::size_t k = 1; k <= all.size(); ++k) {
		text += std::format("fragment 07000800 {} Fragments:Quests:QF_MyQuest - Fragment_Stage_00{}0_Item_00\n", k * 10, k);
	}
	std::string error;
	const auto  fixture = QuestFacts::Parse(text, error);
	if (!fixture) {
		Test::Fail(__FILE__, __LINE__, error);
		return;
	}
	QuestClassifier::Classifier classifier{ fixture->world };
	for (std::size_t k = 0; k < all.size(); ++k) {
		const auto v = classifier.Judge(0x07000800, static_cast<int>(k + 1) * 10);
		if (v.moves.has_value() != all[k].second || v.travels.has_value() != all[k].second) {
			Test::Fail(__FILE__, __LINE__, all[k].first);
		}
	}
	CHECK(!classifier.Judge(0x07000800, 90).moves);  // the bar, held in a variable called a door
	CHECK(classifier.Judge(0x07000800, 100).moves);  // and the teleporter's
}

TEST("mod stories: the same mod gives the same stories as the second plugin and as a later one, and the same rules hold")
{
	const auto scene = [](std::uint32_t a_form, std::uint32_t a_kind) { return Record("SCEN", a_form, Field("ANAM", U16(a_kind)) + Field("ANAM", "")); };
	const auto quest = [](std::uint32_t a_form, const std::string& a_children) { return Record("QUST", a_form, "") + Group(U32(a_form), 10, a_children); };
	const Files files{ { "Big.esm", HEAD + Group("QUST", 0, quest(0x01000800, scene(0x01000B00, 3)) + quest(0x01000801, scene(0x01000B01, 0)) + quest(0x01000802, "") + quest(0x01000803, scene(0x01000B03, 3))) } };

	// a_index: where the mod loads. Its scenes are in memory before their quests run only as a later plugin.
	const auto plan = [&](std::uint32_t a_index) {
		const bool                      loaded = a_index != 1;
		const std::uint32_t             top = a_index << 24;
		constexpr std::uint16_t         ONCE = 0x100;
		std::vector<QuestFilter::Untyped> untyped{ { 0, ONCE, 2, false, loaded }, { 0, ONCE, 2, false, false }, { 0, ONCE, 2, true, false }, { 7, 0x400, 2, false, false } };
		std::vector<ModStories::Asked>  asked;
		for (std::uint32_t k = 0; k < untyped.size(); ++k) {
			asked.push_back({ "Big.esm", 0x800 + k, &untyped[k] });
		}
		ModStories::NoteTalks(asked, From(files));
		std::vector<StoryPlanner::Quest> quests;
		for (const auto& a : asked) {
			quests.push_back({ top | a.local, a.plugin, a.local, std::to_string(a.local), QuestFilter::InPlan(*a.quest), false, { 10 }, 7 });
		}
		std::vector<StoryPlanner::Talk> talks;
		if (loaded) {
			talks.push_back({ top | 0xB00, top | 0x800, {}, false, "Talk", "MoveTo" });
		}
		const auto file = CoopRules::Parse("coop-rules 1\ngame fallout4\nplugin \"Big.esm\"\n2048 scene:0x000B00 no-move\n", "fallout4", "Big.esm", StoryPlanner::SUPPORTED);
		CHECK(file.mistakeCount == 0);
		const std::vector<StoryPlanner::Rules> rules{ { "Big.esm", {}, "the test's file", file.rules } };
		auto made = StoryPlanner::Make({ &quests, &talks, &rules, [](auto, auto) { return QuestClassifier::Verdict{}; }, [](const auto&, auto) { return std::optional<QuestFacts::Form>{}; },
			[](QuestFacts::Form f) { return std::format("Big.esm {:06X}", f & 0xFFFFFF); },
			[&](std::string_view, std::uint32_t l) { return std::optional<QuestFacts::Form>{ top | l }; } }).quests;
		for (auto& q : made) {  // the load index aside, which FormTranslate puts into each player's own order
			q.quest &= 0xFFFFFF;
			for (auto& t : q.talks) {
				t.form &= 0xFFFFFF;
			}
		}
		return made;
	};
	const auto second = plan(1), later = plan(7);
	REQUIRE(second.size() == 3);
	CHECK(second[0].quest == 0x800 && second[1].quest == 0x802 && second[2].quest == 0x803);  // the last a job, told by its scene in the file
	CHECK(second[0].TalkOf(0xB00).stays);
	CHECK(second == later);
}
