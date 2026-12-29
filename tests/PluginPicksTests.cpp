#include "Test.h"

#include "PluginPicks.h"

#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

// Which of a quest's picks every game must have the same, told from the plugins' files (common/PluginPicks.h).

namespace
{
	using PluginPicks::Pick;

	std::string U16(std::uint32_t a_v) { return { static_cast<char>(a_v), static_cast<char>(a_v >> 8) }; }
	std::string U32(std::uint32_t a_v) { return U16(a_v) + U16(a_v >> 16); }
	std::string Text(const std::string& a_text) { return U16(static_cast<std::uint32_t>(a_text.size())) + a_text; }
	std::string Field(const std::string& a_type, const std::string& a_data) { return a_type + U16(static_cast<std::uint32_t>(a_data.size())) + a_data; }
	std::string Record(const std::string& a_type, std::uint32_t a_form, const std::string& a_data)
	{
		return a_type + U32(static_cast<std::uint32_t>(a_data.size())) + U32(0) + U32(a_form) + std::string(8, '\0') + a_data;
	}
	std::string Group(const std::string& a_type, const std::string& a_records) { return "GRUP" + U32(static_cast<std::uint32_t>(a_records.size() + 24)) + a_type + U32(0) + std::string(8, '\0') + a_records; }
	std::string Head(bool a_master) { return Record("TES4", 0, a_master ? Field("MAST", std::string{ "Fallout4.esm" } + '\0') : std::string{}); }

	std::string Condition(std::uint16_t a_function, std::uint32_t a_first)
	{
		return Field("CTDA", std::string(8, '\0') + U16(a_function) + U16(0) + U32(a_first) + std::string(16, '\0'));
	}
	std::string Alias(const std::string& a_kind, std::uint32_t a_id, const std::string& a_fill, std::uint32_t a_flags = 0)
	{
		return Field(a_kind, U32(a_id)) + Field("FNAM", U32(a_flags)) + a_fill + Field("ALED", "");
	}
	std::string Tagged(std::uint32_t a_place, std::uint32_t a_tag) { return Field("ALFA", U32(a_place)) + Field("ALRT", U32(a_tag)); }
	std::string Place(std::uint32_t a_form, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& a_refs)
	{
		std::string rows;
		for (const auto& [tag, ref] : a_refs) {
			rows += U32(tag) + U32(ref) + std::string(8, '\0');
		}
		return Record("LCTN", a_form, Field("LCSR", rows));
	}
	// A quest's script data: one script with a property that holds an alias of the quest, no fragments, and a script on another alias.
	std::string Scripts(std::uint32_t a_quest, std::uint16_t a_named, std::uint16_t a_scripted)
	{
		const auto object = [&](std::uint16_t a_alias) { return U16(0) + U16(a_alias) + U32(a_quest); };
		return Field("VMAD", U16(6) + U16(2) + U16(1) + Text("BG_Script") + '\0' + U16(1) + Text("Alias_Named") + '\x01' + '\x01' + object(a_named) + '\x04' + U16(0) + Text("") + U16(1) +
								 object(a_scripted) + U16(6) + U16(2) + U16(1) + Text("BG_AliasScript") + '\0' + U16(0));
	}

	using Files = std::map<std::string, std::string>;

	std::optional<std::map<std::uint32_t, std::vector<Pick>>> Find(const Files& a_files)
	{
		return PluginPicks::Find("Big.esm", { "Fallout4.esm", "Big.esm" }, [&](const std::string& a_name) -> std::unique_ptr<std::istream> {
			const auto it = a_files.find(a_name);
			return it == a_files.end() ? nullptr : std::make_unique<std::istringstream>(it->second);
		});
	}

	constexpr std::uint32_t TOWER = 0x00000100, GUARD = 0x00000101, KEY = 0x00000102, DOOR = 0x00000103, BOX = 0x00000104, TOWN = 0x00000200;

	Files Game(const std::string& a_quests)
	{
		return { { "fallout4.esm", Head(false) + Group("LCTN", Place(TOWN, { { TOWER, 0x301 }, { TOWER, 0x302 }, { GUARD, 0x303 }, { GUARD, 0x304 }, { KEY, 0x305 }, { KEY, 0x306 }, { DOOR, 0x307 }, { BOX, 0x308 } })) },
			{ "big.esm", Head(true) + Group("LCTN", Place(TOWN, { { BOX, 0x01000900 } })) + Group("QUST", a_quests) } };
	}
}

