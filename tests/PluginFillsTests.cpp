#include "Test.h"

#include "GameFiles.h"
#include "PluginFills.h"
#include "QuestFacts.h"
#include "StoryPlanner.h"
#include "game/QuestFilter.h"
#include "game/RadiantRules.h"

#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// Which quests each game fills its own way, told from the plugin's file (common/PluginFills.h), against the lists of the
// game's own made by hand.

namespace
{
	std::string U16(std::uint32_t a_v) { return { static_cast<char>(a_v), static_cast<char>(a_v >> 8) }; }
	std::string U32(std::uint32_t a_v) { return U16(a_v) + U16(a_v >> 16); }
	std::string Field(const std::string& a_type, const std::string& a_data) { return a_type + U16(static_cast<std::uint32_t>(a_data.size())) + a_data; }
	std::string Record(const std::string& a_type, std::uint32_t a_form, const std::string& a_data)
	{
		return a_type + U32(static_cast<std::uint32_t>(a_data.size())) + U32(0) + U32(a_form) + std::string(8, '\0') + a_data;
	}
	std::string Alias(const std::string& a_kind, std::uint32_t a_id, const std::string& a_fill) { return Field(a_kind, U32(a_id)) + a_fill + Field("ALED", ""); }
	std::string Quest(std::uint32_t a_form, std::uint16_t a_flags, const std::string& a_aliases)
	{
		return Record("QUST", a_form, Field("DNAM", U16(a_flags) + std::string(6, '\0') + '\x07' + std::string(3, '\0')) + a_aliases);
	}
}

TEST("plugin fills: a job that runs again with places found by conditions or the event is each game's own; a fixed one, or one run once, isn't")
{
	const auto dungeon = Alias("ALLS", 1, Field("CTDA", std::string(32, '\0')));
	const auto boss = Alias("ALST", 2, Field("ALFA", U32(1)) + Field("ALRT", U32(0x100)));
	const auto chest = Alias("ALST", 3, Field("ALFA", U32(2)) + Field("ALRT", U32(0x101)));
	const auto fixed = Alias("ALST", 4, Field("ALFR", U32(0x200)) + Field("CTDA", std::string(32, '\0')));
	const auto made = Alias("ALST", 5, Field("ALCO", U32(0x300)) + Field("ALCA", U32(2)));
	const auto round = Alias("ALST", 6, Field("ALFA", U32(7))) + Alias("ALST", 7, Field("ALFA", U32(6)));
	const auto event = Alias("ALST", 8, Field("ALFE", "SCPT"));
	const auto body = Quest(0x01000800, 0, dungeon + boss + chest + fixed + made) + Quest(0x01000801, 0x100, dungeon + boss) + Quest(0x01000802, 0, fixed + made + round) + Quest(0x01000803, 0x400, event) +
	                  Quest(0x01000804, 1, event) + Quest(0x00000805, 0, event);  // the last changes a master's
	const auto file = Record("TES4", 0, Field("MAST", std::string{ "Fallout4.esm" } + '\0')) + "GRUP" + U32(static_cast<std::uint32_t>(body.size() + 24)) + "QUST" + U32(0) + std::string(8, '\0') + body;
	std::istringstream in{ file };
	const auto         quests = PluginFills::Read(in, "Big.esm");
	REQUIRE(quests);
	CHECK(quests->size() == 5);
	const auto& job = quests->at(0x800);
	CHECK(job.picks == 3 && job.made == 1 && job.type == 7 && job.EachGames());
	CHECK(quests->at(0x801).picks == 2 && !quests->at(0x801).EachGames());
	CHECK(quests->at(0x802).picks == 0 && !quests->at(0x802).EachGames());
	CHECK(quests->at(0x803).EachGames());
	CHECK(!quests->at(0x804).EachGames());
	for (std::size_t n = 0; n < file.size(); n += 5) {
		std::istringstream cut{ file.substr(0, n) };
		const bool none = !PluginFills::Read(cut, "Big.esm");
		CHECK(none || n == file.size() - body.size() - 24);  // cut before its only group, it is a whole plugin without quests
	}
}

