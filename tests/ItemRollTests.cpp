// Leveled items rolled the same in every game (docs/SHARED-ROLLS.md, "Leveled items"): the pure part the engine's hooks
// use (ItemRoll.h): the respawn epoch, the seeds, the dice and a roll's lists.

#include "Test.h"

#include "game/ItemRoll.h"

#include <cmath>
#include <limits>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

namespace
{
	constexpr std::uint64_t SESSION = 0x1234'5678'9ABC'DEF0ull;
	constexpr std::uint64_t CHEST = 0x00AB'CDEF'0001'2345ull;  // a plugin reference's key
	constexpr std::uint64_t BODY = 0x00AB'CDEF'0001'2346ull;
	constexpr std::uint64_t LOOT_LIST = 0x00AB'CDEF'0002'0001ull;
	constexpr std::uint64_t AMMO_LIST = 0x00AB'CDEF'0002'0002ull;
	constexpr std::uint64_t MOD_LIST = 0x0099'0000'0000'0801ull;  // a list one game's mod adds entries to

	// A list as the engine reads it, in small: a chance of none, then one entry of a_entries by a draw.
	int ReadList(ItemRoll::Context& a_roll, std::uint64_t a_key, int a_entries, int a_extraDraws = 0)
	{
		const auto ordinal = a_roll.BeginList(a_key);
		int        picked = -1;
		if (a_roll.Draw() >= 0.25f) {  // 25% chance none
			picked = static_cast<int>(a_roll.Draw() * static_cast<float>(a_entries));
		}
		for (int i = 0; i < a_extraDraws; ++i) {
			(void)a_roll.Draw();  // what one game's version of the list draws and another's doesn't
		}
		a_roll.EndList(a_key, ordinal);
		return picked;
	}

	struct Chest
	{
		std::vector<int> items;
		float            modDraw = 0.0f;  // a draw after the lists (an item's mods)

		bool operator==(const Chest&) const = default;
	};