TEST("plugin picks: a dungeon found by conditions and what is found in it are handed over; a guard's position and a fixed thing are not")
{
	const auto dungeon = Alias("ALLS", 1, Condition(562, 0));
	const auto entrance = Alias("ALST", 2, Tagged(1, KEY));
	const auto guard = Alias("ALST", 3, Tagged(1, GUARD));
	const auto person = Alias("ALST", 4, Field("ALFR", U32(0x14)) + Condition(72, 0));
	const auto picks = Find(Game(Record("QUST", 0x01000800, Field("QOBJ", U16(10)) + Field("QSTA", U32(2) + U32(0)) + Field("QSTA", U32(4) + U32(0)) + dungeon + entrance + guard + person)));
	REQUIRE(picks);
	REQUIRE(picks->size() == 1);
	CHECK((picks->at(0x800) == std::vector<Pick>{ { 1, true }, { 2 } }));
}

TEST("plugin picks: one of several things of a kind in a fixed place is a roll, and counts for what shows, holds, asks for or names it")
{
	const auto town = Alias("ALLS", 0, Field("ALFL", U32(TOWN)));
	// each a roll of two: shown by an objective, given items, named by a script, with a script on it, asked for by a line, none of these
	const auto aliases = town + Alias("ALST", 1, Tagged(0, TOWER)) + Alias("ALST", 2, Tagged(0, KEY) + Field("CNTO", U32(0xF) + U32(1))) + Alias("ALST", 3, Tagged(0, KEY)) +
	                     Alias("ALST", 4, Tagged(0, KEY)) + Alias("ALST", 5, Tagged(0, KEY)) + Alias("ALST", 6, Tagged(0, GUARD)) + Alias("ALST", 7, Tagged(0, DOOR)) + Alias("ALST", 8, Tagged(0, BOX));
	const auto objective = Field("QOBJ", U16(10)) + Field("QSTA", U32(1) + U32(0)) + Field("QSTA", U32(7) + U32(0)) + Field("QSTA", U32(8) + U32(0));
	const auto quest = Record("QUST", 0x01000800, Scripts(0x01000800, 3, 4) + objective + aliases);
	const auto line = Record("INFO", 0x01000A00, Condition(566, 5));
	const auto other = Record("QUST", 0x01000801, town + Alias("ALST", 5, Tagged(0, KEY)));  // the line is the first quest's: this one is asked for nothing
	const auto picks = Find(Game(quest + line + other));
	REQUIRE(picks);
	REQUIRE(picks->size() == 1);
	// 7 has one reference with its tag and 0 is a fixed place: the same everywhere. 8's tag has another one by the mod's own record.
	CHECK((picks->at(0x800) == std::vector<Pick>{ { 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 8 } }));
}

TEST("plugin picks: what a pick that counts was found from counts too, and one filled by another through it")
{
	const auto found = Alias("ALLS", 1, Condition(562, 0) + Field("ALFI", U32(2)), 0x2);
	const auto place = Alias("ALLS", 2, "");
	const auto boss = Alias("ALST", 3, Tagged(2, GUARD));
	const auto spokesman = Alias("ALST", 4, Field("ALFA", U32(3)));
	const auto event = Alias("ALST", 5, Field("ALFE", "SCPT"));
	const auto picks = Find(Game(Record("QUST", 0x01000800, Field("QSTA", U32(4) + U32(0)) + found + place + boss + spokesman + event)));
	REQUIRE(picks);
	CHECK((picks->at(0x800) == std::vector<Pick>{ { 1, true }, { 2, true }, { 3 }, { 4 } }));  // the event's thing is nobody's concern
}

