// Weapons and armor in shared storage as the players' games do it: the plugin's own loot and storage code (LootGame.h) against a real
// server with gear on. Every gun is counted by its class (base, mods, name, condition) in every world.

#include "LootGame.h"
#include "StorageGearGame.h"

#include "StorageBook.h"
#include "game/GearStacks.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <map>
#include <string>
#include <thread>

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

TEST("gear in play: a container with more kinds than a listing holds stays as it was told, a friend's gun too, also after a restart")
{
	Listed     s;
	const auto most = static_cast<std::uint32_t>(Protocol::MAX_STORAGE_STACKS);
	s.host.holders[CHEST][AMMO] = 40;
	s.Start();
	CHECK(s.Shown().held.size() == 1u);
	s.guest.Name({ Legendary() });
	s.guest.carried.Add(Legendary(), 1);
	s.guest.Move(Legendary(), 1);
	s.host.Receive(s.f);
	s.guest.Hear();
	CHECK(s.host.In(CHEST, s.host.Number(Legendary())) == 1);

	const auto fill = [&](Game& a_game) {
		for (std::uint32_t i = 1; i <= most - 1; ++i) {
			a_game.holders[CHEST][a_game.Number(Gun(i))] = 1;
		}
	};
	fill(s.host);  // with the ammo and the friend's, one too many
	s.Again();
	CHECK(!s.host.storage.State().Listed(CHEST));
	CHECK(!s.host.tooFull.empty());
	auto shown = s.Shown();
	CHECK(shown.held.size() == 2u);
	CHECK(shown.Of(Legendary()) == 1);

	// Their game again, from a save before the friend's put: other numbers, and nothing known of what was listed or who put what in.
	Game again{ HOST_PEER, HOST_ID };
	again.host = true;
	Ready(again, true);
	fill(again);
	again.holders[CHEST][AMMO] = 40;
	again.Join(s.f, "Host");
	again.Receive(s.f);
	CHECK(again.In(CHEST, again.Number(Legendary())) == 1);
	CHECK(!again.storage.State().Listed(CHEST));
	CHECK(!again.tooFull.empty());

	again.holders[CHEST].erase(again.Number(Gun(1)));
	again.Receive(s.f);
	CHECK(again.storage.State().Listed(CHEST));
	shown = s.Shown();
	CHECK(shown.held.size() == most);
	CHECK(shown.Of(Legendary()) == 1);
	CHECK(shown.Of(Gun(most - 1)) == 1);
}

TEST("gear in play: with no gun among them, more kinds than a listing holds are cut as ever")
{
	Listed s;
	for (std::uint32_t i = 1; i <= Protocol::MAX_STORAGE_STACKS + 1; ++i) {
		s.host.holders[CHEST][0x0010'0000 + i] = 1;
	}
	s.Start();
	CHECK(s.host.storage.State().Listed(CHEST));
	CHECK(s.host.tooFull.empty());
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

// ---- a friend's view ---------------------------------------------------------------------------------------------------

namespace
{
	constexpr std::uint32_t GUN = 1;  // (a mod number for Gun)

	// The host's game and a friend's, both the plugin's own code.
	struct Both
	{
		Fixture f;
		Game    host{ HOST_PEER, HOST_ID };
		Game    guest{ FRIEND_PEER, FRIEND_ID };

		explicit Both(Server::Options a_options = GearTest::Options(true)) :
			f(std::move(a_options))
		{
			f.fake->SetLocal(HOST_PEER);
			host.host = true;
			Ready(host, true);
			Ready(guest, true);
			(void)guest.Number(Gun(77));  // the two games' numbers aren't the same
		}

		void Start()
		{
			host.Join(f, "Host");
			host.Receive(f);
			guest.Join(f, "Friend");
			Settle();
		}

		void Settle()
		{
			for (int i = 0; i < 4; ++i) {
				guest.Receive(f);
				host.Receive(f);
			}
			guest.Receive(f);
		}

		void Open()
		{
			f.Advance(std::chrono::seconds{ 2 });
			guest.OpenMenu(f, CHEST);
			Settle();
		}

		void Close()
		{
			guest.CloseMenu(f);
			Settle();
		}

		static std::int64_t In(Game& a_game, const GearEntry& a_gun) { return a_game.In(CHEST, a_game.Number(a_gun)); }

		// Of a class in every world: the host's chest and pockets, the friend's pockets, and with no view open the friend's own chest.
		std::int64_t All(const GearEntry& a_gun)
		{
			return In(host, a_gun) + host.Carried(host.Number(a_gun)) + guest.Carried(guest.Number(a_gun)) + (guest.storage.State().Viewing() ? 0 : In(guest, a_gun));
		}
	};
}

TEST("gear in play: a friend sees the host's guns while the menu is open, and none of them stays")
{
	Both s;
	s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(GUN)), 2 }, { s.host.Number(Legendary()), 1 } };
	s.Start();
	s.Open();
	CHECK(Both::In(s.guest, Gun(GUN)) == 2);
	CHECK(Both::In(s.guest, Legendary()) == 1);
	CHECK(s.guest.In(CHEST, AMMO) == 40);
	s.Close();
	CHECK(Both::In(s.guest, Gun(GUN)) == 0);
	CHECK(Both::In(s.guest, Legendary()) == 0);
	CHECK(s.All(Gun(GUN)) == 2);
	CHECK(s.All(Legendary()) == 1);
}

TEST("gear in play: a gun nobody could tell stays in the friend's copy when the menu closes and when the contents come again")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 2 } };
	s.Start();
	s.Open();
	// Of a kind the session has there too, and of one it hasn't.
	s.guest.holders[CHEST][s.guest.Number(Gun(GUN))] += 1;
	s.guest.holders[CHEST][s.guest.Number(Legendary())] += 1;
	s.guest.storage.CopyShort(CHEST);  // (asks for the contents)
	s.f.Advance(std::chrono::seconds{ 2 });
	s.guest.Frame(s.f);
	s.Settle();
	CHECK(Both::In(s.guest, Gun(GUN)) == 3);
	CHECK(Both::In(s.guest, Legendary()) == 1);
	s.Close();
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);
	CHECK(Both::In(s.guest, Legendary()) == 1);
}

TEST("gear in play: host and friend take the last one of a kind at once, and the friend's own in the copy isn't touched")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.Start();
	s.Open();
	s.guest.holders[CHEST][s.guest.Number(Gun(GUN))] += 1;
	s.f.Advance(std::chrono::seconds{ 2 });
	s.host.Take(s.f, CHEST, s.host.Number(Gun(GUN)), 1);
	s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);
	s.Settle();
	CHECK(s.guest.storage.Stats().copyShorts == 1u);  // the host's came first: what the copy shows is asked for again
	CHECK(s.host.Carried(s.host.Number(Gun(GUN))) == 1);
	CHECK(s.guest.Carried(s.guest.Number(Gun(GUN))) == 0);
	s.Close();
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);
	CHECK(s.All(Gun(GUN)) == 2);
}

TEST("gear in play: a view the server closes leaves a gun nobody could tell where it is")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 2 } };
	s.Start();
	s.Open();
	s.guest.holders[CHEST][s.guest.Number(Gun(GUN))] += 1;
	s.guest.storage.OnRefused({ .container = CHEST, .reason = Protocol::StorageReason::kClosed });
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);
	s.Close();
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);
}

TEST("gear in play: what a friend's game can't make isn't shown, and their own of that kind is left alone")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 }, { s.host.Number(Legendary()), 1 } };
	const auto odd = s.guest.Number(Legendary());
	s.guest.unmade.insert(odd);
	s.guest.holders[CHEST] = { { odd, 1 } };
	s.guest.related = true;  // (their own things stay their own)
	s.Start();
	s.Open();
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);
	CHECK(s.guest.In(CHEST, odd) == 1);  // theirs
	// Another player takes the session's one.
	s.guest.storage.ShowGear({ CHEST, odd, -1 }, true);
	CHECK(s.guest.In(CHEST, odd) == 1);
	s.Close();
	CHECK(s.guest.In(CHEST, odd) == 1);
	CHECK(s.All(Legendary()) == 2);
}

TEST("gear in play: a friend's own guns are out of the way while the true copy shows, and back after it")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 2 } };
	s.guest.holders[CHEST] = { { s.guest.Number(Gun(GUN)), 1 }, { s.guest.Number(Legendary()), 1 } };
	s.guest.related = true;
	s.Start();
	s.Open();
	CHECK(Both::In(s.guest, Gun(GUN)) == 2);
	CHECK(Both::In(s.guest, Legendary()) == 0);
	s.Close();
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);
	CHECK(Both::In(s.guest, Legendary()) == 1);
}

