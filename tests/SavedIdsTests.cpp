// The co-save records' form IDs after the load order changed between the save and its load (SavedIds.h): each names the same
// form as at the save, or is left out with its plugin. Before, an ID was read as it was written: a mod's item of the save
// named another mod's item, or none.

#include "Test.h"

#include "game/FrameLoan.h"
#include "game/FriendFrame.h"
#include "game/RadiantRules.h"
#include "game/ResyncRecord.h"
#include "game/SavedIds.h"
#include "game/StorageRecord.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace
{
	constexpr std::uint32_t CHEST = 0x0001B2C4;    // the game's own: never moves
	constexpr std::uint32_t WATER = 0x000366C4;
	constexpr std::uint32_t RUNTIME = 0xFF0012AB;
	constexpr std::uint32_t MOD_CHEST = 0x07000800;  // a mod that was 07 at the save and is 06 now
	constexpr std::uint32_t MOD_CHEST_NOW = 0x06000800;
	constexpr std::uint32_t MOD_ITEM = 0x07000801;
	constexpr std::uint32_t MOD_ITEM_NOW = 0x06000801;
	constexpr std::uint32_t LIGHT_ITEM = 0xFE003801;  // a light plugin's, moved too
	constexpr std::uint32_t LIGHT_ITEM_NOW = 0xFE002801;
	constexpr std::uint32_t GONE = 0x06000801;  // the mod that was 06: removed (the same number as MOD_ITEM_NOW)

	std::optional<std::uint32_t> Resolve(std::uint32_t a_id)
	{
		switch (a_id >> 24) {
		case 0x00:
			return a_id;
		case 0x07:
			return (a_id & 0x00FFFFFF) | 0x06000000;
		case 0xFE:
			return a_id - 0x1000;
		default:
			return std::nullopt;
		}
	}
}

TEST("saved ids: an id follows its plugin, one made at runtime stays, and one of a removed plugin is none")
{
	const auto taken = [](std::uint32_t a_id) { return SavedIds::Take(a_id, Resolve) ? a_id : 0; };
	CHECK(taken(WATER) == WATER);
	CHECK(taken(MOD_ITEM) == MOD_ITEM_NOW);
	CHECK(taken(LIGHT_ITEM) == LIGHT_ITEM_NOW);
	CHECK(taken(RUNTIME) == RUNTIME);
	CHECK(taken(GONE) == 0);
	CHECK(taken(0) == 0);
}

TEST("saved ids: shared storage's unanswered moves, its stash on the way and its counts follow the load order")
{
	StorageRecord::Record saved{ .session = 7, .unanswered = { { CHEST, GONE, -1 }, { MOD_CHEST, MOD_ITEM, -2 }, { CHEST, WATER, 3 } }, .lacksFrom = 3, .lacks = { 4 }, .gaveBack = { 1 } };
	saved.pile.onWay = { { CHEST, GONE, 5 }, { RUNTIME, LIGHT_ITEM, 2 } };
	saved.pile.balances = { { { CHEST, GONE }, { 9, 0 } }, { { CHEST, MOD_ITEM }, { 7, 2 } }, { { CHEST, WATER }, { -4, 0 } } };
	saved.pile.counted = true;
	auto read = StorageRecord::Decode(StorageRecord::VersionFor(saved), StorageRecord::Encode(saved));
	REQUIRE(read);
	CHECK(StorageRecord::ToOurs(*read, Resolve) == 3);
	CHECK((read->unanswered == std::vector<Protocol::ContainerChange>{ { MOD_CHEST_NOW, MOD_ITEM_NOW, -2 }, { CHEST, WATER, 3 } }));
	StorageRecord::Record ours;
	ours.pile.onWay = { { RUNTIME, LIGHT_ITEM_NOW, 2 } };
	ours.pile.balances = { { { CHEST, MOD_ITEM_NOW }, { 7, 2 } }, { { CHEST, WATER }, { -4, 0 } } };
	ours.pile.counted = true;
	CHECK(read->pile == ours.pile);
	CHECK((read->session == 7 && read->lacksFrom == 3 && read->lacks == saved.lacks && read->gaveBack == saved.gaveBack));
}

