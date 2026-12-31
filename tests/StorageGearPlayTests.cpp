// Weapons and armor in shared storage as the players' games do it: the plugin's own loot and storage code (LootGame.h) against a real
// server with gear on. Every gun is counted by its class (base, mods, name, condition) in every world.

#include "LootGame.h"
#include "StorageGearGame.h"

#include "StorageBook.h"
#include "game/GearStacks.h"

#include <format>
#include <string>

namespace
{
	using LootTest::Game;
	using Raw = GearTest::Game;  // a friend's game that sends what the test says
	using GearTest::AMMO;
	using GearTest::Ammo;
	using GearTest::CHEST;
	using GearTest::FRIEND_ID;
	using GearTest::FRIEND_PEER;
	using GearTest::Gun;
	using GearTest::HOST_ID;
	using GearTest::HOST_PEER;
	using Protocol::GearEntry;
	using namespace TestServer;

	GearEntry Legendary()
	{
		auto gun = Gun(GearTest::SIGHT);
		gun.mods.push_back({ GearTest::BARREL, 1, 2 });
		gun.name = "Old Reliable";
		gun.percent = 42;
		return gun;
	}

	void Ready(Game& a_game, bool a_gear)
	{
		a_game.items[Gun(1).base] = { .kind = LootScope::Item::kWeapon };
		a_game.items[AMMO] = { .kind = LootScope::Item::kAmmo };
		a_game.holderFacts[CHEST] = { .kind = LootScope::Holder::kContainer, .storage = true };
		a_game.pools = true;
		a_game.gear = a_gear;
		a_game.used.insert(CHEST);
	}

	// The host's game, and a friend who sends what the test says.
	struct Listed
	{
		Fixture f;
		Game    host{ HOST_PEER, HOST_ID };
		Raw     guest{ f, FRIEND_PEER, FRIEND_ID };

		explicit Listed(bool a_gear = true) :
			f(GearTest::Options(a_gear))
		{
			f.fake->SetLocal(HOST_PEER);
			host.host = true;
			Ready(host, a_gear);
		}

		void Start()
		{
			host.Join(f, "Host");
			host.Receive(f);
			guest.Join();
			guest.Settle();
			guest.Hear();
		}

		void Again()
		{
			host.storage.State().Unlist(CHEST);
			host.Receive(f);
		}

		// What the friend is shown.
		[[nodiscard]] GearTest::Guns Shown()
		{
			f.Advance(std::chrono::seconds{ 2 });  // (views are only so many a second)
			guest.heard.clear();
			guest.View();
			guest.Hear();
			GearTest::Guns out;
			for (const auto& packet : guest.heard) {
				if (Protocol::PeekType(packet) == MT::kStorageContents) {
					const auto listing = Protocol::DecodeStorageListing(packet);
					REQUIRE(listing);
					out = {};
					for (const auto& stack : listing->stacks) {
						const auto gun = guest.Stands(stack.item);
						REQUIRE(gun);
						out.Add(*gun, stack.count);
					}
				}
			}
			return out;
		}
	};
}

TEST("gear in play: the host's container is listed gun by gun, each with its mods, name and condition")
{
	Listed s;
	(void)s.host.Number(Gun(7));  // (its numbers aren't the session's)
	s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(1)), 2 }, { s.host.Number(Gun(2)), 1 }, { s.host.Number(Legendary()), 1 } };
	s.Start();
	const auto shown = s.Shown();
	CHECK(shown.held.size() == 4u);
	CHECK(shown.Of(Ammo()) == 40);
	CHECK(shown.Of(Gun(1)) == 2);
	CHECK(shown.Of(Gun(2)) == 1);
	CHECK(shown.Of(Legendary()) == 1);
}

TEST("gear in play: with gear off no gun is listed or named")
{
	Listed s{ false };
	s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(1)), 2 } };
	s.Start();
	const auto shown = s.Shown();
	CHECK(shown.held.size() == 1u);
	CHECK(shown.Of(Ammo()) == 40);
	CHECK(s.host.gearSent == 0u);
}

TEST("gear in play: a container whose guns can't all be told isn't listed, and stays as it was last told")
{
	Listed s;
	s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(1)), 2 } };
	s.host.gearUntold.insert(CHEST);
	s.Start();
	CHECK(!s.host.storage.State().Listed(CHEST));
	CHECK(s.Shown().held.empty());

	s.host.gearUntold.clear();
	s.host.Receive(s.f);
	CHECK(s.host.storage.State().Listed(CHEST));
	CHECK(s.Shown().Of(Gun(1)) == 2);

	s.host.gearUntold.insert(CHEST);
	s.Again();
	CHECK(!s.host.storage.State().Listed(CHEST));
	const auto shown = s.Shown();
	CHECK(shown.Of(Gun(1)) == 2);
	CHECK(shown.Of(Ammo()) == 40);
}