TEST("gear in play: their own guns wait when the container can't take them back at once")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	const auto own = s.guest.Number(Legendary());
	s.guest.holders[CHEST] = { { own, 1 } };
	s.guest.related = true;
	s.Start();
	s.Open();
	s.guest.unloaded.insert(CHEST);
	s.Close();
	CHECK(s.guest.In(CHEST, own) == 0);
	s.guest.unloaded.clear();
	s.guest.Frame(s.f);
	CHECK(s.guest.In(CHEST, own) == 1);
}

TEST("gear in play: a friend's own guns go into the pile once, with their mods, name and condition")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 2 } };
	s.guest.holders[CHEST] = { { s.guest.Number(Gun(GUN)), 1 }, { s.guest.Number(Legendary()), 1 } };
	s.Start();
	s.Open();
	CHECK(Both::In(s.guest, Gun(GUN)) == 3);
	CHECK(Both::In(s.guest, Legendary()) == 1);
	CHECK(Both::In(s.host, Gun(GUN)) == 3);
	CHECK(Both::In(s.host, Legendary()) == 1);
	s.Close();
	CHECK(s.All(Gun(GUN)) == 3);
	CHECK(s.All(Legendary()) == 1);
	s.Open();
	CHECK(Both::In(s.guest, Gun(GUN)) == 3);
	s.Close();
	CHECK(s.All(Gun(GUN)) == 3);
	CHECK(s.All(Legendary()) == 1);
}

// ---- our players' moves ------------------------------------------------------------------------------------------------

TEST("gear in play: a friend takes a named legendary, and the host's game gives up that very one")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 2 }, { s.host.Number(Legendary()), 1 } };
	s.Start();
	s.Open();
	s.guest.Take(s.f, CHEST, s.guest.Number(Legendary()), 1);
	s.Settle();
	CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 1);
	CHECK(Both::In(s.host, Legendary()) == 0);
	CHECK(Both::In(s.host, Gun(GUN)) == 2);
	s.Close();
	CHECK(s.All(Legendary()) == 1);
	CHECK(s.All(Gun(GUN)) == 2);
}

TEST("gear in play: a friend puts a gun in, the host takes it out, and it is one gun all the way")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.guest.carried[s.guest.Number(Legendary())] = 1;
	s.Start();
	s.Open();
	s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
	s.Settle();
	CHECK(Both::In(s.host, Legendary()) == 1);
	CHECK(Both::In(s.guest, Legendary()) == 1);
	s.host.Take(s.f, CHEST, s.host.Number(Legendary()), 1);
	s.Settle();
	CHECK(s.host.Carried(s.host.Number(Legendary())) == 1);
	CHECK(Both::In(s.guest, Legendary()) == 0);
	s.Close();
	CHECK(s.All(Legendary()) == 1);
	CHECK(s.All(Gun(GUN)) == 1);
}

TEST("gear in play: a friend's take nobody could tell isn't told, and nobody loses a gun")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 2 } };
	s.Start();
	s.Open();
	s.guest.unreadable.insert(CHEST);
	s.f.Advance(std::chrono::seconds{ 2 });
	s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
	s.guest.Frame(s.f);
	s.Settle();
	CHECK(s.guest.unknown == 1u);
	CHECK(s.guest.Carried(s.guest.Number(Gun(GUN))) == 1);
	CHECK(Both::In(s.host, Gun(GUN)) == 2);   // (two of one: never told)
	CHECK(Both::In(s.guest, Gun(GUN)) == 2);  // the contents were asked for again
	s.Close();
	CHECK(s.All(Gun(GUN)) == 3);
}

TEST("gear in play: a friend's put nobody could tell stays theirs, in their own copy")
{
	Both s;
	s.guest.carried[s.guest.Number(Legendary())] = 1;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.guest.related = true;
	s.Start();
	s.Open();
	s.guest.unreadable.insert(CHEST);
	s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
	s.Settle();
	CHECK(Both::In(s.host, Legendary()) == 0);
	s.Close();
	CHECK(Both::In(s.guest, Legendary()) == 1);
	CHECK(s.All(Legendary()) == 1);
}

TEST("gear in play: a friend takes back out what nobody could tell they put in, and keeps it")
{
	Both s;
	s.guest.carried[s.guest.Number(Legendary())] = 1;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.guest.related = true;
	s.Start();
	s.Open();
	s.guest.unreadable.insert(CHEST);
	s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
	s.Settle();
	s.guest.unreadable.clear();
	s.guest.Take(s.f, CHEST, s.guest.Number(Legendary()), 1);
	s.Settle();
	CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 1);
	CHECK(s.guest.storage.State().InFlight() == 0u);
	s.Close();
	CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 1);
	CHECK(s.All(Legendary()) == 1);
	CHECK(s.guest.storage.Stats().takenBack == 0u);
}

TEST("gear in play: a friend takes out their own gun that their game couldn't make again, and keeps it")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	const auto odd = s.guest.Number(Legendary());
	s.guest.unmade.insert(odd);
	s.guest.holders[CHEST] = { { odd, 1 } };
	s.guest.related = true;
	s.Start();
	s.Open();
	CHECK(s.guest.In(CHEST, odd) == 1);
	s.guest.Take(s.f, CHEST, odd, 1);
	s.Settle();
	CHECK(s.guest.Carried(odd) == 1);
	s.Close();
	CHECK(s.guest.Carried(odd) == 1);
	CHECK(s.All(Legendary()) == 1);
}

TEST("gear in play: of the session's gun and one just like it of the friend's own, taken at once, one is told and both stay with them")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.Start();
	s.Open();
	const auto gun = s.guest.Number(Gun(GUN));
	s.guest.holders[CHEST][gun] += 1;
	s.guest.Take(s.f, CHEST, gun, 2);
	s.Settle();
	CHECK(Both::In(s.host, Gun(GUN)) == 0);
	CHECK(s.guest.Carried(gun) == 2);
	// One of them back in: that is a put as any, and the session's from then on.
	s.guest.Put(s.f, CHEST, gun, 1);
	s.Settle();
	CHECK(Both::In(s.host, Gun(GUN)) == 1);
	s.guest.Take(s.f, CHEST, gun, 1);
	s.Settle();
	CHECK(Both::In(s.host, Gun(GUN)) == 0);
	s.Close();
	CHECK(s.guest.Carried(gun) == 2);
	CHECK(s.All(Gun(GUN)) == 2);
}

TEST("gear in play: a move of the host's nobody could tell is made good by the listing")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 2 } };
	s.host.carried[s.host.Number(Legendary())] = 1;
	s.Start();
	s.host.unreadable.insert(CHEST);
	s.host.Put(s.f, CHEST, s.host.Number(Legendary()), 1);
	s.host.Take(s.f, CHEST, s.host.Number(Gun(GUN)), 1);
	s.Settle();
	CHECK(s.host.unknown == 2u);
	s.Open();
	CHECK(Both::In(s.guest, Legendary()) == 1);
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);
	s.Close();
}

TEST("gear in play: a take of a kind a gift of lies there isn't told as the pile's")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.Start();
	s.Open();
	s.guest.giftsAt.insert(s.guest.Number(Gun(GUN)));
	s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
	s.Settle();
	CHECK(s.guest.unknown == 1u);
	CHECK(Both::In(s.host, Gun(GUN)) == 1);
}

TEST("gear in play: with every number given, a gun without one isn't told, and the guard can see it beforehand")
{
	GearWire::Wire wire;
	const auto     old = wire.Number(Gun(1));
	for (std::uint32_t i = 0; wire.Size() < GearTable::MAX_ENTRIES; ++i) {
		auto gun = Legendary();
		gun.name = std::format("n{}", i);
		REQUIRE(wire.Number(gun) != 0);
	}
	CHECK(wire.Full());
	const auto stack = [](const GearEntry& a_gun) {
		const auto item = GearStacks::ItemOf(a_gun);
		return GearStacks::Stack{ .base = item.base, .count = 1, .templateIndex = item.templateIndex, .mods = item.mods, .health = item.health, .name = item.name };
	};
	CHECK(wire.Numbered({ stack(Gun(1)) }));
	CHECK(!wire.Numbered({ stack(Gun(1)), stack(Gun(2)) }));
	GearWire::Wire fresh;
	CHECK(!fresh.Numbered({ stack(Gun(1)) }));
	CHECK(fresh.Size() == 0u);  // (asked about, not given one)
	auto quests = stack(Gun(2));
	quests.quest = true;
	CHECK(wire.Numbered({ quests }));
	const StorageGate::Note known{ .container = CHEST, .base = Gun(1).base, .before = std::vector{ stack(Gun(1)) }, .after = std::vector<GearStacks::Stack>{}, .events = { { Gun(1).base, -1, true } } };
	const auto              told = GearMoves::Of(known, wire, [](const auto&) { return false; });
	REQUIRE(told.moves.size() == 1u);
	CHECK(told.moves.front().item == old);
	CHECK(told.moves.front().count == -1);
	auto other = known;
	other.before = std::vector{ stack(Gun(2)) };
	const auto none = GearMoves::Of(other, wire, [](const auto&) { return false; });
	CHECK(none.moves.empty());
	CHECK(none.again);
}