TEST("saved ids: changes waiting for their container, and the book of built ones, follow the load order")
{
	constexpr std::uint32_t PIECE = 0x07000800;  // a builder's own number for a piece: not ours to move
	ResyncRecord::Record    saved;
	saved.waiting = { { 1, { MOD_CHEST, WATER, 1 } }, { 2, { CHEST, GONE, 4 } }, { 3, { CHEST, MOD_ITEM, 2 } }, { 4, { PIECE, MOD_ITEM, 5, 2 } } };
	// One piece and one copy of it, as Book::Record writes them.
	REQUIRE(saved.book.Load({ 0, 1, 2, RUNTIME, 2, GONE, 3, MOD_ITEM, 1, 1, RUNTIME + 1, 2, RUNTIME, 2, GONE, 3, MOD_ITEM, 1 }));
	CHECK(ResyncRecord::ToOurs(saved, Resolve) == 3);
	REQUIRE(saved.waiting.size() == 3);
	CHECK((saved.waiting[0].index == 1 && saved.waiting[0].change == Protocol::ContainerChange{ MOD_CHEST_NOW, WATER, 1 }));
	CHECK((saved.waiting[1].index == 3 && saved.waiting[1].change == Protocol::ContainerChange{ CHEST, MOD_ITEM_NOW, 2 }));
	CHECK((saved.waiting[2].change == Protocol::ContainerChange{ PIECE, MOD_ITEM_NOW, 5, 2 }));
	CHECK((saved.book.Record() == std::vector<std::uint32_t>{ 0, 1, 2, RUNTIME, 1, MOD_ITEM_NOW, 1, 1, RUNTIME + 1, 2, RUNTIME, 1, MOD_ITEM_NOW, 1 }));
}

TEST("saved ids: a borrowed suit's items follow the load order, and go still when the frame's own mod is gone")
{
	FrameLoan::Record saved{ .copy = RUNTIME, .base = MOD_CHEST, .spawnId = 0xFF800005, .owner = 3 };
	saved.tags = { { .slot = 0, .base = MOD_ITEM, .name = "Sam's Helmet" }, { .slot = 1, .base = GONE, .name = "Sam's Arm" } };
	saved.forfeited = { { .slot = 2, .base = LIGHT_ITEM, .name = "Sam's Leg" } };
	auto moved = saved;
	CHECK(FrameLoan::ToOurs(moved, Resolve) == 1);
	CHECK(moved.base == MOD_CHEST_NOW);
	REQUIRE(moved.tags.size() == 1);
	CHECK((moved.tags[0] == FrameLoan::Tag{ .slot = 0, .base = MOD_ITEM_NOW, .name = "Sam's Helmet" }));
	REQUIRE(moved.forfeited.size() == 1);
	CHECK(moved.forfeited[0].base == LIGHT_ITEM_NOW);
	CHECK((moved.copy == saved.copy && moved.spawnId == saved.spawnId && moved.owner == saved.owner));

	auto frameGone = saved;
	frameGone.base = GONE;
	(void)FrameLoan::ToOurs(frameGone, Resolve);
	CHECK(frameGone.base == 0);
	CHECK(FrameLoan::ChooseAfterLoad(frameGone, false, 0, false) == FrameLoan::AfterLoad::kItems);
	CHECK(FrameLoan::Decode(FrameLoan::Encode(frameGone)) == frameGone);  // saved again before the items are off
}

TEST("saved ids: the frame copies a save kept follow the load order")
{
	std::vector<FriendFrame::KeptCopy> kept{ { RUNTIME, GONE, 2 }, { RUNTIME + 1, MOD_CHEST, 3 }, { RUNTIME + 2, WATER, 2 } };
	FriendFrame::ToOurs(kept, Resolve);
	CHECK((kept == std::vector<FriendFrame::KeptCopy>{ { RUNTIME + 1, MOD_CHEST_NOW, 3 }, { RUNTIME + 2, WATER, 2 } }));
}

TEST("saved ids: radiant runs follow the load order, their targets in the order they are compared in")
{
	using RadiantRules::Saved;
	Saved saved;
	saved.session = 7;
	saved.shared.push_back({ GONE, { { 2, 100 } }, { { 1, 1, CHEST } }, 7 });
	saved.shared.push_back({ MOD_CHEST, { { 2, 101 } }, { { 1, 1, GONE }, { 2, 1, MOD_ITEM }, { 3, 1, CHEST } }, 7 });
	saved.finished.push_back({ 7, { { 3, 5 } } });
	saved.intros = { { GONE, 1, {} }, { MOD_CHEST, 1, {} } };
	auto read = RadiantRules::Decode(RadiantRules::Encode(saved));
	REQUIRE(read);
	CHECK(RadiantRules::ToOurs(*read, Resolve) == 2);
	REQUIRE(read->shared.size() == 1);
	CHECK(read->shared[0].quest == MOD_CHEST_NOW);
	CHECK((read->shared[0].targets == std::vector<Protocol::RadiantFill>{ { 2, 1, MOD_ITEM_NOW }, { 3, 1, CHEST } }));
	CHECK(read->shared[0].runs == saved.shared[1].runs);
	CHECK(read->shared[0].targets == RadiantRules::TargetsOf(read->shared[0].targets));
	CHECK(read->finished == saved.finished);
	REQUIRE(read->intros.size() == 1);
	CHECK(read->intros[0].quest == MOD_CHEST_NOW);
}