	Chest Fill(std::uint64_t a_session, std::uint64_t a_holder, std::uint32_t a_epoch, int a_modDraws = 0, int a_modEntries = 4)
	{
		auto  roll = ItemRoll::Context::Arm(ItemRoll::Kind::kInventory, 0x0001'2345, ItemRoll::SeedOf(a_session, a_holder, ItemRoll::Kind::kInventory, a_epoch), a_epoch, 20);
		Chest out;
		out.items.push_back(ReadList(roll, LOOT_LIST, 12));
		out.items.push_back(ReadList(roll, LOOT_LIST, 12));  // the same list twice (two entries of it): its own seed each time
		out.items.push_back(ReadList(roll, MOD_LIST, a_modEntries, a_modDraws));
		out.items.push_back(ReadList(roll, AMMO_LIST, 6));
		out.modDraw = roll.Draw();
		return out;
	}
}

TEST("ItemRoll: the respawn epoch is the session's days in threes")
{
	using ItemRoll::EpochOf;
	CHECK(EpochOf(0.0) == 0);
	CHECK(EpochOf(2.999) == 0);
	CHECK(EpochOf(3.0) == 1);
	CHECK(EpochOf(100.5) == 33);
	CHECK(EpochOf(-0.5) == ItemRoll::NO_EPOCH);
	CHECK(EpochOf(std::numeric_limits<double>::quiet_NaN()) == ItemRoll::NO_EPOCH);
	CHECK(EpochOf(std::numeric_limits<double>::infinity()) == ItemRoll::NO_EPOCH);
	CHECK(EpochOf(1e300) == ItemRoll::NO_EPOCH - 1);
}

TEST("ItemRoll: a respawn always lands in a later epoch than the roll before it")
{
	// The engine resets a cell no sooner than iHoursToRespawnCell after it was left (168 h, 7 days, in Fallout4.esm; 480 h
	// for a cleared cell), and its holders were rolled before that. An epoch is 3 days, so even a setting cut to 72 h by a
	// mod or an ini gives the new roll another epoch, whatever the days.
	for (double rolled = 0.0; rolled < 30.0; rolled += 0.137) {
		for (double left = rolled; left < rolled + 5.0; left += 0.71) {
			CHECK(ItemRoll::EpochOf(left + ItemRoll::EPOCH_DAYS) > ItemRoll::EpochOf(rolled));
		}
	}
}

TEST("ItemRoll: no seeded roll before the session's NPC level has come, as the NPC picks")
{
	using ItemRoll::RollLevel;
	// The window between the welcome (the session's id) and the session's world (its NPC level): under a shared rule, the
	// engine's own roll, not the session's dice at each game's own level.
	CHECK(!RollLevel(false, 0).has_value());
	// Once it has come, the lists are read at it.
	CHECK(RollLevel(false, 1) == std::optional<std::uint16_t>{ 1 });
	CHECK(RollLevel(false, 37) == std::optional<std::uint16_t>{ 37 });
	// Under `own` there is no session level to wait for: the session's dice at each game's own level (0), whatever came.
	CHECK(RollLevel(true, 0) == std::optional<std::uint16_t>{ 0 });
	CHECK(RollLevel(true, 37) == std::optional<std::uint16_t>{ 0 });
	static_assert(!ItemRoll::RollLevel(false, 0).has_value() && *ItemRoll::RollLevel(false, 12) == 12 && *ItemRoll::RollLevel(true, 12) == 0);
}

TEST("ItemRoll: a roll's seed is its session's, its holder's, its kind's and its epoch's")
{
	using ItemRoll::Kind;
	using ItemRoll::SeedOf;
	const auto seed = SeedOf(SESSION, CHEST, Kind::kInventory, 7);
	CHECK(seed == SeedOf(SESSION, CHEST, Kind::kInventory, 7));
	std::set<std::uint64_t> seen{ seed, SeedOf(SESSION + 1, CHEST, Kind::kInventory, 7), SeedOf(SESSION, BODY, Kind::kInventory, 7), SeedOf(SESSION, CHEST, Kind::kOutfit, 7),
		SeedOf(SESSION, CHEST, Kind::kDeath, 7), SeedOf(SESSION, CHEST, Kind::kInventory, 8) };
	CHECK(seen.size() == 6);
	// Apart from a list's own seeds and what follows it.
	CHECK(ItemRoll::ListSeed(seed, LOOT_LIST, 0) != ItemRoll::ListSeed(seed, LOOT_LIST, 1));
	CHECK(ItemRoll::ListSeed(seed, LOOT_LIST, 0) != ItemRoll::ListSeed(seed, AMMO_LIST, 0));
	CHECK(ItemRoll::ListSeed(seed, LOOT_LIST, 0) != ItemRoll::AfterSeed(seed, LOOT_LIST, 0));
}

TEST("ItemRoll: the dice give what the engine's generate_canonical does: [0, 1), never 1")
{
	ItemRoll::Stream stream{ 42 };
	double           sum = 0.0;
	constexpr int    DRAWS = 100000;
	for (int i = 0; i < DRAWS; ++i) {
		const float u = stream.Canonical();
		CHECK(u >= 0.0f && u < 1.0f);
		for (const int n : { 2, 3, 7, 100, 1000 }) {
			CHECK(static_cast<int>(u * static_cast<float>(n)) < n);  // RandomUInt(n) and the list's own picks stay in range
		}
		sum += u;
	}
	const double mean = sum / DRAWS;
	CHECK(std::fabs(mean - 0.5) < 0.01);
	// The largest a draw can be is below 1.
	CHECK(static_cast<float>((std::numeric_limits<std::uint64_t>::max)() >> 40) * (1.0f / 16777216.0f) < 1.0f);
}

TEST("ItemRoll: two games fill the same chest the same, whenever each fills it")
{
	const auto first = Fill(SESSION, CHEST, 4);
	CHECK(first == Fill(SESSION, CHEST, 4));
	// Another chest, a respawn (the next epoch) or another session: another roll (in these few lists, at least one of them).
	CHECK(!(first == Fill(SESSION, BODY, 4)));
	CHECK(!(first == Fill(SESSION, CHEST, 5)));
	CHECK(!(first == Fill(SESSION + 1, CHEST, 4)));
}

TEST("ItemRoll: a list only one game's mods change changes that list's items alone")
{
	// One game's version of MOD_LIST draws three more times and has more entries: the lists before and after it, and the
	// draws after the roll's lists, are the same as the other game's.
	const auto plain = Fill(SESSION, CHEST, 4);
	const auto modded = Fill(SESSION, CHEST, 4, 3, 9);
	CHECK(plain.items[0] == modded.items[0]);
	CHECK(plain.items[1] == modded.items[1]);
	CHECK(plain.items[3] == modded.items[3]);
	CHECK(plain.modDraw == modded.modDraw);
}

TEST("ItemRoll: a roll counts each list it reads; past sixteen lists the rest share one count")
{
	ItemRoll::Lists lists;
	CHECK(lists.Next(LOOT_LIST) == 0);
	CHECK(lists.Next(LOOT_LIST) == 1);
	CHECK(lists.Next(AMMO_LIST) == 0);
	CHECK(lists.Next(LOOT_LIST) == 2);
	for (std::uint64_t key = 1; key <= 14; ++key) {
		CHECK(lists.Next(key) == 0);
	}
	// Sixteen keys known: the seventeenth and after get ordinals of their own past MAX, still the same in every game.
	const auto a = lists.Next(0xF00D);
	const auto b = lists.Next(0xF00E);
	const auto c = lists.Next(0xF00D);
	CHECK(a >= ItemRoll::Lists::MAX);
	CHECK(b == a + 1);
	CHECK(c == b + 1);
	CHECK(lists.Next(AMMO_LIST) == 1);
}

TEST("ItemRoll: a roll's context lives in a thread_local without dynamic init")
{
	static_assert(std::is_trivially_copyable_v<ItemRoll::Context>);
	static_assert(std::is_trivially_destructible_v<ItemRoll::Context>);
	constexpr ItemRoll::Context idle{};
	CHECK(!idle.armed);
	constexpr auto armed = ItemRoll::Context::Arm(ItemRoll::Kind::kDeath, 0x0001'2345, 99, 3, 25);
	CHECK(armed.armed && armed.kind == ItemRoll::Kind::kDeath && armed.seed == 99 && armed.stream.state == 99 && armed.epoch == 3 && armed.level == 25);
	CHECK(std::string{ ItemRoll::Name(ItemRoll::Kind::kOutfit) } == "outfit");
}

TEST("ItemRoll: the list code reads the session's level as its player's, only while a roll at it runs")
{
	// A level-5 and a level-30 player rolling the same chest at the session's level 20 both read 20 as their own level (the
	// list's cap and its epic loot), so the cap no longer depends on whose game rolls it.
	constexpr auto armed = ItemRoll::Context::Arm(ItemRoll::Kind::kInventory, 0x0001'2345, 7, 1, 20);
	static_assert(armed.PlayerLevel() == std::optional<std::uint16_t>{ 20 });
	CHECK(armed.PlayerLevel() == std::optional<std::uint16_t>{ 20 });
	// `own`: the session's dice, each game's own level.
	CHECK(!ItemRoll::Context::Arm(ItemRoll::Kind::kDeath, 0x0001'2345, 7, 1, 0).PlayerLevel().has_value());
	// No roll on this thread (the engine's own, or a list read outside a holder's roll): the player's own.
	CHECK(!ItemRoll::Context{}.PlayerLevel().has_value());
}