// ---- friends' changes in the host's container ----------------------------------------------------------------------------

TEST("gear in play: a friend takes a gun while another there has no number or is a gift's copy: it comes out, and isn't given back")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 }, { s.host.Number(Gun(8)), 1 } };
	s.Start();
	s.Open();
	s.host.gearUntold.insert(CHEST);                          // all of them can't be told
	s.host.strayGuns.insert({ CHEST, s.host.Number(Gun(8)) });  // and of that kind not either
	s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
	s.Settle();
	CHECK(Both::In(s.host, Gun(GUN)) == 0);
	CHECK(s.guest.Carried(s.guest.Number(Gun(GUN))) == 1);
	CHECK(s.host.storage.State().Stats().shorts == 0u);

	// Of the kind that can't be told it waits, and is no less the friend's.
	s.guest.Take(s.f, CHEST, s.guest.Number(Gun(8)), 1);
	s.Settle();
	CHECK(Both::In(s.host, Gun(8)) == 1);
	CHECK(s.guest.Carried(s.guest.Number(Gun(8))) == 1);
	CHECK(s.host.storage.State().Stats().shorts == 0u);
	s.host.strayGuns.clear();
	s.host.gearUntold.clear();
	(void)s.host.loot.Retry(CHEST, s.host);
	s.Settle();
	CHECK(Both::In(s.host, Gun(8)) == 0);
	s.Close();
	CHECK(s.All(Gun(8)) == 1);
	CHECK(s.All(Gun(GUN)) == 1);
}

TEST("gear in play: a friend's gun the host's game can't make waits, is listed, holds nothing up, and can be taken out again")
{
	for (const bool odd : { false, true }) {  // (known beforehand, or found out as it is made)
		Both s;
		s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(GUN)), 1 } };
		s.guest.carried = { { s.guest.Number(Legendary()), 2 }, { AMMO, 5 } };
		(odd ? s.host.odd : s.host.unmade).insert(s.host.Number(Legendary()));
		s.Start();
		s.Open();
		s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 2);
		s.guest.Put(s.f, CHEST, AMMO, 5);
		s.Settle();
		CHECK(Both::In(s.host, Legendary()) == 0);
		CHECK(s.host.In(CHEST, AMMO) == 45);
		CHECK(s.host.loot.Stats().gearApart == 1u);
		(void)s.host.loot.Retry(CHEST, s.host);
		s.host.loot.Retry(s.host, std::chrono::seconds{ 1 });
		CHECK(s.host.loot.Waiting().size() == 1u);
		s.host.storage.State().Unlist(CHEST);
		s.Settle();
		s.Close();
		s.Open();
		CHECK(Both::In(s.guest, Legendary()) == 2);

		s.guest.Take(s.f, CHEST, s.guest.Number(Legendary()), 1);
		s.Settle();
		CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 1);
		CHECK(s.host.storage.State().Stats().shorts == 0u);
		REQUIRE(s.host.loot.Waiting().size() == 1u);
		CHECK(s.host.loot.Waiting().front().change.count == 1);
		s.host.odd.clear();  // the mod is there again
		s.host.unmade.clear();
		(void)s.host.loot.Retry(CHEST, s.host);
		CHECK(Both::In(s.host, Legendary()) == 1);
		CHECK(s.host.loot.Waiting().empty());
		s.guest.Take(s.f, CHEST, s.guest.Number(Legendary()), 1);
		s.Settle();
		s.Close();
		CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 2);
		CHECK(s.All(Legendary()) == 2);
	}
}

TEST("gear in play: a gun that can't be made, found out behind a take that waited, doesn't hold back what came after it")
{
	for (const bool sweep : { false, true }) {
		Both s;
		s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(GUN)), 1 } };
		s.guest.carried = { { s.guest.Number(Legendary()), 1 }, { AMMO, 5 } };
		s.host.unmade.insert(s.host.Number(Legendary()));
		s.Start();
		s.Open();
		s.host.stuck = 100;
		s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
		s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
		s.guest.Put(s.f, CHEST, AMMO, 5);
		s.Settle();
		REQUIRE(s.host.loot.Waiting().size() == 3u);
		s.host.stuck = 0;
		if (sweep) {
			s.host.loot.Retry(s.host, std::chrono::seconds{ 1 });
		} else {
			(void)s.host.loot.Retry(CHEST, s.host);
		}
		CHECK(s.host.In(CHEST, AMMO) == 45);
		CHECK(Both::In(s.host, Gun(GUN)) == 0);
		CHECK(s.host.loot.Waiting().size() == 1u);
	}
}

TEST("gear in play: a take the host's game can't do just now waits, and only a gun that isn't there is given back")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 2 } };
	s.Start();
	s.Open();
	s.host.stuck = 1;
	s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
	s.guest.Receive(s.f);
	s.host.Receive(s.f);
	CHECK(s.host.stuck == 0);
	CHECK(s.host.storage.State().Stats().shorts == 0u);
	(void)s.host.loot.Retry(CHEST, s.host);
	s.Settle();
	CHECK(Both::In(s.host, Gun(GUN)) == 1);
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);

	s.host.holders[CHEST].clear();  // their world lost it
	s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
	s.Settle();
	CHECK(s.host.storage.State().Stats().shorts == 1u);
	CHECK(s.guest.Carried(s.guest.Number(Gun(GUN))) == 1);
	s.Close();
}

TEST("gear in play: a friend shuts the host's player out: their own gun comes into their hands as it is, and the friend's just like it stays")
{
	TempSessionFile file;
	auto            options = GearTest::Options(true);
	options.sessionFile = file.path.string();
	{
		Both s{ options };
		s.Start();
	}
	auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	saved->access = { { CHEST, FRIEND_ID, SessionFile::AccessMode::kChosen, { HOST_ID } } };
	REQUIRE(SessionFile::Save(file.path, *saved));

	Both s{ options };
	s.host.carried[s.host.Number(Legendary())] = 1;
	s.guest.carried[s.guest.Number(Legendary())] = 1;
	s.Start();
	s.Open();
	s.host.Put(s.f, CHEST, s.host.Number(Legendary()), 1);
	s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
	s.Settle();
	REQUIRE(Both::In(s.host, Legendary()) == 2);

	s.host.stuck = 1;
	s.f.fake->Deliver(FRIEND_PEER, Protocol::Encode(Protocol::SetStorageAccess{ CHEST, Protocol::AccessRule::kChosen, { { s.host.localId, false } } }));
	s.Settle();
	s.Settle();
	CHECK(s.host.stuck == 0);
	(void)s.host.loot.Retry(CHEST, s.host);
	s.Settle();
	CHECK(s.host.Carried(s.host.Number(Legendary())) == 1);
	CHECK(Both::In(s.host, Legendary()) == 1);
	CHECK(s.host.storage.State().Stats().shorts == 0u);
	s.Close();
	CHECK(s.All(Legendary()) == 2);
}

// ---- refused moves ----------------------------------------------------------------------------------------------------

namespace
{
	// Host and friend both take the only one there; the host's take is first.
	void BothTake(Both& a_s, const GearEntry& a_gun)
	{
		a_s.f.Advance(std::chrono::seconds{ 2 });
		a_s.host.Take(a_s.f, CHEST, a_s.host.Number(a_gun), 1);
		a_s.guest.Take(a_s.f, CHEST, a_s.guest.Number(a_gun), 1);
	}

	// The host has the container for themselves, before the friend's game hears of it.
	void OwnerOnly(Both& a_s)
	{
		a_s.f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::SetStorageAccess{ CHEST, Protocol::AccessRule::kOwnerOnly, {} }));
	}
}

