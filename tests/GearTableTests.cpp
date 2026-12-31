// The numbers that stand for weapons and armor in the shared pile (common/GearTable.h): which items are one class, what number
// each class has, and what a game calls them.

#include "Test.h"

#include "GearTable.h"
#include "game/GiftBook.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace
{
	using GearTable::Entry;
	using GearTable::FIRST;
	using GearTable::MAX_ENTRIES;
	using GearTable::Names;
	using GearTable::Table;

	constexpr std::uint32_t PISTOL = 0x0000'4822;
	constexpr std::uint32_t RIFLE = 0x0000'463F;
	constexpr std::uint32_t BARREL = 0x0001'0001;
	constexpr std::uint32_t SIGHT = 0x0001'0002;
	constexpr std::uint32_t GRIP = 0x0001'0003;

	Entry Gun()
	{
		return { .base = PISTOL, .mods = { { BARREL, 0, 1 }, { SIGHT, 1, 2 } }, .templateIndex = 3, .name = "Old Faithful", .percent = 80 };
	}

	// A gun of its own for each a_which.
	Entry Numbered(std::size_t a_which)
	{
		return { .base = static_cast<std::uint32_t>(a_which + 1), .mods = {}, .name = {} };
	}

	Table Full()
	{
		Table table;
		for (std::size_t i = 0; i < MAX_ENTRIES; ++i) {
			REQUIRE(table.Number(Numbered(i)) == FIRST + i);
		}
		return table;
	}
}

TEST("gear table: the same gun has the same number, and each new one the next")
{
	Table table;
	CHECK(table.Number(Gun()) == 0xFF000001);
	CHECK(table.Number(Numbered(0)) == 0xFF000002);
	CHECK(table.Number(Gun()) == 0xFF000001);
	CHECK(table.Number(Numbered(1)) == 0xFF000003);
	CHECK(table.Size() == 3);
}

TEST("gear table: another base, mod, name or percent is another number")
{
	Table table;
	const auto first = table.Number(Gun());

	auto base = Gun();
	base.base = RIFLE;
	auto otherMod = Gun();
	otherMod.mods[1].mod = GRIP;
	auto lessMods = Gun();
	lessMods.mods.pop_back();
	auto name = Gun();
	name.name = "Old Faithless";
	auto noName = Gun();
	noName.name.clear();
	auto percent = Gun();
	percent.percent = 79;
	auto noPercent = Gun();
	noPercent.percent = -1;  // no condition isn't a full one
	auto fullPercent = Gun();
	fullPercent.percent = 100;

	auto next = first;
	for (const auto& other : { base, otherMod, lessMods, name, noName, percent, noPercent, fullPercent }) {
		CHECK(table.Number(other) == ++next);
	}
	CHECK(table.Number(Gun()) == first);
}

TEST("gear table: the mods' order, index and rank and the template don't matter, and the first entry is kept")
{
	Table table;
	const auto number = table.Number(Gun());

	auto order = Gun();
	order.mods = { { SIGHT, 1, 2 }, { BARREL, 0, 1 } };
	CHECK(table.Number(order) == number);
	auto index = Gun();
	index.mods[0].index = 7;
	CHECK(table.Number(index) == number);
	auto rank = Gun();
	rank.mods[0].rank = 7;
	CHECK(table.Number(rank) == number);
	auto noTemplate = Gun();
	noTemplate.templateIndex = 0xFFFF;
	CHECK(table.Number(noTemplate) == number);

	CHECK(table.Size() == 1);
	const auto* kept = table.Find(number);
	REQUIRE(kept != nullptr);
	CHECK(*kept == Gun());
}

TEST("gear table: a repeated mod counts")
{
	Table table;
	auto  twice = Gun();
	twice.mods.push_back(twice.mods[0]);
	const auto once = table.Number(Gun());
	CHECK(table.Number(twice) == once + 1);
	// the same two forms, the other one repeated
	auto other = Gun();
	other.mods.push_back(other.mods[1]);
	CHECK(table.Number(other) == once + 2);
}