TEST("plugin picks: where the start makes a person or thing that counts is handed over, as each game makes its own")
{
	const auto made = [](std::uint32_t a_at) { return Field("ALCO", U32(0x01000A00)) + Field("ALCA", U32(a_at)); };
	const auto town = Alias("ALLS", 0, Field("ALFL", U32(TOWN)));
	const auto shown = Field("QSTA", U32(11) + U32(0)) + Field("QSTA", U32(12) + U32(0)) + Field("QSTA", U32(14) + U32(0));
	// 11 a captive at the marker 1, 12 a part in the chest 2, 13 a guard nobody asks for at 3, 14 what 15 carries, made at 4
	const auto aliases = town + Alias("ALST", 1, Tagged(0, TOWER)) + Alias("ALST", 2, Tagged(0, KEY)) + Alias("ALST", 3, Tagged(0, GUARD)) + Alias("ALST", 4, Tagged(0, GUARD)) +
	                     Alias("ALST", 11, made(1)) + Alias("ALST", 12, made(0x80000002)) + Alias("ALST", 13, made(3)) + Alias("ALST", 14, made(0x8000000F)) + Alias("ALST", 15, made(4));
	const auto picks = Find(Game(Record("QUST", 0x01000800, shown + aliases)));
	REQUIRE(picks);
	REQUIRE(picks->size() == 1);
	CHECK((picks->at(0x800) == std::vector<Pick>{ { 1 }, { 2 }, { 4 } }));
	// a script that names what is made, with no objective, asks for nothing
	const auto unshown = Find(Game(Record("QUST", 0x01000800, Scripts(0x01000800, 11, 12) + aliases)));
	REQUIRE(unshown);
	CHECK(unshown->empty());
	// a marker found by conditions is only to be had where it is loaded, and the quest doesn't wait for one
	const auto loose = Find(Game(Record("QUST", 0x01000800, shown + Alias("ALST", 1, Condition(72, 0)) + Alias("ALST", 11, made(1)))));
	REQUIRE(loose);
	CHECK(loose->empty());
	// two made at each other end, and one at a place's only marker is the same everywhere
	const auto round = Find(Game(Record("QUST", 0x01000800, shown + town + Alias("ALST", 11, made(12)) + Alias("ALST", 12, made(11)) + Alias("ALST", 5, Tagged(0, DOOR)) + Alias("ALST", 14, made(5)))));
	REQUIRE(round);
	CHECK(round->empty());
}

TEST("plugin picks: one found around the player counts as any other")
{
	const auto shown = Field("QSTA", U32(1) + U32(0)) + Field("QSTA", U32(2) + U32(0));
	const auto picks = Find(Game(Record("QUST", 0x01000800, shown + Alias("ALST", 1, Condition(72, 0), 0x20) + Alias("ALST", 2, Condition(72, 0), 0x22))));
	REQUIRE(picks);
	CHECK((picks->at(0x800) == std::vector<Pick>{ { 1 }, { 2 } }));
}

TEST("plugin picks: a file cut short is said to be unread, aliases that go round end, and another plugin's quest is left alone")
{
	const auto round = Alias("ALST", 1, Field("ALFA", U32(2))) + Alias("ALST", 2, Field("ALFA", U32(1)));
	auto       files = Game(Record("QUST", 0x01000800, Field("QSTA", U32(1) + U32(0)) + round) + Record("QUST", 0x00000800, Alias("ALLS", 1, Condition(562, 0))));
	const auto picks = Find(files);
	REQUIRE(picks);
	CHECK(picks->empty());
	files["big.esm"].resize(files["big.esm"].size() - 5);
	CHECK(!Find(files));
	CHECK(!Find({}));
	const auto whole = Game(Record("QUST", 0x01000800, Scripts(0x01000800, 3, 4) + Alias("ALLS", 1, Condition(562, 0))));
	REQUIRE(Find(whole));
	for (std::size_t n = 0; n < whole.at("big.esm").size(); n += 3) {
		auto cut = whole;
		cut["big.esm"].resize(n);
		CHECK(!Find(cut) || whole.at("big.esm").substr(n, 4) == "GRUP");  // cut before a group of its own, it is a whole plugin with less in it
	}
}

TEST("plugin picks: aliases that lead to each other many ways, or one to the next in a long row, are each looked at once")
{
	// each found from the next one and filled by it too: 2 to the 200th ways from the first to the last
	std::string both;
	for (std::uint32_t k = 1; k <= 200; ++k) {
		both += Alias("ALST", k, Field("ALFA", U32(k + 1)) + (k > 1 ? Field("ALFI", U32(k - 1)) : std::string{}));
	}
	const auto shown = Field("QSTA", U32(1) + U32(0));
	const auto same = Find(Game(Record("QUST", 0x01000800, shown + both + Alias("ALST", 201, Field("ALUA", U32(0x14))))));
	REQUIRE(same);
	CHECK(same->empty());
	const auto differs = Find(Game(Record("QUST", 0x01000800, shown + both + Alias("ALST", 201, Condition(72, 0)))));
	REQUIRE(differs);
	REQUIRE(differs->contains(0x800));
	CHECK(differs->at(0x800).size() == 201);  // the first counts, and what it comes from with it

	std::string row;
	constexpr std::uint32_t LONG = 10000;
	for (std::uint32_t k = 1; k < LONG; ++k) {
		row += Alias("ALST", k, Field("ALFA", U32(k + 1)));
	}
	const auto far = Find(Game(Record("QUST", 0x01000800, shown + row + Alias("ALST", LONG, Condition(72, 0)))));
	REQUIRE(far);
	REQUIRE(far->contains(0x800));
	CHECK(far->at(0x800).size() == LONG);
}