TEST("gear in play: a refused take is that very gun out of the friend's hands, and none of their own")
{
	for (const bool away : { false, true }) {
		Both s;
		s.host.holders[CHEST] = { { s.host.Number(Legendary()), 1 } };
		s.guest.carried = { { s.guest.Number(Gun(GUN)), 1 } };
		s.Start();
		s.Open();
		BothTake(s, Legendary());
		s.guest.playerHere = !away;
		s.Settle();
		CHECK(s.guest.Carried(s.guest.Number(Legendary())) == (away ? 1 : 0));  // (a double until then, never a loss)
		CHECK(s.guest.storage.Hands().size() == (away ? 1u : 0u));
		s.guest.playerHere = true;
		(void)s.guest.Wait(s.f, std::chrono::seconds{ 2 });
		CHECK(s.guest.storage.Hands().empty());
		CHECK(s.guest.storage.Stats().usedUp == 0);
		CHECK(s.host.Carried(s.host.Number(Legendary())) == 1);
		s.Close();
		CHECK(s.All(Legendary()) == 1);
		CHECK(s.All(Gun(GUN)) == 1);
	}
}

TEST("gear in play: a refused take of a gun the friend no longer has leaves both with one, and one they put back is one")
{
	for (const bool putBack : { false, true }) {
		Both s;
		s.host.holders[CHEST] = { { s.host.Number(Legendary()), 1 } };
		s.guest.carried = { { s.guest.Number(Gun(GUN)), 1 } };
		s.Start();
		s.Open();
		BothTake(s, Legendary());
		if (putBack) {
			s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
		} else {
			s.guest.carried[s.guest.Number(Legendary())] = 0;  // (sold)
		}
		s.Settle();
		s.Settle();
		CHECK(s.guest.storage.Stats().usedUp == (putBack ? 0 : 1));
		CHECK(s.guest.storage.Stats().outAgain == (putBack ? 1 : 0));
		s.Close();
		CHECK(s.All(Legendary()) == 1);
		CHECK(s.All(Gun(GUN)) == 1);
	}
}

TEST("gear in play: a refused put comes back to the friend as it was, also when their hands can't take it at once")
{
	for (const int kind : { 0, 1, 2 }) {
		Both s;
		s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
		s.guest.carried = { { s.guest.Number(Legendary()), 1 } };
		s.Start();
		s.Open();
		OwnerOnly(s);
		s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
		s.guest.playerHere = kind != 1;
		s.guest.refuseHands = kind == 2 ? 1 : 0;
		s.Settle();
		CHECK(s.guest.storage.Stats().givenBack == 1u);
		CHECK(Both::In(s.host, Legendary()) == 0);
		CHECK(s.guest.Carried(s.guest.Number(Legendary())) == (kind == 0 ? 1 : 0));
		CHECK(s.guest.storage.Hands().size() == (kind == 0 ? 0u : 1u));
		s.guest.playerHere = true;
		s.guest.LeaveSession(s.f);  // out of the session too: it is theirs
		(void)s.guest.Wait(s.f, std::chrono::seconds{ 3 });
		CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 1);
		CHECK(s.guest.storage.Hands().empty());
		CHECK(s.All(Legendary()) == 1);
		CHECK(s.All(Gun(GUN)) == 1);
	}
}

TEST("gear in play: a refused move that waits is tried until it is done, and a gun gone by then is counted")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Legendary()), 1 } };
	s.guest.carried = { { s.guest.Number(Gun(GUN)), 1 } };
	s.Start();
	s.Open();
	BothTake(s, Legendary());
	s.guest.playerHere = false;
	OwnerOnly(s);
	s.guest.Put(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
	s.Settle();
	CHECK(s.guest.storage.Hands().size() == 2u);
	s.guest.carried[s.guest.Number(Legendary())] = 0;
	s.guest.playerHere = true;
	s.guest.refuseHands = 4;  // two rounds of both
	(void)s.guest.Wait(s.f, std::chrono::seconds{ 8 });
	CHECK(s.guest.storage.Hands().empty());
	CHECK(s.guest.Carried(s.guest.Number(Gun(GUN))) == 1);
	CHECK(s.guest.storage.Stats().usedUp == 1);
	CHECK(s.All(Gun(GUN)) == 1);
	CHECK(s.All(Legendary()) == 1);
}

TEST("gear in play: a refused put and a refused take of a kind that both wait come to nothing")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Legendary()), 1 } };
	s.guest.carried = { { s.guest.Number(Legendary()), 1 } };
	s.Start();
	s.Open();
	BothTake(s, Legendary());
	s.guest.playerHere = false;
	s.Settle();
	REQUIRE(s.guest.storage.Hands().size() == 1u);
	CHECK(s.guest.storage.Hands().begin()->second == -1);
	OwnerOnly(s);
	s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
	s.Settle();
	CHECK(s.guest.storage.Hands().empty());
	CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 1);
	CHECK(s.All(Legendary()) == 2);
}

// ---- somebody else takes a gun ------------------------------------------------------------------------------------------

namespace
{
	constexpr std::uint32_t RAIDER = 0x0004'0001;
	constexpr std::uint32_t COMPANION = 0x0004'0002;

	// A named gun of the friend's in the host's chest, with a plain one of the host's of the same base.
	struct Theirs : Both
	{
		Theirs()
		{
			host.npcs.insert(RAIDER);
			host.companions[COMPANION] = 0;
			host.holders[CHEST] = { { host.Number(Gun(1)), 1 } };
			guest.carried = { { guest.Number(Legendary()), 1 } };
			Start();
			Open();
			guest.Put(f, CHEST, guest.Number(Legendary()), 1);
			Settle();
			Close();
			REQUIRE(In(host, Legendary()) == 1);
			REQUIRE(host.wire.Find(host.Number(Legendary()))->base == host.wire.Find(host.Number(Gun(1)))->base);
		}

		void NpcTakes(const GearEntry& a_gun, std::uint32_t a_who = RAIDER, bool a_frame = true) { host.NpcTakes(f, a_who, CHEST, host.Number(a_gun), 1, a_frame); }

		void Later()
		{
			Settle();
			f.Advance(std::chrono::seconds{ 2 });
			(void)host.Wait(f, std::chrono::seconds{ 3 });
			Settle();
		}

		// The friend takes out what is there of a class, and has it.
		std::int64_t FriendGets(const GearEntry& a_gun)
		{
			Open();
			guest.Take(f, CHEST, guest.Number(a_gun), 1);
			Settle();
			Close();
			return guest.Carried(guest.Number(a_gun));
		}
	};
}

TEST("gear in play: a friend's named gun an NPC takes is put back as it was, told before the container is listed again")
{
	Theirs s;
	s.host.sent.clear();
	s.NpcTakes(Legendary());
	s.Later();
	CHECK(s.host.npcKnown == 1);
	CHECK(s.host.npcUnknown == 0);
	const auto told = std::ranges::find(s.host.sent, MT::kReportOthersTook);
	const auto listed = std::ranges::find(s.host.sent, MT::kReportStorage);
	REQUIRE(told != s.host.sent.end());
	REQUIRE(listed != s.host.sent.end());
	CHECK(told < listed);
	CHECK(Both::In(s.host, Legendary()) == 1);
	CHECK(Both::In(s.host, Gun(1)) == 1);
	CHECK(s.FriendGets(Legendary()) == 1);
}

TEST("gear in play: an NPC's take as the container is due to be listed is told before that listing too")
{
	Theirs s;
	s.host.sent.clear();
	s.host.storage.State().Unlist(CHEST);
	s.NpcTakes(Legendary(), RAIDER, false);
	s.host.Frame(s.f);
	const auto told = std::ranges::find(s.host.sent, MT::kReportOthersTook);
	REQUIRE(told != s.host.sent.end());
	CHECK(std::ranges::find(s.host.sent, MT::kReportStorage) > told);
	s.Later();
	CHECK(s.FriendGets(Legendary()) == 1);
}

TEST("gear in play: an NPC's take while the container is being read is told by its kind, and that reading isn't sent")
{
	Theirs s;
	s.host.sent.clear();
	s.host.storage.State().Unlist(CHEST);
	bool once = false;
	s.host.whileListing = [&](std::uint32_t a_holder) {
		if (a_holder == CHEST && !std::exchange(once, true)) {
			s.NpcTakes(Legendary(), RAIDER, false);
		}
	};
	s.host.Frame(s.f);
	CHECK(once);
	CHECK(!std::ranges::contains(s.host.sent, MT::kReportStorage));
	s.Later();
	CHECK(s.host.npcKnown == 1);
	CHECK(s.FriendGets(Legendary()) == 1);
}

TEST("gear in play: of two alike an NPC takes the host's, and the friend's is there still")
{
	Theirs s;
	s.host.carried[s.host.Number(Legendary())] = 1;
	s.host.Put(s.f, CHEST, s.host.Number(Legendary()), 1);
	s.Settle();
	s.NpcTakes(Legendary());
	s.Later();
	CHECK(s.host.npcKnown == 1);
	CHECK(Both::In(s.host, Legendary()) == 1);
	CHECK(s.FriendGets(Legendary()) == 1);
	CHECK(Both::In(s.host, Legendary()) == 0);
}