TEST("gear table: health that rounds to the same percent is one class")
{
	Table table;
	auto  gun = Gun();
	gun.percent = GearTable::Percent(0.801f);
	const auto number = table.Number(gun);
	gun.percent = GearTable::Percent(0.799f);
	CHECK(table.Number(gun) == number);
	gun.percent = GearTable::Percent(0.794f);
	CHECK(table.Number(gun) == number + 1);
}

TEST("gear table: health is rounded as a gift's is, also when it is no number, negative or above 1")
{
	constexpr float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();
	constexpr float ENDLESS = std::numeric_limits<float>::infinity();
	CHECK(GearTable::Percent(NOT_A_NUMBER) == -1);
	CHECK(GearTable::Percent(ENDLESS) == -1);
	CHECK(GearTable::Percent(-0.5f) == -1);
	CHECK(GearTable::Percent(0.0f) == 0);
	CHECK(GearTable::Percent(1.0f) == 100);
	CHECK(GearTable::Percent(1.5f) == 100);
	for (const float health : { NOT_A_NUMBER, ENDLESS, -ENDLESS, -1.0f, -0.001f, 1.001f, 2.0f }) {
		CHECK(GearTable::Percent(health) == GiftBook::Percent(health));
	}
	for (int i = 0; i <= 1000; ++i) {
		const auto health = static_cast<float>(i) / 1000.0f;
		CHECK(GearTable::Percent(health) == GiftBook::Percent(health));
	}
}

TEST("gear table: an entry that is not valid has no number")
{
	Table table;
	const auto refused = [&](const Entry& a_entry) { return !GearTable::Valid(a_entry) && table.Number(a_entry) == 0; };

	auto gun = Gun();
	gun.base = 0;
	CHECK(refused(gun));
	gun.base = 0xFF000801;
	CHECK(refused(gun));

	gun = Gun();
	gun.mods[1].mod = 0;
	CHECK(refused(gun));
	gun.mods.assign(Protocol::MAX_ITEM_MODS + 1, { BARREL, 0, 0 });
	CHECK(refused(gun));

	gun = Gun();
	gun.name.assign(Protocol::MAX_ITEM_NAME_LENGTH + 1, 'x');
	CHECK(refused(gun));

	gun = Gun();
	gun.percent = -2;
	CHECK(refused(gun));
	gun.percent = 101;
	CHECK(refused(gun));
	CHECK(table.Size() == 0);

	// as much as is allowed of everything
	gun = Gun();
	gun.base = 0xFEFF'FFFF;
	gun.mods.assign(Protocol::MAX_ITEM_MODS, { BARREL, 0, 0 });
	gun.name.assign(Protocol::MAX_ITEM_NAME_LENGTH, 'x');
	gun.percent = 100;
	CHECK(table.Number(gun) == FIRST);
	gun.percent = 0;
	CHECK(table.Number(gun) == FIRST + 1);
}

TEST("gear table: a mod a game made at runtime is refused, as no other game has it")
{
	Table table;
	auto  gun = Gun();
	gun.mods[1].mod = 0xFF00'0801;
	CHECK(!GearTable::Valid(gun));
	CHECK(table.Number(gun) == 0);
	CHECK(!Table::From(std::vector<Entry>{ gun }).has_value());
	gun.mods[1].mod = 0xFEFF'FFFF;
	CHECK(table.Number(gun) == FIRST);
}

TEST("gear table: a full table refuses a new class and still knows the ones it has")
{
	auto table = Full();
	CHECK(table.Size() == MAX_ENTRIES);
	CHECK(table.Number(Gun()) == 0);
	CHECK(table.Size() == MAX_ENTRIES);
	CHECK(table.Number(Numbered(0)) == FIRST);
	CHECK(table.Number(Numbered(MAX_ENTRIES - 1)) == FIRST + MAX_ENTRIES - 1);
}