TEST("plugin fills: a job each game fills its own way is shared by its runs when an author says so, with what they must have the same")
{
	std::vector<StoryPlanner::Quest>       quests{ { 0x05000800, "Big.esm", 0x800, "BG_Job", false, false, { 10 }, 1, true, { { 1, true }, { 4 } } }, { 0x05000801, "Big.esm", 0x801, "BG_Story", true, false, { 10 }, 1 } };
	const std::vector<StoryPlanner::Talk>  talks;
	const auto file = CoopRules::Parse("coop-rules 1\ngame fallout4\nplugin \"Big.esm\"\nBG_Job * share\n", "fallout4", "Big.esm", StoryPlanner::SUPPORTED);
	CHECK(file.mistakeCount == 0);
	const std::vector<StoryPlanner::Rules> rules{ { "Big.esm", {}, "the test's file", file.rules } };
	const auto make = [&] { return StoryPlanner::Make({ &quests, &talks, &rules, [](auto, auto) { return QuestClassifier::Verdict{}; }, [](const auto&, auto) { return std::optional<QuestFacts::Form>{}; },
		[](QuestFacts::Form f) { return std::format("Big.esm {:06X}", f & 0xFFFFFF); }, [](std::string_view, std::uint32_t l) { return std::optional<QuestFacts::Form>{ 0x05000000 | l }; } }); };
	const auto plan = make();
	REQUIRE(plan.quests.size() == 2);
	CHECK(plan.quests[0].quest == 0x05000800 && plan.quests[0].flags == Protocol::StoryQuest::kRepeats && plan.quests[0].picks == quests[0].picks);
	CHECK(plan.quests[1].quest == 0x05000801 && plan.quests[1].flags == 0 && plan.quests[1].picks.empty());
	CHECK(std::ranges::any_of(plan.notes, [](const std::string& n) { return n.contains("BG_Job runs again and again"); }));

	// With no file at all: a job the rule takes goes by its runs, with picks or without, and one left out says why.
	quests.push_back({ 0x05000802, "Big.esm", 0x802, "BG_Other", true, false, { 10 }, 1, true });
	quests.push_back({ 0x05000803, "Big.esm", 0x803, "BG_Meeting", false, false, { 10 }, 1, true, {}, false, "it has an objective only" });
	const auto more = make();
	REQUIRE(more.quests.size() == 3);
	CHECK(more.quests[2].quest == 0x05000802 && more.quests[2].flags == Protocol::StoryQuest::kRepeats && more.quests[2].picks.empty());
	CHECK(std::ranges::any_of(more.notes, [](const std::string& n) { return n.contains("BG_Meeting isn't shared, it is each player's own: it has an objective only"); }));
	quests.resize(2);

	quests[1].picks.resize(Protocol::MAX_STORY_PICKS + 1);  // more than a message holds
	quests[0].unread = true;                                // and one whose file can't be read
	const auto none = make();
	CHECK(none.quests.empty());
	CHECK(std::ranges::any_of(none.notes, [](const std::string& n) { return n.contains("BG_Job isn't shared: its plugin's file couldn't be read"); }));
	CHECK(std::ranges::any_of(none.notes, [](const std::string& n) { return n.contains("BG_Story isn't shared: 65 of its places and people"); }));
}

TEST("plugin fills: on the installed game's files the rule finds our lists of radiants, and none of the quests shared by their stages (skipped without the game)")
{
	std::string why;
	const auto  data = GameFiles::Data(why);
	if (!data) {
		Test::Print("  skipped: %s\n", why.c_str());
		return;
	}
	// what the rule leaves to the lists, and why it is no danger to a mod's quest shared by its stages, or how it is told
	const std::set<std::string_view> missed{
		"InstR05", "BoSR01PostHello", "MinDefendCastle", "MinDefendCastleRadiantStarter", "MinDefendCastle_Attackers",                             // nothing in them is picked: the same in every game
		"DN121", "DN151", "FFDiamondCity05", "RRR01a", "RRR01b", "FFDiamondCityWanted01", "FFDiamondCityWanted04", "FFDiamondCityWanted07",  // run once
		"MS13CookeDies", "MS13NelsonDies", "MS13PaulDies",                                                                                         // run once, at a death
	};
	std::size_t                 found = 0, once = 0;
	const std::array<const char*, 4> files{ "Fallout4.esm", "DLCCoast.esm", "DLCRobot.esm", "DLCNukaWorld.esm" };
	for (std::uint8_t k = 0; k < files.size(); ++k) {
		std::ifstream in{ *data / files[k], std::ios::binary };
		if (!in) {
			continue;
		}
		const auto quests = PluginFills::Read(in, files[k]);
		REQUIRE(quests);
		for (const auto& [local, q] : *quests) {
			const auto* radiant = RadiantRules::Find(k, local);
			const bool  listed = radiant || QuestFilter::IsPerGame(k, local);
			if (listed && !q.EachGames()) {
				if (!radiant || !missed.contains(radiant->editorId)) {
					Test::Fail(__FILE__, __LINE__, std::format("{} {:06X} is on our lists, and the rule doesn't find it", files[k], local));
				}
			} else if (!listed && q.EachGames() && q.objectives > 0 && QuestFilter::IsSharedType(q.type)) {
				Test::Fail(__FILE__, __LINE__, std::format("{} {:06X} is shared by its stages, and the rule takes it for each game's own", files[k], local));
			}
			found += listed && q.EachGames();
			once += !listed && !q.Repeats() && q.picks > 0 && q.objectives > 0 && QuestFilter::IsSharedType(q.type);
		}
	}
	Test::Print("  %zu of our lists' quests found, %zu left to the lists; %zu shared quests that run once have an alias each game finds itself\n", found, missed.size(), once);
}