TEST("gear in play: an NPC takes the host's plain gun, and nothing is put back for it")
{
	Theirs s;
	s.host.sent.clear();
	s.NpcTakes(Gun(1));
	s.Later();
	CHECK(s.host.npcKnown == 1);
	CHECK(std::ranges::contains(s.host.sent, MT::kReportStorage));  // the session hears of it by what is there
	CHECK(Both::In(s.host, Gun(1)) == 0);
	CHECK(Both::In(s.host, Legendary()) == 1);
	s.Open();
	CHECK(Both::In(s.guest, Gun(1)) == 0);
	CHECK(Both::In(s.guest, Legendary()) == 1);
	s.Close();
}

TEST("gear in play: an NPC's take beside a script's put and take of others that even out isn't put down to the gun that is missing")
{
	Theirs     s;
	const auto legendary = s.host.Number(Legendary());
	const auto plain = s.host.Number(Gun(1));
	const auto base = s.host.wire.Find(plain)->base;
	s.host.sent.clear();
	// The script puts one like the friend's in and takes the plain one out; the NPC takes the friend's. Only the plain one is missing.
	s.host.holders[CHEST][legendary] = 2;
	s.host.holders[CHEST][plain] = 0;
	s.host.unnoted.Moved(CHEST, base, 1, Protocol::PLAYER_REF_ID);
	s.host.unnoted.Moved(CHEST, base, -1, Protocol::PLAYER_REF_ID);
	s.NpcTakes(Legendary());
	CHECK(s.host.npcKnown == 0);
	CHECK(s.host.npcUnknown == 1);
	CHECK(!std::ranges::contains(s.host.sent, MT::kReportOthersTook));
}

TEST("gear in play: of two guns one NPC takes neither is told when one of them can't be, and the container is listed again")
{
	for (const auto who : { RAIDER, COMPANION }) {
		Theirs s;
		s.host.sent.clear();
		s.host.giftsAt.insert(s.host.Number(Legendary()));
		s.NpcTakes(Legendary(), who, false);
		s.NpcTakes(Gun(1), who);
		CHECK(s.host.npcKnown == 0);
		CHECK(s.host.npcUnknown == (who == RAIDER ? 2 : 0));
		CHECK(s.host.unknown == (who == RAIDER ? 0u : 2u));
		CHECK(!std::ranges::contains(s.host.sent, MT::kReportOthersTook));
		CHECK(!std::ranges::contains(s.host.sent, MT::kReportContainer));
		s.host.giftsAt.clear();
		s.Later();
		CHECK(std::ranges::contains(s.host.sent, MT::kReportStorage));
	}
}

TEST("gear in play: which gun an NPC took is known though the host moved another of its base in the same frame")
{
	Theirs s;
	s.host.carried[s.host.Number(Gun(2))] = 1;
	s.host.Put(s.f, CHEST, s.host.Number(Gun(2)), 1, false);
	s.host.Take(s.f, CHEST, s.host.Number(Gun(1)), 1, false);
	s.NpcTakes(Legendary());
	s.Later();
	CHECK(s.host.npcKnown == 1);
	CHECK(s.host.unknown == 0u);
	CHECK(Both::In(s.host, Gun(2)) == 1);
	CHECK(Both::In(s.host, Gun(1)) == 0);
	CHECK(s.FriendGets(Legendary()) == 1);
}

TEST("gear in play: when an NPC and a companion take two guns of a base at once nobody can say who took which, and nothing is paid")
{
	Theirs s;
	s.host.sent.clear();
	s.NpcTakes(Legendary(), RAIDER, false);
	s.NpcTakes(Gun(1), COMPANION);
	s.Later();
	CHECK(s.host.npcKnown == 0);
	CHECK(s.host.npcUnknown == 1);
	CHECK(s.host.unknown == 1u);
	CHECK(!std::ranges::contains(s.host.sent, MT::kReportOthersTook));
	CHECK(std::ranges::contains(s.host.sent, MT::kReportStorage));
	CHECK(Both::In(s.host, Legendary()) == 0);
}

TEST("gear in play: what our companion takes of the pile is our player's take, by its kind")
{
	Theirs s;
	s.host.sent.clear();
	s.NpcTakes(Legendary(), COMPANION);
	s.Later();
	CHECK(std::ranges::contains(s.host.sent, MT::kReportContainer));
	CHECK(!std::ranges::contains(s.host.sent, MT::kReportOthersTook));
	CHECK(s.host.unknown == 0u);
	CHECK(Both::In(s.host, Legendary()) == 0);
	CHECK(s.FriendGets(Legendary()) == 0);
}

TEST("gear in play: a script's move between the container and the host's player is told by its kind")
{
	Theirs s;
	const auto gun = s.host.Number(Gun(1));
	const auto base = s.host.wire.Find(gun)->base;
	s.host.sent.clear();
	s.host.holders[CHEST][gun] = 0;
	s.host.unnoted.Moved(CHEST, base, -1, Protocol::PLAYER_REF_ID);
	s.host.Frame(s.f);
	CHECK(s.host.unknown == 0u);
	s.host.holders[CHEST][s.host.Number(Gun(2))] = 1;
	s.host.unnoted.Moved(CHEST, base, 1, Protocol::PLAYER_REF_ID);
	s.host.Frame(s.f);
	CHECK(s.host.unknown == 0u);
	CHECK(std::ranges::count(s.host.sent, MT::kReportContainer) == 2);
	s.Later();
	CHECK(s.FriendGets(Gun(2)) == 1);
}

TEST("gear in play: a take that could have been a gift's copy, or of which the container can't be read, is counted and not paid")
{
	for (const bool gift : { true, false }) {
		Theirs s;
		s.host.sent.clear();
		if (gift) {
			s.host.giftsAt.insert(s.host.Number(Legendary()));
		} else {
			s.host.unreadable.insert(CHEST);
		}
		s.NpcTakes(Legendary());
		CHECK(s.host.npcUnknown == 1);
		CHECK(s.host.npcKnown == 0);
		CHECK(!std::ranges::contains(s.host.sent, MT::kReportOthersTook));
	}
}

TEST("gear in play: an NPC's take after the host's load and before the first listing is paid")
{
	Theirs s;
	const auto save = s.host.SaveGame(s.f);
	s.host.LoadGame(s.f, save);
	s.NpcTakes(Legendary(), RAIDER, false);
	s.host.Frame(s.f);
	CHECK(s.host.npcKnown == 1);
	s.Later();
	CHECK(s.FriendGets(Legendary()) == 1);
}

TEST("gear in play: a take the last look at the container had already isn't put down to the gun that is left")
{
	Theirs s;
	s.NpcTakes(Legendary(), RAIDER, false);
	s.host.Look(CHEST, true);  // a friend's change was made there before the frame
	s.host.Frame(s.f);
	CHECK(s.host.npcUnknown == 1);
	CHECK(s.host.npcKnown == 0);
	s.host.Look(CHEST, false);
	s.host.unnoted.Lost(CHEST);  // more moved than was kept of
	s.NpcTakes(Gun(1));
	CHECK(s.host.npcKnown == 0);
}

// ---- saves --------------------------------------------------------------------------------------------------------------

namespace
{
	// The game is closed, started again and loads a_save, then joins: its numbers are others now.
	void NewRun(Both& a_s, Game& a_game, const Game::Save& a_save, const std::string& a_name)
	{
		const auto before = a_game.Number(Legendary());
		a_game.Disconnect(a_s.f);
		a_game.wire = {};
		for (std::uint32_t i = 200; i < 230; ++i) {
			(void)a_game.Number(Gun(i));
		}
		a_game.Restart(a_save);
		REQUIRE(a_game.Number(Legendary()) != before);
		a_s.f.Advance(std::chrono::seconds{ 2 });
		a_game.Join(a_s.f, a_name);
		a_s.Settle();
	}
}

TEST("gear in play: what waits for the host's container is in the save by its kind, and goes in once in a new run of the game")
{
	for (const bool apart : { true, false }) {
		Both s;
		s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 2 } };
		s.guest.carried = { { s.guest.Number(Legendary()), 1 } };
		s.Start();
		s.Open();
		if (apart) {
			s.host.unmade.insert(s.host.Number(Legendary()));
			s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
		} else {
			s.host.stuck = 100;
			s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
		}
		s.Settle();
		s.Close();
		REQUIRE(s.host.loot.Waiting().size() == 1u);
		const auto save = s.host.SaveGame(s.f);
		CHECK(save.waiting.empty());
		CHECK(!save.gear.empty());
		s.host.unmade.clear();
		s.host.stuck = 0;
		NewRun(s, s.host, save, "Host");
		(void)s.host.loot.Retry(CHEST, s.host);
		s.Settle();
		CHECK(s.host.loot.Waiting().empty());
		CHECK(s.All(Gun(GUN)) == 2);
		CHECK(s.All(Legendary()) == 1);
		CHECK(Both::In(s.host, Legendary()) == (apart ? 1 : 0));
		CHECK(Both::In(s.host, Gun(GUN)) == (apart ? 2 : 1));
	}
}

