// The co-save's record of the weapons and armor in shared storage (GearRecord.h): by their kinds, whatever number each has in a run of
// the game, and beside the other records, which have none of them.

#include "Test.h"

#include "game/GearRecord.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace
{
	using GearRecord::Record;
	using GearStacks::Entry;

	constexpr std::uint32_t CHEST = 0x0002'0001;
	constexpr std::uint32_t AMMO = 0x0001'F276;
	constexpr std::uint32_t MOD_GUN = 0x0500'0800;  // of a plugin
	constexpr std::uint64_t SESSION = 0x1122'3344'5566'7788;

	Entry Plain() { return { .base = 0x0000'463F, .percent = 80 }; }
	Entry Named() { return { .base = 0x0000'463F, .mods = { { 0x0001'0001, 2, 1 }, { 0x0500'0801, 0, 3 } }, .templateIndex = 4, .name = "Old Reliable", .percent = 42 }; }
	Entry Modded() { return { .base = MOD_GUN, .percent = -1 }; }

	std::optional<std::uint32_t> Same(std::uint32_t a_id) { return a_id; }

	// One of everything.
	Record Full(GearWire::Wire& a_wire)
	{
		const auto plain = a_wire.Number(Plain());
		const auto named = a_wire.Number(Named());
		const auto modded = a_wire.Number(Modded());
		Record     out;
		out.session = SESSION;
		out.unanswered = { { 1, { CHEST, named, -1 } }, { 3, { CHEST, modded, 2 } } };
		out.onWay = { { CHEST, plain, 5 } };
		out.balances = { { { CHEST, plain }, { 3, 1 } }, { { CHEST, named }, { -1, 0 } } };
		out.lootSession = SESSION + 1;
		LootSync::Pending waits{ .index = 17, .change = { CHEST, named, -1 } };
		waits.ownShare = true;
		out.waiting = { waits, { .index = 18, .change = { CHEST, plain, 4 } } };
		out.waiting.back().apart = true;
		out.later = { { { CHEST, modded }, -2 } };
		out.mirrored = { { { CHEST, plain }, { 3, 2, 1 } } };
		out.mirroredSession = SESSION + 2;
		out.hands = { { named, 1 }, { plain, -2 } };
		return out;
	}

	std::vector<std::uint8_t> Bytes()
	{
		GearWire::Wire wire;
		return GearRecord::Encode(Full(wire), wire);
	}
}

TEST("gear record: a new run of the game reads everything by its kind, with numbers of its own")
{
	GearWire::Wire next;
	(void)next.Number(Entry{ .base = 0x0000'4822, .percent = 1 });  // others came first there
	(void)next.Number(Named());
	const auto bytes = Bytes();
	CHECK(bytes.size() <= GearRecord::MAX_LENGTH);
	const auto read = GearRecord::Decode(GearRecord::VERSION, bytes, Same, next);
	REQUIRE(read);
	CHECK(read->gone == 0u);
	const auto want = Full(next);
	CHECK(read->record.session == want.session);
	CHECK(read->record.unanswered == want.unanswered);
	CHECK(read->record.onWay == want.onWay);
	CHECK(read->record.balances == want.balances);
	CHECK(read->record.lootSession == want.lootSession);
	REQUIRE(read->record.waiting.size() == 2u);
	for (std::size_t i = 0; i < 2; ++i) {
		CHECK(read->record.waiting[i].index == want.waiting[i].index);
		CHECK(read->record.waiting[i].change == want.waiting[i].change);
		CHECK(read->record.waiting[i].ownShare == want.waiting[i].ownShare);
		CHECK(read->record.waiting[i].apart == want.waiting[i].apart);
	}
	CHECK(read->record.later == want.later);
	CHECK(read->record.mirrored == want.mirrored);
	CHECK(read->record.mirroredSession == want.mirroredSession);
	CHECK(read->record.hands == want.hands);
	const auto named = next.Find(next.Number(Named()));
	REQUIRE(named);
	CHECK(*named == Named());
}

TEST("gear record: with no weapon or armor there is none")
{
	GearWire::Wire wire;
	(void)wire.Number(Plain());
	Record empty;
	empty.session = empty.lootSession = empty.mirroredSession = SESSION;
	CHECK(GearRecord::Encode(empty, wire).empty());
}

TEST("gear record: one cut short, with more after it, or of another version isn't read, and gives no number")
{
	const auto     bytes = Bytes();
	GearWire::Wire wire;
	for (std::size_t length = 0; length < bytes.size(); ++length) {
		CHECK(!GearRecord::Decode(GearRecord::VERSION, std::span{ bytes }.first(length), Same, wire));
	}
	auto more = bytes;
	more.push_back(0);
	CHECK(!GearRecord::Decode(GearRecord::VERSION, more, Same, wire));
	CHECK(!GearRecord::Decode(GearRecord::VERSION + 1, bytes, Same, wire));
	CHECK(wire.Size() == 0u);
}

TEST("gear record: a gun of a mod that is gone is left out, and so is one that has a part of it")
{
	GearWire::Wire wire;
	const auto     read = GearRecord::Decode(GearRecord::VERSION, Bytes(), [](std::uint32_t a_id) { return (a_id >> 24) == 5 ? std::nullopt : std::optional{ a_id }; }, wire);
	REQUIRE(read);
	CHECK(wire.Size() == 1u);
	const auto plain = wire.Number(Plain());
	CHECK(read->record.unanswered.empty());
	CHECK(read->record.onWay.size() == 1u);
	CHECK((read->record.balances == GearRecord::PileStash::Balances{ { { CHEST, plain }, { 3, 1 } } }));
	CHECK(read->record.waiting.size() == 1u);
	CHECK(read->record.later.empty());
	CHECK((read->record.hands == std::map<std::uint32_t, std::int64_t>{ { plain, -2 } }));
	CHECK(read->gone == 6u);
	// Moved in the load order it is there.
	GearWire::Wire moved;
	const auto     there = GearRecord::Decode(GearRecord::VERSION, Bytes(), [](std::uint32_t a_id) { return std::optional{ (a_id >> 24) == 5 ? a_id + 0x0100'0000 : a_id }; }, moved);
	REQUIRE(there);
	CHECK(there->gone == 0u);
	CHECK(moved.Find(there->record.later.begin()->first.second)->base == MOD_GUN + 0x0100'0000);
}

TEST("gear record: the other records have none of it, are as without it, and get it back in its place")
{
	GearWire::Wire wire;
	const auto     gun = wire.Number(Named());

	StorageRecord::Record plain{ .session = SESSION, .unanswered = { { CHEST, AMMO, 1 }, { CHEST, AMMO, -2 }, { CHEST, AMMO, 3 } } };
	plain.pile.counted = true;
	plain.pile.onWay = { { CHEST, AMMO, 7 } };
	plain.pile.balances = { { { CHEST, AMMO }, { 4, 0 } } };
	auto both = plain;
	both.unanswered.insert(both.unanswered.begin() + 1, { CHEST, gun, -1 });
	both.unanswered.push_back({ CHEST, gun, 1 });
	both.pile.balances[{ CHEST, gun }] = { 1, 0 };
	const auto whole = both;
	Record     guns;
	GearRecord::Split(both, guns);
	CHECK(StorageRecord::Encode(both) == StorageRecord::Encode(plain));
	GearRecord::Join(guns, both);
	CHECK(both.unanswered == whole.unanswered);
	CHECK(both.pile == whole.pile);

	// Nothing else was there: no record of it, and the session is ours.
	StorageRecord::Record none;
	GearRecord::Join(guns, none);
	CHECK(none.session == SESSION);
	CHECK(none.unanswered.size() == 2u);
	CHECK(none.pile.counted);
	// Another session's.
	StorageRecord::Record other{ .session = SESSION + 9 };
	GearRecord::Join(guns, other);
	CHECK(other.Empty());

	StashWorld::Record world{ .characters = { 7 }, .untouched = { CHEST }, .waiting = { { { CHEST, AMMO }, 5 } }, .mirrored = { { { CHEST, AMMO }, { 2, 1, 1 } } }, .mirroredSession = SESSION };
	const auto         without = world;
	world.waiting[{ CHEST, gun }] = -1;
	world.mirrored[{ CHEST, gun }] = { 1, 1, 1 };
	const auto with = world;
	Record     more;
	GearRecord::Split(world, more);
	CHECK(StashWorld::Encode(world) == StashWorld::Encode(without));
	StashWorld::Later    later;
	StashWorld::Mirrored copies;
	later.Set(world.waiting);
	copies.Set(world.mirrored, world.mirroredSession);
	GearRecord::Join(more, later, copies);
	CHECK(later.Waiting() == with.waiting);
	CHECK(copies.All() == with.mirrored);
	CHECK(copies.Session() == SESSION);
}

TEST("gear record: changes that wait go among the save's others in the session's order, and none of another session does")
{
	constexpr std::uint32_t GUN = Protocol::FIRST_GEAR_NUMBER;
	LootSync::Loot          loot;
	loot.LoadRecord(SESSION, 30, { { .index = 10, .change = { CHEST, AMMO, 5 } }, { .index = 20, .change = { CHEST, AMMO, -5 } } });
	loot.AddWaiting(SESSION + 1, { { .index = 12, .change = { CHEST, GUN, 1 } } });
	CHECK(loot.Waiting().size() == 2u);
	loot.AddWaiting(SESSION, { { .index = 5, .change = { CHEST, GUN, 1 } }, { .index = 15, .change = { CHEST, GUN, -1 } } });
	std::vector<std::uint32_t> order;
	for (const auto& entry : loot.Waiting()) {
		order.push_back(entry.index);
	}
	CHECK((order == std::vector<std::uint32_t>{ 5, 10, 15, 20 }));
}

TEST("gear record: a gun of our player's share that waits is told in this record alone")
{
	constexpr std::uint32_t GUN = Protocol::FIRST_GEAR_NUMBER;
	LootSync::Pending       ammo{ .index = 10, .change = { CHEST, AMMO, -5 } };
	LootSync::Pending       gun{ .index = 11, .change = { CHEST, GUN, -1 } };
	ammo.ownShare = gun.ownShare = true;
	LootSync::Loot loot;
	loot.LoadRecord(SESSION, 30, { ammo });
	loot.AddWaiting(SESSION, { gun });
	CHECK((loot.SharesWaiting() == std::vector<std::uint32_t>{ 10 }));
	Record     guns;
	const auto rest = GearRecord::Split(loot.Waiting(), &guns);
	CHECK(rest.size() == 1u);
	REQUIRE(guns.waiting.size() == 1u);
	CHECK(guns.waiting[0].ownShare);
}

TEST("gear record: of what another session put into our copies only what lies there is kept beside this one's")
{
	constexpr std::uint32_t GUN = Protocol::FIRST_GEAR_NUMBER;
	for (const bool same : { true, false }) {
		StashWorld::Later    later;
		StashWorld::Mirrored copies;
		copies.Set({ { { CHEST, AMMO }, { 9, 8, 7 } } }, SESSION);
		Record guns;
		guns.mirrored = { { { CHEST, GUN }, { 3, 2, 1 } } };
		guns.mirroredSession = same ? SESSION : SESSION + 1;
		GearRecord::Join(guns, later, copies);
		CHECK(copies.Session() == SESSION);
		REQUIRE(copies.All().contains({ CHEST, GUN }));
		const auto& got = copies.All().at({ CHEST, GUN });
		CHECK(got.there == 3);
		CHECK(got.ours == (same ? 2 : 0));
		CHECK(got.now == (same ? 1 : 0));
		CHECK(copies.All().at({ CHEST, AMMO }).ours == 8);
	}
}