TEST("gear in play: of more kinds than a listing holds, a friend's gun and those listed before stay in it")
{
	Listed     s;
	const auto most = static_cast<std::uint32_t>(Protocol::MAX_STORAGE_STACKS);
	// (These have the lowest numbers, and come last into the chest.)
	std::vector<std::uint32_t> later;
	for (std::uint32_t i = 0; i < 8; ++i) {
		later.push_back(s.host.Number(Gun(5000 + i)));
	}
	auto& chest = s.host.holders[CHEST];
	for (std::uint32_t i = 1; i < most; ++i) {
		chest[s.host.Number(Gun(i))] = 1;
	}
	s.Start();
	CHECK(s.Shown().held.size() == most - 1);

	s.guest.Name({ Legendary() });
	s.guest.carried.Add(Legendary(), 1);
	s.guest.Move(Legendary(), 1);
	s.host.Receive(s.f);
	s.guest.Hear();
	CHECK(s.guest.refused.empty());
	CHECK(s.host.In(CHEST, s.host.Number(Legendary())) == 1);

	for (const auto item : later) {
		chest[item] = 1;
	}
	for (int i = 0; i < 2; ++i) {
		s.Again();
		const auto shown = s.Shown();
		CHECK(shown.held.size() == most);
		CHECK(shown.Of(Legendary()) == 1);
		CHECK(shown.Of(Gun(1)) == 1);
		CHECK(shown.Of(Gun(most - 1)) == 1);
		CHECK(shown.Of(Gun(5000)) == 0);
	}
}

TEST("gear in play: a full listing made before a friend's put was heard of doesn't put their gun out")
{
	StorageBook::Book        book;
	Protocol::StorageListing listing{ CHEST, 0, {} };
	for (std::uint32_t i = 1; i <= Protocol::MAX_STORAGE_STACKS; ++i) {
		listing.stacks.push_back({ i, 1 });
	}
	constexpr std::uint32_t                             GIVEN = 0x0000'9999;
	const std::vector<Protocol::IndexedContainerChange> log{ { 0, 2, { CHEST, GIVEN, 1 } } };
	CHECK(book.List(1, true, listing, log) == StorageBook::Listed::kClaimed);
	CHECK(book.HeldAll(CHEST).contains(GIVEN));
	CHECK(book.HeldAll(CHEST).size() == Protocol::MAX_STORAGE_STACKS + 1);
}

TEST("gear in play: the copies that stand for gifts aren't counted, and with one missing nothing is told")
{
	const auto stack = [](std::int32_t a_count, bool a_quest = false) {
		return GiftBook::Stack{ .base = 0x4822, .count = a_count, .mods = { { 1, 0, 1 } }, .health = 0.8f, .name = "Old Reliable", .quest = a_quest };
	};
	const auto     cls = GiftBook::ClassOf(stack(1));
	GearWire::Wire wire;
	const auto     left = GearStacks::WithoutCopies({ stack(1, true), stack(3) }, { cls, cls });
	REQUIRE(left);
	const auto counted = wire.Count(*left);
	REQUIRE(counted);
	CHECK(counted->size() == 1u);
	CHECK(counted->at(wire.Number(stack(1))) == 1);
	CHECK(!GearStacks::WithoutCopies({ stack(1, true), stack(1) }, { cls, cls }));  // (a quest's gun is never a copy)
}

TEST("gear in play: a quest's gun isn't counted, and one there is no number for means nothing is told")
{
	const auto stack = [](std::uint32_t a_mod, bool a_quest = false) { return GiftBook::Stack{ .base = 0x4822, .count = 1, .mods = { { a_mod, 0, 1 } }, .quest = a_quest }; };
	GearWire::Wire wire;
	auto           counted = wire.Count({ stack(1), stack(2, true) });
	REQUIRE(counted);
	CHECK(counted->size() == 1u);
	for (std::uint32_t mod = 1; mod <= Protocol::MAX_GEAR_NUMBERS; ++mod) {
		REQUIRE(wire.Number(stack(mod)) != 0);
	}
	CHECK(wire.Count({ stack(1) }));
	CHECK(wire.Count({ stack(1), stack(9999, true) }));
	CHECK(!wire.Count({ stack(1), stack(9999) }));
}