TEST("gear in play: a friend's own guns in the pile are counted by their kind after a new run of their game, and come back once")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.guest.holders[CHEST] = { { s.guest.Number(Gun(GUN)), 1 }, { s.guest.Number(Legendary()), 1 } };
	s.Start();
	s.Open();
	s.Close();
	REQUIRE(Both::In(s.host, Legendary()) == 1);
	const auto save = s.guest.SaveGame(s.f);
	CHECK(!save.gear.empty());
	CHECK(save.pile.balances.empty());
	NewRun(s, s.guest, save, "Friend");
	s.Open();
	CHECK(Both::In(s.guest, Gun(GUN)) == 2);
	CHECK(Both::In(s.guest, Legendary()) == 1);
	s.Close();
	CHECK(s.All(Gun(GUN)) == 2);
	CHECK(s.All(Legendary()) == 1);
	CHECK(!s.guest.storage.Leave());
	// The host's game says how far it is every so often, and the server on a tick of its own.
	using Leaving = StorageView::Client::Leaving;
	for (int more = 0; more < 100 && s.guest.storage.Left() == Leaving::kWaiting; ++more) {
		std::this_thread::sleep_for(std::chrono::milliseconds{ 2 });
		s.host.now += StorageView::Client::TELL_DONE_EVERY;
		s.Settle();
	}
	CHECK(s.guest.storage.Left() == Leaving::kHandedOut);
	CHECK(Both::In(s.guest, Legendary()) == 1);
	CHECK(Both::In(s.host, Legendary()) == 0);
	CHECK(s.All(Gun(GUN)) == 2);
	CHECK(s.All(Legendary()) == 1);
}

TEST("gear in play: what a refused move owes a friend is in their save, and is theirs in a new run without a session")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.guest.carried = { { s.guest.Number(Legendary()), 1 } };
	s.Start();
	s.Open();
	OwnerOnly(s);
	s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
	s.guest.playerHere = false;
	s.Settle();
	REQUIRE(s.guest.storage.Hands().size() == 1u);
	const auto save = s.guest.SaveGame(s.f);
	s.guest.Disconnect(s.f);
	s.guest.wire = {};
	(void)s.guest.Number(Gun(200));
	s.guest.Restart(save);
	REQUIRE(s.guest.storage.Hands().size() == 1u);
	s.guest.playerHere = true;
	(void)s.guest.Wait(s.f, std::chrono::seconds{ 3 });
	CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 1);
	CHECK(s.All(Legendary()) == 1);
}

TEST("gear in play: a take of a friend's with no answer yet is settled by its kind after a new run of their game")
{
	Both s;
	s.host.holders[CHEST] = { { s.host.Number(Legendary()), 1 }, { AMMO, 10 } };
	s.Start();
	s.Open();
	s.guest.Take(s.f, CHEST, AMMO, 1, false);
	s.guest.Take(s.f, CHEST, s.guest.Number(Legendary()), 1);
	const auto save = s.guest.SaveGame(s.f);  // before the server's answer is read
	CHECK(save.unanswered.size() == 1u);
	NewRun(s, s.guest, save, "Friend");
	s.Settle();
	CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 1);
	CHECK(s.guest.Carried(AMMO) == 1);
	CHECK(s.host.In(CHEST, AMMO) == 9);
	CHECK(s.All(Legendary()) == 1);
	CHECK(s.guest.storage.State().Unanswered().empty());
}

// ---- off ----------------------------------------------------------------------------------------------------------------

namespace
{
	// An afternoon at a shared chest with weapons and armor off: views, a stash in the pile, moves of both, a save and a load. a_guns: there
	// are weapons too, as any game has them (by base; nothing numbers them). What was on the wire.
	std::array<LootTest::Packets, 2> Afternoon(bool a_guns, std::vector<std::uint8_t>* a_record)
	{
		constexpr std::uint32_t RIFLE = 0x0000'4822;
		Both                    s{ GearTest::Options(false) };
		s.host.gear = s.guest.gear = false;
		std::array<LootTest::Packets, 2> wire;
		s.host.onWire = &wire[0];
		s.guest.onWire = &wire[1];
		for (auto* game : { &s.host, &s.guest }) {
			game->items[RIFLE] = { .kind = LootScope::Item::kWeapon };
		}
		s.host.holders[CHEST] = { { AMMO, 40 } };
		s.guest.holders[CHEST] = { { AMMO, 5 } };
		s.guest.carried = { { AMMO, 10 } };
		if (a_guns) {
			s.host.holders[CHEST][RIFLE] = 3;
			s.guest.holders[CHEST][RIFLE] = 1;
			s.guest.carried[RIFLE] = 2;
			s.host.carried[RIFLE] = 1;
		}
		const auto guns = [&](Game& a_game, std::int64_t a_count) {
			if (a_guns) {
				a_count > 0 ? a_game.Put(s.f, CHEST, RIFLE, a_count) : a_game.Take(s.f, CHEST, RIFLE, -a_count);
			}
		};
		s.Start();
		s.Open();
		guns(s.guest, 1);
		s.guest.Take(s.f, CHEST, AMMO, 7);
		guns(s.host, -1);
		s.host.Take(s.f, CHEST, AMMO, 3);
		s.Settle();
		guns(s.guest, -1);
		s.guest.Put(s.f, CHEST, AMMO, 2);
		s.Settle();
		s.Close();
		const auto save = s.guest.SaveGame(s.f);
		if (a_record) {
			*a_record = save.gear;
		}
		s.guest.LoadGame(s.f, save);
		s.Settle();
		s.Open();
		s.guest.Take(s.f, CHEST, AMMO, 1);
		guns(s.host, 1);
		s.Settle();
		s.Close();
		CHECK(s.host.wire.Size() == 0u);
		CHECK(s.guest.wire.Size() == 1u);  // (the one Both names)
		CHECK(s.guest.gearSent == 0u);
		CHECK(s.host.gearSent == 0u);
		s.host.onWire = s.guest.onWire = nullptr;
		// (Each session has a number of its own.)
		std::array<std::uint8_t, sizeof(s.host.sessionId)> session{};
		std::memcpy(session.data(), &s.host.sessionId, session.size());
		for (auto& packets : wire) {
			for (auto& packet : packets) {
				if (const auto at = std::ranges::search(packet, session); !at.empty()) {
					std::ranges::fill(at, std::uint8_t{ 0 });
				}
			}
		}
		return wire;
	}
}

TEST("gear in play: with it off the guns there are change not a byte on the wire, and none of its messages is ever sent")
{
	std::vector<std::uint8_t> record;
	const auto                with = Afternoon(true, &record);
	const auto                without = Afternoon(false, nullptr);
	CHECK(record.empty());
	for (std::size_t side = 0; side < 2; ++side) {
		std::map<std::uint16_t, int> kinds;
		for (const auto& packet : with[side]) {
			const auto type = Protocol::PeekType(packet);
			REQUIRE(type);
			++kinds[static_cast<std::uint16_t>(*type)];
		}
		for (const auto type : { MT::kNameGear, MT::kGearTable, MT::kSetStorageAccess, MT::kReportOthersTook }) {
			CHECK(!kinds.contains(static_cast<std::uint16_t>(type)));
		}
		CHECK(with[side].size() > 20u);
		CHECK(with[side] == without[side]);
	}
}

// ---- the host's switch --------------------------------------------------------------------------------------------------

namespace
{
	// An evening on the session's file with the host's switch (bSharedStorageGear) on or off, from the saves of the one before.
	struct Evening
	{
		Both s;

		Evening(const TempSessionFile& a_file, bool a_on) :
			s([&] {
				auto options = GearTest::Options(a_on);
				options.sessionFile = a_file.path.string();
				return options;
			}())
		{}

		void From(const std::pair<Game::Save, Game::Save>& a_saves)
		{
			s.host.Restart(a_saves.first);
			s.guest.Restart(a_saves.second);
		}

		std::pair<Game::Save, Game::Save> Saves() { return { s.host.SaveGame(s.f), s.guest.SaveGame(s.f) }; }