TEST("gear table: only the numbers it can give are numbers, and only those it gave are found")
{
	CHECK(!GearTable::IsNumber(0));
	CHECK(!GearTable::IsNumber(PISTOL));
	CHECK(!GearTable::IsNumber(FIRST - 1));
	CHECK(GearTable::IsNumber(FIRST));
	CHECK(GearTable::IsNumber(FIRST + static_cast<std::uint32_t>(MAX_ENTRIES) - 1));
	CHECK(!GearTable::IsNumber(FIRST + static_cast<std::uint32_t>(MAX_ENTRIES)));
	CHECK(!GearTable::IsNumber(0xFFFF'FFFF));

	Table table;
	CHECK(table.Find(FIRST) == nullptr);
	const auto number = table.Number(Gun());
	CHECK(table.Find(number) != nullptr);
	CHECK(table.Find(0) == nullptr);
	CHECK(table.Find(FIRST - 1) == nullptr);
	CHECK(table.Find(number + 1) == nullptr);
}

TEST("gear table: read back from its entries, it gives the same numbers")
{
	Table table;
	// not in the order the classes sort in, so a table that sorted them would be seen
	const std::vector<Entry> guns{ Numbered(9), Gun(), Numbered(2), Numbered(5) };
	for (const auto& gun : guns) {
		CHECK(table.Number(gun) != 0);
	}
	auto back = Table::From(table.Entries());
	REQUIRE(back.has_value());
	CHECK(back->Entries() == guns);
	for (const auto& gun : guns) {
		CHECK(back->Number(gun) == table.Number(gun));
	}
	CHECK(back->Number(Numbered(7)) == FIRST + 4);

	const auto none = Table::From(std::vector<Entry>{});
	REQUIRE(none.has_value());
	CHECK(none->Size() == 0);
}

TEST("gear table: too many entries, one that is not valid or one class twice is no table")
{
	auto entries = Full().Entries();
	CHECK(Table::From(entries).has_value());
	entries.push_back(Gun());
	CHECK(!Table::From(entries).has_value());

	CHECK(!Table::From(std::vector<Entry>{ Gun(), Entry{}, Numbered(0) }).has_value());

	// the same class, though not the same entry
	auto again = Gun();
	again.templateIndex = 0xFFFF;
	again.mods[0].rank = 9;
	CHECK(!Table::From(std::vector<Entry>{ Gun(), Numbered(0), again }).has_value());
}

TEST("gear table: a table that may not grow knows its classes and takes no new one")
{
	Table table;
	CHECK(table.Number(Gun()) == FIRST);
	CHECK(table.Number(Gun(), false) == FIRST);
	CHECK(table.Number(Numbered(0), false) == 0);
	CHECK(table.Size() == 1u);
	CHECK(table.Number(Numbered(0)) == FIRST + 1);
}

TEST("gear table: a game's own numbers are 1, 2, 3 in the order it names them, until Clear")
{
	Names names;
	CHECK(names.Of(1) == 0);
	CHECK(names.Size() == 0u);
	CHECK(names.Add(FIRST + 7));
	CHECK(names.Add(FIRST));
	CHECK(names.Add(FIRST + 7));
	CHECK(names.Size() == 3u);
	CHECK(names.Of(0) == 0);
	CHECK(names.Of(1) == FIRST + 7);
	CHECK(names.Of(2) == FIRST);
	CHECK(names.Of(3) == FIRST + 7);
	CHECK(names.Of(4) == 0);
	CHECK(names.Of(0xFFFF'FFFF) == 0);

	names.Clear();
	CHECK(names.Of(1) == 0);
	CHECK(names.Of(3) == 0);
	CHECK(names.Add(FIRST + 2));
	CHECK(names.Of(1) == FIRST + 2);
}

TEST("gear table: a name with number 0 doesn't shift the later ones")
{
	Names names;
	CHECK(names.Add(FIRST));
	CHECK(names.Add(0));
	CHECK(names.Add(FIRST + 1));
	CHECK(names.Of(1) == FIRST);
	CHECK(names.Of(2) == 0);
	CHECK(names.Of(3) == FIRST + 1);
}

TEST("gear table: a game names as many as the table holds, and no more")
{
	Names names;
	for (std::size_t i = 0; i < MAX_ENTRIES; ++i) {
		REQUIRE(names.Add(FIRST));
	}
	CHECK(!names.Add(FIRST + 1));
	const auto most = static_cast<std::uint32_t>(MAX_ENTRIES);
	CHECK(names.Of(most) == FIRST);
	CHECK(names.Of(most + 1) == 0);
}