		// Shares go out on ticks of the server's own, once the host's game has said how far it is.
		void WaitFor(const std::function<bool()>& a_done)
		{
			for (int more = 0; more < 150 && !a_done(); ++more) {
				std::this_thread::sleep_for(std::chrono::milliseconds{ 2 });
				s.host.now += StorageView::Client::TELL_DONE_EVERY;
				s.host.Frame(s.f);
				s.guest.Frame(s.f);
				s.Settle();
			}
		}
	};

	// The host's menu: the switch turned as the session runs.
	void Switch(Both& a_s, bool a_on)
	{
		auto rules = a_s.host.rules;
		rules.storageGear = a_on;
		a_s.f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ .action = Protocol::HostAction::kSetRules, .rules = { .rules = rules } }));
		a_s.Settle();
	}
}

TEST("gear switch: which half a game turns on, as the rules say")
{
	using StorageGate::GearHalf;
	Protocol::SessionRules rules;
	rules.sharedStorage = true;
	CHECK((GearHalf::Of(rules, true) == GearHalf{ false, false }));
	rules.storageGear = true;
	CHECK((GearHalf::Of(rules, true) == GearHalf{ true, true }));
	CHECK((GearHalf::Of(rules, false) == GearHalf{ true, true }));
	rules.sharedStorage = false;  // under shared storage: nothing without it
	CHECK((GearHalf::Of(rules, true) == GearHalf{ false, false }));
	rules.sharedStorage = true;
	rules.storageGear = false;
	rules.gearKept = true;  // off in a session that has some: the host's game goes on counting
	CHECK((GearHalf::Of(rules, true) == GearHalf{ true, false }));
	CHECK((GearHalf::Of(rules, false) == GearHalf{ false, false }));
}

TEST("gear switch: the first evening of an older session with it on takes in the guns of both, and none is lost or doubled")
{
	for (const bool older : { false, true }) {  // older: the host's save is from before the evening's moves
		TempSessionFile                   file;
		std::pair<Game::Save, Game::Save> saves;
		{
			Evening e{ file, false };
			auto&   s = e.s;
			s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(GUN)), 2 } };
			s.guest.holders[CHEST] = { { AMMO, 5 }, { s.guest.Number(Legendary()), 1 } };
			s.guest.carried = { { s.guest.Number(Gun(GUN)), 1 } };
			s.Start();
			auto early = s.host.SaveGame(s.f);
			s.Open();
			CHECK(Both::In(s.guest, Gun(GUN)) == 0);
			s.guest.Take(s.f, CHEST, AMMO, 7);
			s.Settle();
			s.Close();
			saves = e.Saves();
			CHECK(saves.second.gear.empty());
			if (older) {
				saves.first = std::move(early);
			}
		}
		Evening e{ file, true };
		auto&   s = e.s;
		e.From(saves);
		s.Start();
		s.Open();
		CHECK(Both::In(s.guest, Gun(GUN)) == 2);
		CHECK(Both::In(s.host, Legendary()) == 1);
		s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
		s.Settle();
		s.Close();
		CHECK(Both::In(s.host, Gun(GUN)) == 1);
		CHECK(s.All(Gun(GUN)) == 3);
		CHECK(s.All(Legendary()) == 1);
		CHECK(s.guest.Carried(AMMO) == 7);
		CHECK(s.host.In(CHEST, AMMO) == 38);
	}
}

TEST("gear switch: turned on as the session runs a friend's open view closes, and the next one has the guns")
{
	Both s{ GearTest::Options(false) };
	s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(GUN)), 2 } };
	s.guest.holders[CHEST] = { { s.guest.Number(Legendary()), 1 } };
	s.Start();
	s.Open();
	REQUIRE(s.guest.menu);
	CHECK(!s.guest.gear);
	s.host.OpenMenu(s.f, CHEST);
	Switch(s, true);
	CHECK(s.host.rules.storageGear);
	CHECK(!s.host.gear);  // a menu is open on what was read without them: it waits
	s.host.CloseMenu(s.f);
	s.host.Frame(s.f);
	CHECK(s.host.gear);
	s.Settle();
	CHECK(!s.guest.storage.State().Viewing());
	s.Close();
	s.guest.Frame(s.f);
	CHECK(s.guest.gear);
	s.Settle();
	s.Open();
	CHECK(Both::In(s.guest, Gun(GUN)) == 2);
	CHECK(Both::In(s.host, Legendary()) == 1);
	s.Close();
	CHECK(s.All(Gun(GUN)) == 2);
	CHECK(s.All(Legendary()) == 1);

	// Off changes nothing while it runs.
	Switch(s, false);
	s.Settle();
	CHECK(s.host.gear);
	CHECK(s.guest.gear);
	CHECK(s.host.rules.storageGear);
	s.Open();
	CHECK(Both::In(s.guest, Gun(GUN)) == 2);
	s.Close();
	CHECK(s.All(Legendary()) == 1);
}

TEST("gear switch: hosted again with it off each friend has their guns back, the host's stay and aren't shown, and on again all is as before")
{
	for (const bool opens : { false, true }) {  // opens: the friend looks into the container before theirs has come back
		TempSessionFile                   file;
		std::pair<Game::Save, Game::Save> saves;
		{
			Evening e{ file, true };
			auto&   s = e.s;
			s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(GUN)), 2 } };
			s.guest.holders[CHEST] = { { AMMO, 5 }, { s.guest.Number(Legendary()), 1 } };
			s.guest.carried = { { s.guest.Number(Gun(GUN)), 1 } };
			s.Start();
			s.Open();
			s.guest.Put(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
			s.Settle();
			s.Close();
			REQUIRE(Both::In(s.host, Legendary()) == 1);
			REQUIRE(Both::In(s.host, Gun(GUN)) == 3);
			saves = e.Saves();
		}
		{
			Evening e{ file, false };
			auto&   s = e.s;
			e.From(saves);
			s.Start();
			CHECK(s.host.gear);
			CHECK(!s.guest.gear);
			if (opens) {
				s.Open();
				CHECK(s.guest.In(CHEST, AMMO) == 45);
				CHECK(Both::In(s.guest, Gun(GUN)) == 0);
			}
			e.WaitFor([&] { return Both::In(s.host, Legendary()) == 0 && Both::In(s.host, Gun(GUN)) == 2; });
			if (opens) {
				s.Close();
			}
			e.WaitFor([&] { return Both::In(s.guest, Legendary()) == 1 && Both::In(s.guest, Gun(GUN)) == 1; });
			CHECK(Both::In(s.host, Legendary()) == 0);
			CHECK(Both::In(s.guest, Legendary()) == 1);
			CHECK(Both::In(s.host, Gun(GUN)) == 2);
			CHECK(Both::In(s.guest, Gun(GUN)) == 1);
			CHECK(s.host.In(CHEST, AMMO) == 45);  // the rest goes on being shared
			CHECK(s.All(Gun(GUN)) == 3);
			CHECK(s.All(Legendary()) == 1);
			// A gun of theirs put in there isn't the pile's.
			s.Open();
			s.guest.Take(s.f, CHEST, s.guest.Number(Legendary()), 1);
			s.Settle();
			s.Close();
			CHECK(s.All(Legendary()) == 1);
			saves = e.Saves();
		}
		Evening e{ file, true };
		auto&   s = e.s;
		e.From(saves);
		s.Start();
		s.Open();
		s.Close();
		CHECK(Both::In(s.host, Gun(GUN)) == 3);
		CHECK(s.All(Gun(GUN)) == 3);
		CHECK(s.All(Legendary()) == 1);
	}
}

// The host's half goes on telling its player's moves there, but for one that is a gift: at a settlement's workbench none is, elsewhere
// with the host's bContainerGifts off (Gifts::GiftPlace).
TEST("gear switch: hosted again with it off, a gun the host puts in isn't shown in a friend's open view, at a workbench as in a chest: there is one")
{
	for (const bool bench : { false, true }) {
		TempSessionFile                   file;
		std::pair<Game::Save, Game::Save> saves;
		const auto                        places = [&](Both& a_s) {
			for (auto* game : { &a_s.host, &a_s.guest }) {
				game->holderFacts[CHEST].workshop = bench;
			}
		};
		{
			Evening e{ file, true };
			auto&   s = e.s;
			places(s);
			s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(GUN)), 1 } };
			s.host.carried = { { s.host.Number(Gun(GUN)), 1 }, { s.host.Number(Legendary()), 1 } };
			s.Start();
			s.Open();
			REQUIRE(Both::In(s.guest, Gun(GUN)) == 1);
			s.Close();
			saves = e.Saves();
		}
		Evening e{ file, false };
		auto&   s = e.s;
		places(s);
		e.From(saves);
		s.Start();
		REQUIRE(s.host.gear);
		REQUIRE(!s.guest.gear);
		s.Open();
		REQUIRE(s.guest.In(CHEST, AMMO) == 40);
		for (const auto& gun : { Gun(GUN), Legendary() }) {  // one the session has a number for, and one it is named now
			s.host.Put(s.f, CHEST, s.host.Number(gun), 1);
			s.Settle();
			CHECK(Both::In(s.guest, gun) == 0);
			s.guest.Take(s.f, CHEST, s.guest.Number(gun), 1);
			s.Settle();
			CHECK(s.guest.Carried(s.guest.Number(gun)) == 0);
		}
		// The change is done all the same: what comes after it arrives, and a gun taken out again is none too few.
		s.host.carried[AMMO] = 5;
		s.host.Put(s.f, CHEST, AMMO, 5);
		s.host.Take(s.f, CHEST, s.host.Number(Gun(GUN)), 1);
		s.Settle();
		CHECK(s.guest.In(CHEST, AMMO) == 45);
		CHECK(Both::In(s.guest, Gun(GUN)) == 0);
		s.Close();
		CHECK(Both::In(s.host, Gun(GUN)) == 1);
		CHECK(Both::In(s.host, Legendary()) == 1);
		CHECK(s.All(Gun(GUN)) == 2);
		CHECK(s.All(Legendary()) == 1);
	}
}

// ---- a featured weapon or armor (the FeaturedItem keyword) -----------------------------------------------------------------

namespace
{
	// Every gun of these tests has the keyword. a_before: as the games judged one before, each player's own in the host's container too.
	void Featured(Both& a_s, bool a_before = false)
	{
		for (auto* game : { &a_s.host, &a_s.guest }) {
			game->items[Gun(GUN).base] = { .kind = a_before ? LootScope::Item::kBook : LootScope::Item::kWeapon, .featured = true };
		}
	}

	// The friend leaves, and has their share back first.
	void Leaves(Both& a_s)
	{
		using Leaving = StorageView::Client::Leaving;
		CHECK(!a_s.guest.storage.Leave());
		for (int more = 0; more < 100 && a_s.guest.storage.Left() == Leaving::kWaiting; ++more) {
			std::this_thread::sleep_for(std::chrono::milliseconds{ 2 });
			a_s.host.now += StorageView::Client::TELL_DONE_EVERY;
			a_s.Settle();
		}
		CHECK(a_s.guest.storage.Left() == Leaving::kHandedOut);
	}
}

TEST("featured gear: in shared storage it is shared like any other: seen, taken and put back, there is one")
{
	Both s;
	Featured(s);
	s.host.carried = { { s.host.Number(Legendary()), 1 } };
	s.Start();
	s.host.Put(s.f, CHEST, s.host.Number(Legendary()), 1);
	s.Settle();
	for (int round = 0; round < 2; ++round) {
		s.Open();
		CHECK(Both::In(s.guest, Legendary()) == 1);
		CHECK(s.All(Legendary()) == 1);
		s.guest.Take(s.f, CHEST, s.guest.Number(Legendary()), 1);
		s.Settle();
		CHECK(s.guest.Carried(s.guest.Number(Legendary())) == 1);
		CHECK(Both::In(s.host, Legendary()) == 0);
		s.Close();
		CHECK(s.All(Legendary()) == 1);
		s.Open();
		CHECK(Both::In(s.guest, Legendary()) == 0);
		s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
		s.Settle();
		CHECK(Both::In(s.host, Legendary()) == 1);
		s.Close();
		CHECK(s.All(Legendary()) == 1);
	}
}

TEST("featured gear: a friend's own one goes into shared storage like any other, and is theirs again as they leave")
{
	Both s;
	Featured(s);
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.guest.holders[CHEST] = { { s.guest.Number(Legendary()), 1 } };
	s.Start();
	s.Open();
	CHECK(Both::In(s.guest, Gun(GUN)) == 1);
	CHECK(Both::In(s.host, Legendary()) == 1);
	s.Close();
	CHECK(s.All(Legendary()) == 1);
	Leaves(s);
	CHECK(Both::In(s.guest, Legendary()) == 1);
	CHECK(Both::In(s.host, Legendary()) == 0);
	CHECK(Both::In(s.host, Gun(GUN)) == 1);
	CHECK(s.All(Legendary()) == 1);
	CHECK(s.All(Gun(GUN)) == 1);
}

TEST("featured gear: one that waited for the host's container in an older save goes in once, and is its owner's again as they leave")
{
	for (const bool loads : { false, true }) {  // loads: the host goes on from a save from before the friend's came
		TempSessionFile                   file;
		std::pair<Game::Save, Game::Save> saves;
		{
			Evening e{ file, true };
			auto&   s = e.s;
			Featured(s, true);
			s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(GUN)), 1 } };
			s.guest.holders[CHEST] = { { s.guest.Number(Legendary()), 1 } };
			s.Start();
			auto early = s.host.SaveGame(s.f);
			s.Open();
			s.Close();
			REQUIRE(Both::In(s.host, Legendary()) == 0);
			REQUIRE(s.host.loot.Waiting().size() == 1u);
			saves = e.Saves();
			if (loads) {
				saves.first = std::move(early);
			}
		}
		Evening e{ file, true };
		auto&   s = e.s;
		Featured(s);
		e.From(saves);
		s.Start();
		(void)s.host.loot.Retry(CHEST, s.host);
		s.Settle();
		CHECK(s.host.loot.Waiting().empty());
		CHECK(Both::In(s.host, Legendary()) == 1);
		s.Open();
		CHECK(Both::In(s.guest, Legendary()) == 1);
		CHECK(Both::In(s.guest, Gun(GUN)) == 1);
		s.Close();
		CHECK(s.All(Legendary()) == 1);
		CHECK(s.All(Gun(GUN)) == 1);
		Leaves(s);
		CHECK(Both::In(s.guest, Legendary()) == 1);
		CHECK(s.All(Legendary()) == 1);
		CHECK(s.All(Gun(GUN)) == 1);
	}
}

TEST("featured gear: the host loads a save from before a friend's put or take, and there is one of each")
{
	Both s;
	Featured(s);
	s.host.holders[CHEST] = { { s.host.Number(Gun(GUN)), 1 } };
	s.guest.carried = { { s.guest.Number(Legendary()), 1 } };
	s.Start();
	s.Open();
	s.Close();
	const auto early = s.host.SaveGame(s.f);
	s.Open();
	s.guest.Put(s.f, CHEST, s.guest.Number(Legendary()), 1);
	s.guest.Take(s.f, CHEST, s.guest.Number(Gun(GUN)), 1);
	s.Settle();
	s.Close();
	CHECK(s.All(Legendary()) == 1);
	CHECK(s.All(Gun(GUN)) == 1);
	NewRun(s, s.host, early, "Host");
	(void)s.host.loot.Retry(CHEST, s.host);
	s.Settle();
	CHECK(Both::In(s.host, Legendary()) == 1);
	CHECK(Both::In(s.host, Gun(GUN)) == 0);
	CHECK(s.All(Legendary()) == 1);
	CHECK(s.All(Gun(GUN)) == 1);
	s.Open();
	CHECK(Both::In(s.guest, Legendary()) == 1);
	CHECK(Both::In(s.guest, Gun(GUN)) == 0);
	s.Close();
}

TEST("featured gear: hosted again with the sharing of weapons and armor off, each player has their own again, one that waited in an older save too")
{
	for (const bool waited : { false, true }) {
		TempSessionFile                   file;
		std::pair<Game::Save, Game::Save> saves;
		{
			Evening e{ file, true };
			auto&   s = e.s;
			Featured(s, waited);
			s.host.holders[CHEST] = { { AMMO, 40 }, { s.host.Number(Gun(GUN)), 2 } };
			s.guest.holders[CHEST] = { { AMMO, 5 }, { s.guest.Number(Legendary()), 1 } };
			s.Start();
			s.Open();
			s.Close();
			CHECK(Both::In(s.host, Legendary()) == (waited ? 0 : 1));
			saves = e.Saves();
		}
		Evening e{ file, false };
		auto&   s = e.s;
		Featured(s);
		e.From(saves);
		s.Start();
		e.WaitFor([&] { return Both::In(s.guest, Legendary()) == 1 && Both::In(s.host, Legendary()) == 0; });
		CHECK(Both::In(s.guest, Legendary()) == 1);
		CHECK(Both::In(s.host, Legendary()) == 0);
		CHECK(Both::In(s.host, Gun(GUN)) == 2);
		CHECK(Both::In(s.guest, Gun(GUN)) == 0);
		CHECK(s.host.In(CHEST, AMMO) == 45);
		CHECK(s.All(Legendary()) == 1);
		CHECK(s.All(Gun(GUN)) == 2);
	}
}
