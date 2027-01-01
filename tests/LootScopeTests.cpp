// Which loot is the session's and which stays in each player's game (LootScope), the rule alone.

#include "Test.h"

#include "game/HostRules.h"
#include "game/LootScope.h"
#include "game/LootSync.h"

#include <algorithm>
#include <array>
#include <vector>

using namespace LootScope;

namespace
{
	constexpr std::array BOTH{ Direction::kTake, Direction::kPut };

	constexpr HolderFacts CHEST{ .kind = Holder::kContainer };
	constexpr HolderFacts CORPSE{ .kind = Holder::kActor, .alive = false };
	constexpr HolderFacts LIVING{ .kind = Holder::kActor, .alive = true };
	constexpr HolderFacts KILL_ON_ITS_WAY{ .kind = Holder::kActor, .alive = true, .knownDead = true };
	constexpr HolderFacts WORKBENCH{ .kind = Holder::kContainer, .workshop = true };
	constexpr HolderFacts FRAME{ .kind = Holder::kFurniture };
	constexpr HolderFacts VENDOR_CHEST{ .kind = Holder::kContainer, .vendorChest = true };

	constexpr ItemFacts AMMO{ .kind = Item::kAmmo };
	constexpr ItemFacts JUNK{ .kind = Item::kMisc };
	constexpr ItemFacts STIMPAK{ .kind = Item::kAid };

	bool Every(const HolderFacts& a_holder, const ItemFacts& a_item, Scope a_scope)
	{
		bool all = true;
		for (const auto direction : BOTH) {
			all = all && Of(a_holder, a_item, direction) == a_scope;
		}
		return all;
	}
}

TEST("loot scope: ammo, chems, food and junk in a chest or on a corpse are everyone's, both ways")
{
	for (const auto& holder : { CHEST, CORPSE }) {
		CHECK(Every(holder, AMMO, Scope::kShared));
		CHECK(Every(holder, STIMPAK, Scope::kShared));
		CHECK(Every(holder, JUNK, Scope::kShared));
		CHECK(Every(holder, ItemFacts{ .kind = Item::kComponent }, Scope::kShared));
		CHECK(Every(holder, ItemFacts{ .kind = Item::kIngredient }, Scope::kShared));
	}
}

TEST("loot scope: keys, holotapes, paper notes, bobbleheads and magazines are each player's own")
{
	for (const auto& holder : { CHEST, CORPSE }) {
		CHECK(Every(holder, ItemFacts{ .kind = Item::kKey }, Scope::kPersonal));
		CHECK(Every(holder, ItemFacts{ .kind = Item::kNote }, Scope::kPersonal));
		CHECK(Every(holder, ItemFacts{ .kind = Item::kBook }, Scope::kPersonal));  // a paper note, no keyword needed
		CHECK(Every(holder, ItemFacts{ .kind = Item::kMisc, .featured = true }, Scope::kPersonal));
	}
}

TEST("loot scope: a stack a quest holds stays when taken, but putting the same item in is shared")
{
	const ItemFacts questStack{ .kind = Item::kMisc, .questAlias = true };
	CHECK(Of(CHEST, questStack, Direction::kTake) == Scope::kPersonal);
	CHECK(Of(CHEST, questStack, Direction::kPut) == Scope::kShared);
}

TEST("loot scope: weapons and armor never travel, modded, legendary or plain")
{
	// Only the base form crosses: a friend would get a plain copy, or lose their legendary to a take.
	for (const auto& holder : { CHEST, CORPSE }) {
		CHECK(Every(holder, ItemFacts{ .kind = Item::kWeapon }, Scope::kWeaponArmor));
		CHECK(Every(holder, ItemFacts{ .kind = Item::kArmor }, Scope::kWeaponArmor));
	}
}

TEST("loot scope: a featured weapon or armor in shared storage is shared like any other")
{
	for (const auto kind : { Item::kWeapon, Item::kArmor }) {
		CHECK(Every(CHEST, ItemFacts{ .kind = kind, .featured = true, .numbered = true }, Scope::kShared));
		// Anywhere else, where it has no number, each player finds their own.
		CHECK(Every(CHEST, ItemFacts{ .kind = kind, .featured = true }, Scope::kPersonal));
		CHECK(OfPickup(ItemFacts{ .kind = kind, .featured = true }) == Scope::kPersonal);
	}
}

TEST("loot scope: a workbench, a power armor frame and a vendor's chest are each player's, whatever the item")
{
	for (const auto& item : { AMMO, JUNK, ItemFacts{ .kind = Item::kWeapon }, ItemFacts{ .kind = Item::kKey } }) {
		CHECK(Every(WORKBENCH, item, Scope::kPerPlayer));
		CHECK(Every(FRAME, item, Scope::kPerPlayer));
		CHECK(Every(VENDOR_CHEST, item, Scope::kVendor));
	}
}

TEST("loot scope: where a holder's rule and an item's meet, the holder's wins")
{
	// A vendor's chest is a trade whatever it holds: a weapon in it is the vendor's stock, not a weapon
	// left out of the session, and a quest item put in is sold.
	CHECK(Every(VENDOR_CHEST, ItemFacts{ .kind = Item::kWeapon }, Scope::kVendor));
	CHECK(Of(VENDOR_CHEST, ItemFacts{ .kind = Item::kMisc, .questAlias = true }, Direction::kPut) == Scope::kVendor);
	// A settlement's workbench is each player's, quest stack or bobblehead.
	CHECK(Of(WORKBENCH, ItemFacts{ .kind = Item::kMisc, .questAlias = true }, Direction::kTake) == Scope::kPerPlayer);
	CHECK(Every(WORKBENCH, ItemFacts{ .kind = Item::kMisc, .featured = true }, Scope::kPerPlayer));
	CHECK(Every(FRAME, ItemFacts{ .kind = Item::kKey }, Scope::kPerPlayer));
	// On a living NPC what is personal stays personal (it never waits for the NPC to die): a key a
	// friend pickpocketed is still in our NPC's pocket for us.
	CHECK(Every(LIVING, ItemFacts{ .kind = Item::kKey }, Scope::kPersonal));
	CHECK(Of(LIVING, ItemFacts{ .kind = Item::kAid, .questAlias = true }, Direction::kTake) == Scope::kPersonal);
	// A corpse whose kill hasn't reached us holds what it held: a quest item on it is still personal.
	CHECK(Of(KILL_ON_ITS_WAY, ItemFacts{ .kind = Item::kMisc, .questAlias = true }, Direction::kTake) == Scope::kPersonal);
}

TEST("loot scope: a living NPC's inventory waits until it is dead: pickpocketing, a companion's trade, or a kill still on its way")
{
	CHECK(Every(LIVING, AMMO, Scope::kNotYetDead));
	CHECK(Every(LIVING, STIMPAK, Scope::kNotYetDead));
	// The session says it died; our game hasn't killed it yet: its loot is the corpse's.
	CHECK(Every(KILL_ON_ITS_WAY, AMMO, Scope::kShared));
	// What is never shared stays so on a living NPC too.
	CHECK(Every(LIVING, ItemFacts{ .kind = Item::kWeapon }, Scope::kWeaponArmor));
	CHECK(Every(LIVING, ItemFacts{ .kind = Item::kKey }, Scope::kPersonal));
}

TEST("loot scope: the player, a friend's stand-in, anything made at runtime and things that aren't items are left alone")
{
	for (const auto kind : { Holder::kPlayer, Holder::kRuntime, Holder::kOther }) {
		CHECK(Every(HolderFacts{ .kind = kind }, AMMO, Scope::kUnsupported));
	}
	CHECK(Every(CHEST, ItemFacts{ .kind = Item::kOther }, Scope::kUnsupported));
	CHECK(Every(WORKBENCH, ItemFacts{ .kind = Item::kOther }, Scope::kUnsupported));
}

TEST("loot scope: a loose item picked up is gone for everyone, unless everyone collects their own")
{
	CHECK(OfPickup(AMMO) == Scope::kShared);
	CHECK(OfPickup(ItemFacts{ .kind = Item::kWeapon }) == Scope::kShared);  // the same placed reference in every game
	CHECK(OfPickup(ItemFacts{ .kind = Item::kBook }) == Scope::kPersonal);
	CHECK(OfPickup(ItemFacts{ .kind = Item::kNote }) == Scope::kPersonal);
	CHECK(OfPickup(ItemFacts{ .kind = Item::kMisc, .featured = true }) == Scope::kPersonal);
	CHECK(OfPickup(ItemFacts{ .kind = Item::kMisc, .questAlias = true }) == Scope::kPersonal);
	CHECK(OfPickup(ItemFacts{ .kind = Item::kOther }) == Scope::kUnsupported);
}

// ---- both ends, three games and a real server ---------------------------------------------------------

#include "LootGame.h"

namespace
{
	using LootTest::Game;
	using TestServer::Fixture;

	constexpr std::uint32_t CHEST_REF = 0x0002C001;
	constexpr std::uint32_t WORKBENCH_REF = 0x0002C010;
	constexpr std::uint32_t VENDOR_REF = 0x0002C020;
	constexpr std::uint32_t FRAME_REF = 0x0002C030;
	constexpr std::uint32_t RAIDER = 0x0001F001;
	constexpr std::uint32_t SETTLER = 0x0001F002;
	constexpr std::uint32_t PIPE_PISTOL = 0x0004A001;
	constexpr std::uint32_t LEATHER_ARM = 0x0004A002;
	constexpr std::uint32_t AMMO_38 = 0x0004A003;
	constexpr std::uint32_t STEEL = 0x0004A004;
	constexpr std::uint32_t CAPS = 0x0000000F;
	constexpr std::uint32_t PAPER_NOTE = 0x0004A005;
	constexpr std::uint32_t CORE = 0x0004A006;

	// The same game data in every game: what the forms are.
	void Describe(Game& a_game)
	{
		a_game.items[PIPE_PISTOL] = { .kind = Item::kWeapon };
		a_game.items[LEATHER_ARM] = { .kind = Item::kArmor };
		a_game.items[AMMO_38] = { .kind = Item::kAmmo };
		a_game.items[STEEL] = { .kind = Item::kComponent };
		a_game.items[CAPS] = { .kind = Item::kMisc };
		a_game.items[PAPER_NOTE] = { .kind = Item::kBook };
		a_game.items[CORE] = { .kind = Item::kAmmo };
		a_game.holderFacts[WORKBENCH_REF] = { .kind = Holder::kContainer, .workshop = true };
		a_game.holderFacts[VENDOR_REF] = { .kind = Holder::kContainer, .vendorChest = true };
		a_game.holderFacts[FRAME_REF] = { .kind = Holder::kFurniture };
		a_game.holderFacts[RAIDER] = { .kind = Holder::kActor, .alive = true };
		a_game.holderFacts[SETTLER] = { .kind = Holder::kActor, .alive = true };
	}

	// A joiner that reports every move it makes (a build from before the rule, or one changed to): the move is made in its own world too.
	void UncheckedMove(Fixture& a_f, Game& a_game, std::uint32_t a_holder, std::uint32_t a_item, std::int32_t a_count)
	{
		a_game.holders[a_holder][a_item] += a_count;
		a_game.SendRaw(a_f, a_holder, a_item, a_count);
	}

	std::vector<std::uint8_t> DeathOf(std::uint32_t a_actor)
	{
		return Protocol::Encode(Protocol::ActorDeath{ a_actor, 0, true }, TestServer::MT::kReportDeath);
	}
}

TEST("loot sync: a weapon or armor put in a shared chest stays out of a friend's chest, even from a joiner that reports it, while ammo beside it gets there")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		Describe(*game);
		game->Join(f, "P");
	}
	alice.carried = { { PIPE_PISTOL, 1 }, { LEATHER_ARM, 1 }, { AMMO_38, 50 } };
	alice.Put(f, CHEST_REF, PIPE_PISTOL, 1);
	alice.Put(f, CHEST_REF, LEATHER_ARM, 1);
	alice.Put(f, CHEST_REF, AMMO_38, 50);
	CHECK(alice.loot.Stats().sent == 1);
	CHECK(alice.KeptHere() == 2);
	UncheckedMove(f, carol, CHEST_REF, PIPE_PISTOL, 1);  // a legendary pistol, reported anyway
	bob.Receive(f);

	CHECK(bob.In(CHEST_REF, AMMO_38) == 50);
	CHECK(bob.In(CHEST_REF, PIPE_PISTOL) == 0);
	CHECK(bob.In(CHEST_REF, LEATHER_ARM) == 0);
	CHECK(bob.LeftOut() == 1);

	// Taking one out is not shared either: the friend's copy stays where it is.
	bob.holders[CHEST_REF][PIPE_PISTOL] = 1;  // the chest's own pistol, in every game
	alice.holders[CHEST_REF][PIPE_PISTOL] += 1;
	alice.Take(f, CHEST_REF, PIPE_PISTOL, 2);
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, PIPE_PISTOL) == 1);
	CHECK(alice.loot.Stats().sent == 1);
}

TEST("loot sync: workbench storage, a vendor's chest and a power armor frame stay each player's, even when a joiner reports the moves")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		Describe(*game);
		game->Join(f, "P");
		game->holders[VENDOR_REF] = { { CAPS, 500 } };
		game->holders[FRAME_REF] = { { CORE, 1 } };
	}
	alice.carried = { { STEEL, 200 }, { CAPS, 100 } };
	alice.Put(f, WORKBENCH_REF, STEEL, 200);
	alice.Put(f, VENDOR_REF, CAPS, 100);
	alice.Take(f, FRAME_REF, CORE, 1);
	CHECK(alice.loot.Stats().sent == 0);
	UncheckedMove(f, carol, WORKBENCH_REF, STEEL, 200);
	UncheckedMove(f, carol, VENDOR_REF, CAPS, -500);
	UncheckedMove(f, carol, FRAME_REF, CORE, -1);
	bob.Receive(f);

	CHECK(bob.In(WORKBENCH_REF, STEEL) == 0);
	CHECK(bob.In(VENDOR_REF, CAPS) == 500);  // Bob's vendor still has the caps to pay him
	CHECK(bob.In(FRAME_REF, CORE) == 1);     // and his frame its core
	CHECK(bob.LeftOut() == 3);
}

TEST("loot sync: a corpse looted after its kill is looted for the friend too, though their game hasn't killed it yet; a living NPC's pockets aren't")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		Describe(*game);
		game->Join(f, "P");
		game->holders[RAIDER] = { { AMMO_38, 20 }, { PIPE_PISTOL, 1 } };
		game->holders[SETTLER] = { { CAPS, 30 } };
	}

	// Alice kills the raider; her game reports the death, then her looting.
	alice.Kill(f, RAIDER);
	alice.Take(f, RAIDER, AMMO_38, 20);
	alice.Take(f, RAIDER, PIPE_PISTOL, 1);
	CHECK(alice.loot.Stats().sent == 1);  // the gun is hers alone
	// Alice pickpockets the settler: not reported.
	alice.Take(f, SETTLER, CAPS, 30);
	CHECK(alice.loot.Stats().sent == 1);
	bob.Receive(f);

	// Bob's raider still stands (not loaded here, its kill waits), but the session says it died.
	CHECK(bob.dead.contains(RAIDER));
	CHECK(bob.In(RAIDER, AMMO_38) == 0);
	CHECK(bob.In(RAIDER, PIPE_PISTOL) == 1);
	CHECK(bob.In(SETTLER, CAPS) == 30);

	// A pickpocketing reported anyway reaches Bob's game, and waits: the settler is alive there.
	UncheckedMove(f, carol, SETTLER, CAPS, -30);
	bob.Receive(f);
	CHECK(bob.In(SETTLER, CAPS) == 30);
	CHECK(bob.loot.Waiting().size() == 1);
	// Should the settler die, the caps had gone with the pickpocket: the corpse has none.
	f.fake->Deliver(carol.peer, DeathOf(SETTLER));
	bob.Receive(f);
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.In(SETTLER, CAPS) == 0);
}

TEST("loot sync: a paper note taken from a chest stays in the friend's chest for them to read")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		Describe(*game);
		game->Join(f, "P");
		game->holders[CHEST_REF] = { { PAPER_NOTE, 1 } };
	}
	alice.Take(f, CHEST_REF, PAPER_NOTE, 1);
	CHECK(alice.loot.Stats().sent == 0);
	UncheckedMove(f, carol, CHEST_REF, PAPER_NOTE, -1);
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, PAPER_NOTE) == 1);
	CHECK(alice.Carried(PAPER_NOTE) == 1);
}

// ---- emptied: each game rolls a chest's and an NPC's leveled loot on its own -------------------------

namespace
{
	constexpr std::uint32_t STIMPAK_ID = 0x0004A007;
	constexpr std::uint32_t CHEST_2 = 0x0002C002;

	std::vector<std::uint8_t> EmptiedOf(std::uint32_t a_holder)
	{
		return Protocol::Encode(Protocol::ContainerChange{ a_holder, Protocol::CONTAINER_EMPTIED, -1 }, TestServer::MT::kReportContainer);
	}
}

TEST("loot sync: a chest emptied of the session's things is bare for the friend of what was taken; what only their roll holds stays, and so do a weapon, a note and a quest's stack")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->items[STIMPAK_ID] = { .kind = Item::kAid };
		game->Join(f, "P");
	}
	// Two rolls of the same chest.
	alice.holders[CHEST_REF] = { { AMMO_38, 20 }, { STEEL, 3 }, { PIPE_PISTOL, 1 }, { PAPER_NOTE, 1 } };
	bob.holders[CHEST_REF] = { { AMMO_38, 7 }, { STEEL, 5 }, { CAPS, 12 }, { STIMPAK_ID, 2 }, { PIPE_PISTOL, 1 }, { PAPER_NOTE, 1 }, { CORE, 1 } };
	bob.questStacks.insert({ CHEST_REF, CORE });

	alice.Take(f, CHEST_REF, AMMO_38, 20);
	CHECK(alice.loot.Stats().emptiedSent == 0);  // the steel is still there
	alice.Take(f, CHEST_REF, STEEL, 3);
	CHECK(alice.loot.Stats().sent == 2);
	CHECK(alice.loot.Stats().emptiedSent == 1);  // only the gun and the note are left, hers alone
	bob.Receive(f);

	CHECK(bob.In(CHEST_REF, AMMO_38) == 0);
	CHECK(bob.In(CHEST_REF, STEEL) == 0);        // his roll had two more than hers: she took all of hers, so his go too
	CHECK(bob.In(CHEST_REF, CAPS) == 12);        // his roll's own: there were none in hers to take
	CHECK(bob.In(CHEST_REF, STIMPAK_ID) == 2);
	CHECK(bob.In(CHEST_REF, PIPE_PISTOL) == 1);
	CHECK(bob.In(CHEST_REF, PAPER_NOTE) == 1);
	CHECK(bob.In(CHEST_REF, CORE) == 1);
	CHECK(bob.loot.Stats().emptiedApplied == 1);
	CHECK(bob.loot.Stats().emptiedStacks == 1);  // the steel left over (the ammo went with Alice's take)
	CHECK(bob.loot.Stats().emptiedOwn == 2);     // the caps and the stimpaks

	// Alice's own game doesn't get its emptying back.
	alice.Receive(f);
	CHECK(alice.applied == 0);
	CHECK(alice.loot.Stats().emptiedApplied == 0);
}

TEST("loot sync: taking only a weapon and a note from a chest that holds nothing else the session shares sends one emptying, which leaves the friend's own junk")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->Join(f, "P");
	}
	// Alice's roll held no junk at all; Bob's rolled some.
	alice.holders[CHEST_REF] = { { PIPE_PISTOL, 1 }, { PAPER_NOTE, 1 } };
	bob.holders[CHEST_REF] = { { PIPE_PISTOL, 1 }, { PAPER_NOTE, 1 }, { STEEL, 5 }, { AMMO_38, 3 } };

	alice.Take(f, CHEST_REF, PIPE_PISTOL, 1);
	CHECK(alice.loot.Stats().emptiedSent == 1);  // the note left is hers alone: nothing the session shares is left
	CHECK(alice.loot.Stats().sent == 0);          // the gun is not the session's
	alice.Take(f, CHEST_REF, PAPER_NOTE, 1);
	CHECK(alice.loot.Stats().sent == 0);          // nor is the note
	CHECK(alice.loot.Stats().emptiedSent == 1);  // told once: not again for each thing of hers taken after
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, STEEL) == 5);        // nobody took junk from it: his roll's own
	CHECK(bob.In(CHEST_REF, AMMO_38) == 3);
	CHECK(bob.In(CHEST_REF, PIPE_PISTOL) == 1);  // his own gun and note stay
	CHECK(bob.In(CHEST_REF, PAPER_NOTE) == 1);
	CHECK(bob.loot.Stats().emptiedApplied == 1);
	CHECK(bob.loot.Stats().emptiedStacks == 0);

	// A chest that still holds something the session shares isn't bare: nothing goes out.
	alice.holders[CHEST_2] = { { PIPE_PISTOL, 1 }, { STEEL, 4 } };
	bob.holders[CHEST_2] = { { PIPE_PISTOL, 1 }, { STEEL, 4 } };
	alice.Take(f, CHEST_2, PIPE_PISTOL, 1);
	CHECK(alice.loot.Stats().emptiedSent == 1);
	bob.Receive(f);
	CHECK(bob.In(CHEST_2, STEEL) == 4);
}

TEST("loot sync: a corpse looted bare by the joiner is bare for the host of what the joiner took, both ways; a partial loot sends no emptying")
{
	Fixture f;
	Game    host{ 1, 0xA11CE }, joiner{ 2, 0xB0B };
	for (auto* game : { &host, &joiner }) {
		Describe(*game);
		game->items[STIMPAK_ID] = { .kind = Item::kAid };
		game->Join(f, "P");
	}
	host.holders[RAIDER] = { { AMMO_38, 5 }, { STIMPAK_ID, 2 }, { PIPE_PISTOL, 1 }, { LEATHER_ARM, 1 } };
	joiner.holders[RAIDER] = { { AMMO_38, 14 }, { CAPS, 9 }, { PIPE_PISTOL, 1 } };
	host.holders[SETTLER] = { { CAPS, 30 }, { STEEL, 2 } };
	joiner.holders[SETTLER] = { { CAPS, 34 }, { STIMPAK_ID, 1 } };

	// The joiner kills the raider and takes both stacks it sees in one frame: the corpse goes out emptied.
	joiner.Kill(f, RAIDER);
	joiner.Take(f, RAIDER, AMMO_38, 14, false);
	joiner.Take(f, RAIDER, CAPS, 9, false);
	joiner.Frame(f);
	CHECK(joiner.loot.Stats().emptiedSent == 1);
	host.Receive(f);
	CHECK(host.In(RAIDER, AMMO_38) == 0);
	CHECK(host.In(RAIDER, STIMPAK_ID) == 2);  // the host's roll's own: the joiner's had none
	CHECK(host.In(RAIDER, PIPE_PISTOL) == 1);
	CHECK(host.In(RAIDER, LEATHER_ARM) == 1);

	// The host kills the settler and takes only the caps: the steel is still there, nothing more goes out.
	host.Kill(f, SETTLER);
	host.Take(f, SETTLER, CAPS, 30);
	CHECK(host.loot.Stats().emptiedSent == 0);
	joiner.Receive(f);
	CHECK(joiner.In(SETTLER, CAPS) == 4);  // the joiner's roll had more
	CHECK(joiner.In(SETTLER, STIMPAK_ID) == 1);
	// Then the steel: now it is bare, and so is the joiner's of the caps the host took; the stimpak was never in the host's.
	host.Take(f, SETTLER, STEEL, 2);
	CHECK(host.loot.Stats().emptiedSent == 1);
	joiner.Receive(f);
	CHECK(joiner.In(SETTLER, CAPS) == 0);
	CHECK(joiner.In(SETTLER, STIMPAK_ID) == 1);
	CHECK(joiner.loot.Stats().emptiedApplied == 1);
}

TEST("loot sync: an emptying waits for a holder the friend's game hasn't stocked yet, and for an NPC still alive there; a vendor's chest and a workbench keep theirs")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		Describe(*game);
		game->Join(f, "P");
	}
	// A chest Bob's game has never loaded: its loot is rolled when it first loads, and the emptying waits for that.
	bob.unstocked.insert(CHEST_2);
	alice.holders[CHEST_2] = { { AMMO_38, 10 } };
	alice.Take(f, CHEST_2, AMMO_38, 10);
	bob.Receive(f);
	CHECK(bob.loot.Waiting().size() == 2);  // the take, and the emptying behind it
	bob.unstocked.erase(CHEST_2);
	bob.holders[CHEST_2] = { { CAPS, 25 }, { PIPE_PISTOL, 1 } };
	bob.Wait(f, std::chrono::seconds{ 1 });
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.In(CHEST_2, CAPS) == 25);  // his roll's own: Alice took no caps
	CHECK(bob.In(CHEST_2, PIPE_PISTOL) == 1);

	// A take from a living NPC and its emptying (a changed build's) wait for its death.
	bob.holders[SETTLER] = { { CAPS, 30 } };
	UncheckedMove(f, carol, SETTLER, CAPS, -10);
	f.fake->Deliver(carol.peer, EmptiedOf(SETTLER));
	bob.Receive(f);
	CHECK(bob.In(SETTLER, CAPS) == 30);
	CHECK(bob.loot.Waiting().size() == 2);
	f.fake->Deliver(carol.peer, DeathOf(SETTLER));
	bob.Receive(f);
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.In(SETTLER, CAPS) == 0);

	// A vendor's chest and workbench storage are each player's: nothing leaves them.
	bob.holders[VENDOR_REF] = { { CAPS, 500 } };
	bob.holders[WORKBENCH_REF] = { { STEEL, 40 } };
	f.fake->Deliver(carol.peer, EmptiedOf(VENDOR_REF));
	f.fake->Deliver(carol.peer, EmptiedOf(WORKBENCH_REF));
	bob.Receive(f);
	CHECK(bob.In(VENDOR_REF, CAPS) == 500);
	CHECK(bob.In(WORKBENCH_REF, STEEL) == 40);
	CHECK(bob.LeftOut() == 2);
}

TEST("loot sync: a take from a chest the friend's game holds without an inventory yet waits for its roll, through a save and a reload, both ways")
{
	constexpr std::uint32_t CHEST_3 = 0x0002C005;
	constexpr std::uint32_t CHEST_4 = 0x0002C006;
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		Describe(*game);
		game->Join(f, "P");
	}

	// Alice loots part of a chest in a place Bob isn't: his game holds the chest in memory, with no inventory made yet.
	alice.holders[CHEST_2] = { { AMMO_38, 10 }, { STEEL, 2 } };
	bob.unstocked.insert(CHEST_2);
	alice.Take(f, CHEST_2, AMMO_38, 10);
	CHECK(alice.loot.Stats().emptiedSent == 0);  // the steel is still there: only the take goes out
	bob.Receive(f);
	CHECK(bob.loot.Waiting().size() == 1);
	CHECK(bob.applied == 0);

	// Bob saves and reloads before going there: the save's record keeps it waiting, and the catch-up doesn't bring it twice.
	const auto saved = bob.SaveGame(f);
	CHECK(saved.waiting.size() == 1);
	bob.LoadGame(f, saved);
	bob.Receive(f);
	CHECK(bob.loot.Waiting().size() == 1);
	CHECK(bob.applied == 0);

	// He walks there: his game makes the chest's inventory with its own roll, and the take goes in then.
	bob.unstocked.erase(CHEST_2);
	bob.holders[CHEST_2] = { { AMMO_38, 6 }, { CAPS, 3 } };
	bob.Wait(f, std::chrono::seconds{ 1 });
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.In(CHEST_2, AMMO_38) == 0);  // what Alice took, from his copy too
	CHECK(bob.In(CHEST_2, CAPS) == 3);     // a partial loot leaves the rest of his roll

	// A chest not in Bob's memory at all waits for its place, then for its inventory as the place loads.
	alice.holders[CHEST_REF] = { { AMMO_38, 5 }, { STEEL, 1 } };
	bob.away.insert(CHEST_REF);
	alice.Take(f, CHEST_REF, AMMO_38, 5);
	bob.Receive(f);
	CHECK(bob.loot.Waiting().size() == 1);
	bob.away.erase(CHEST_REF);
	bob.unstocked.insert(CHEST_REF);
	bob.Wait(f, std::chrono::seconds{ 1 });
	CHECK(bob.loot.Waiting().size() == 1);
	bob.unstocked.erase(CHEST_REF);
	bob.holders[CHEST_REF] = { { AMMO_38, 9 } };
	bob.Wait(f, std::chrono::seconds{ 1 });
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.In(CHEST_REF, AMMO_38) == 4);

	// The other way: Bob loots a chest bare that Alice's game holds without an inventory. The take and the emptying wait, and
	// go in, in order, once her game has rolled it.
	bob.holders[CHEST_3] = { { STEEL, 4 } };
	alice.unstocked.insert(CHEST_3);
	bob.Take(f, CHEST_3, STEEL, 4);
	CHECK(bob.loot.Stats().emptiedSent == 1);
	alice.Receive(f);
	CHECK(alice.loot.Waiting().size() == 2);
	alice.unstocked.erase(CHEST_3);
	alice.holders[CHEST_3] = { { STEEL, 1 }, { AMMO_38, 8 }, { PIPE_PISTOL, 1 } };
	alice.Wait(f, std::chrono::seconds{ 1 });
	CHECK(alice.loot.Waiting().empty());
	CHECK(alice.In(CHEST_3, STEEL) == 0);
	CHECK(alice.In(CHEST_3, AMMO_38) == 8);  // her roll's own: Bob took no ammo from it
	CHECK(alice.In(CHEST_3, PIPE_PISTOL) == 1);

	// A put waits too, ahead of the takes and the emptying after it: going in first it would make the inventory before the
	// roll, and they would follow it into that. Nothing goes into the chest until its roll is there.
	bob.unstocked.insert(CHEST_4);
	alice.holders[CHEST_4] = { { STEEL, 4 } };
	alice.Put(f, CHEST_4, AMMO_38, 3);
	alice.Take(f, CHEST_4, STEEL, 4);
	alice.Take(f, CHEST_4, AMMO_38, 3);
	CHECK(alice.loot.Stats().emptiedSent == 1);
	const auto appliedBefore = bob.applied;
	bob.Receive(f);
	CHECK(bob.loot.Waiting().size() == 4);  // the put, both takes and the emptying
	CHECK(bob.applied == appliedBefore);
	bob.unstocked.erase(CHEST_4);
	bob.holders[CHEST_4] = { { STEEL, 2 }, { CORE, 2 }, { PIPE_PISTOL, 1 } };
	bob.Wait(f, std::chrono::seconds{ 1 });
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.In(CHEST_4, STEEL) == 0);
	CHECK(bob.In(CHEST_4, AMMO_38) == 0);  // the put went in, and Alice's take of it took it out again
	CHECK(bob.In(CHEST_4, CORE) == 2);  // his roll's own: Alice took no cores from it
	CHECK(bob.In(CHEST_4, PIPE_PISTOL) == 1);

	// A take the session doesn't share is left out at once, not held.
	bob.unstocked.insert(VENDOR_REF);
	UncheckedMove(f, carol, VENDOR_REF, CAPS, -500);
	const auto leftOut = bob.LeftOut();
	bob.Receive(f);
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.LeftOut() == leftOut + 1);
}

TEST("loot sync: a chest rolled as our player opens it gets the friend's waiting take and emptying as the menu opens, each once; one opened before its roll keeps them")
{
	constexpr std::uint32_t CHEST_3 = 0x0002C005;
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->Join(f, "P");
	}

	// Alice takes part of one chest and loots another bare, both in a place Bob's game holds without their inventories.
	alice.holders[CHEST_2] = { { AMMO_38, 10 }, { STEEL, 2 } };
	alice.holders[CHEST_3] = { { STEEL, 4 } };
	bob.unstocked.insert(CHEST_2);
	bob.unstocked.insert(CHEST_3);
	alice.Take(f, CHEST_2, AMMO_38, 10);
	alice.Take(f, CHEST_3, STEEL, 4);
	CHECK(alice.loot.Stats().emptiedSent == 1);
	bob.Receive(f);
	CHECK(bob.loot.Waiting().size() == 3);  // the two takes, and the emptying
	const auto applied = bob.applied;

	// Bob opens the first: his game rolls it as it opens, and the take goes in as the menu opens, with no frame (no sweep) between.
	bob.unstocked.erase(CHEST_2);
	bob.holders[CHEST_2] = { { AMMO_38, 6 }, { CAPS, 3 } };
	bob.OpenMenu(f, CHEST_2);
	CHECK(bob.In(CHEST_2, AMMO_38) == 0);
	CHECK(bob.In(CHEST_2, CAPS) == 3);
	CHECK(bob.applied == applied + 1);
	CHECK(bob.loot.Stats().openApplied == 1);
	CHECK(bob.loot.Waiting().size() == 2);  // the other chest's

	// The frames after it (the sweep) and opening it again put nothing in twice.
	bob.Wait(f, std::chrono::seconds{ 3 });
	bob.CloseMenu(f);
	bob.OpenMenu(f, CHEST_2);
	bob.CloseMenu(f);
	CHECK(bob.applied == applied + 1);
	CHECK(bob.loot.Stats().openApplied == 1);
	CHECK(bob.In(CHEST_2, CAPS) == 3);

	// Nor does a save and a reload of it: the take is in the saved world, and out of the save's record.
	const auto saved = bob.SaveGame(f);
	CHECK(saved.waiting.size() == 2);
	bob.LoadGame(f, saved);
	bob.Receive(f);
	CHECK(bob.applied == applied + 1);
	CHECK(bob.In(CHEST_2, AMMO_38) == 0);
	CHECK(bob.In(CHEST_2, CAPS) == 3);
	CHECK(bob.loot.Waiting().size() == 2);

	// The second, opened before its roll is there: nothing goes in, and its take and emptying keep waiting for the roll.
	bob.OpenMenu(f, CHEST_3);
	bob.CloseMenu(f);
	CHECK(bob.loot.Waiting().size() == 2);
	CHECK(bob.applied == applied + 1);
	CHECK(bob.loot.Stats().openApplied == 1);

	// Opened once rolled: both go in, in order, as it opens. His roll has more steel than Alice's had: her take leaves 2,
	// and the emptying after it takes those (the rest of what she took: so under either emptied rule).
	bob.unstocked.erase(CHEST_3);
	bob.holders[CHEST_3] = { { STEEL, 6 }, { PIPE_PISTOL, 1 } };
	bob.OpenMenu(f, CHEST_3);
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.loot.Stats().openApplied == 3);
	CHECK(bob.applied == applied + 3);  // the take, and the emptying's one stack
	CHECK(bob.In(CHEST_3, STEEL) == 0);
	CHECK(bob.In(CHEST_3, PIPE_PISTOL) == 1);
	CHECK(bob.loot.Stats().emptiedApplied == 1);
	CHECK(bob.loot.Stats().emptiedStacks == 1);
	bob.CloseMenu(f);
	bob.Wait(f, std::chrono::seconds{ 3 });
	CHECK(bob.In(CHEST_3, STEEL) == 0);
	CHECK(bob.applied == applied + 3);
	CHECK(bob.loot.Stats().emptiedApplied == 1);
}

TEST("loot sync: a friend who reloads a save from before the emptying, or joins after it, finds the chest bare; what was put back after it is there")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->Join(f, "P");
	}
	alice.holders[CHEST_REF] = { { AMMO_38, 20 } };
	bob.holders[CHEST_REF] = { { AMMO_38, 26 }, { CAPS, 12 }, { STEEL, 4 } };
	const auto before = bob.SaveGame(f);

	alice.Take(f, CHEST_REF, AMMO_38, 20);
	alice.Put(f, CHEST_REF, AMMO_38, 5);  // she leaves some back
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, CAPS) == 12);
	CHECK(bob.In(CHEST_REF, AMMO_38) == 5);  // his six left over went with the emptying; her five came after

	bob.LoadGame(f, before);
	CHECK(bob.In(CHEST_REF, AMMO_38) == 26);  // the old save's chest
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, CAPS) == 12);
	CHECK(bob.In(CHEST_REF, STEEL) == 4);
	CHECK(bob.In(CHEST_REF, AMMO_38) == 5);

	// A third game joining later, with its own roll.
	Game carol{ 3, 0xCA401 };
	Describe(carol);
	carol.holders[CHEST_REF] = { { AMMO_38, 30 }, { CAPS, 3 }, { STEEL, 1 } };
	carol.Join(f, "P");
	carol.Receive(f);
	CHECK(carol.In(CHEST_REF, CAPS) == 3);
	CHECK(carol.In(CHEST_REF, STEEL) == 1);
	CHECK(carol.In(CHEST_REF, AMMO_38) == 5);
}

TEST("loot scope: a chest that respawns and an NPC hold a roll of loot; a container that keeps things, a workbench and a frame don't")
{
	CHECK(Rolled(CHEST));
	CHECK(Rolled(CORPSE));
	CHECK(!Rolled(HolderFacts{ .kind = Holder::kContainer, .storage = true }));
	CHECK(!Rolled(FRAME));
	CHECK(!Rolled(HolderFacts{ .kind = Holder::kPlayer }));
	// Storage changes nothing about what a take or a put shares.
	CHECK(Every(HolderFacts{ .kind = Holder::kContainer, .storage = true }, JUNK, Scope::kShared));
}

TEST("loot scope: storage is what the player made their own: owned, a settlement's workshop, or in a settlement they own")
{
	CHECK(IsStorage({ .playerOwned = true }));        // a home bought (its cell is PlayerFaction's), or a container they own
	CHECK(IsStorage({ .workshopItem = true }));       // a workbench, or a chest built there
	CHECK(IsStorage({ .inOwnedSettlement = true }));  // a Sanctuary house's dresser once Sanctuary is theirs
	// A dungeon's one-off loot that never respawns (DN035_EasyCityDownsWallSafe), and a settlement's dresser before the
	// settlement is anyone's, are a roll of loot: neither says storage on its own.
	CHECK(!IsStorage({}));
}

TEST("loot sync: a friend's stash in the same home container stays when the other player takes its only item, or only a gun, or an older build sends an emptying")
{
	constexpr std::uint32_t HOME_CHEST = 0x0002C003;
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		Describe(*game);
		game->holderFacts[HOME_CHEST] = { .kind = Holder::kContainer, .storage = true };  // a Sanctuary house's dresser, Sanctuary theirs
		game->Join(f, "P");
	}
	// Each player keeps their own things in it, in their own world.
	alice.holders[HOME_CHEST] = { { STEEL, 1 } };
	bob.holders[HOME_CHEST] = { { CAPS, 50 }, { AMMO_38, 30 }, { STEEL, 2 }, { PIPE_PISTOL, 1 } };

	alice.Take(f, HOME_CHEST, STEEL, 1);
	CHECK(alice.loot.Stats().sent == 1);
	CHECK(alice.loot.Stats().emptiedSent == 0);  // hers is bare, but it keeps things: Bob's may hold his stash
	bob.Receive(f);
	CHECK(bob.In(HOME_CHEST, STEEL) == 2);  // his own stash: she took hers, which his copy never held (no session put)
	CHECK(bob.loot.Stats().stashKept == 1);
	CHECK(bob.In(HOME_CHEST, CAPS) == 50);
	CHECK(bob.In(HOME_CHEST, AMMO_38) == 30);

	// Only a gun from it: nothing goes out at all.
	alice.holders[HOME_CHEST] = { { PIPE_PISTOL, 1 } };
	alice.Take(f, HOME_CHEST, PIPE_PISTOL, 1);
	CHECK(alice.loot.Stats().emptiedSent == 0);

	// A build from before this sends the emptying anyway: Bob's game leaves his stash.
	const auto leftOut = bob.LeftOut();
	f.fake->Deliver(carol.peer, EmptiedOf(HOME_CHEST));
	bob.Receive(f);
	CHECK(bob.In(HOME_CHEST, CAPS) == 50);
	CHECK(bob.In(HOME_CHEST, AMMO_38) == 30);
	CHECK(bob.In(HOME_CHEST, STEEL) == 2);  // his own, all of it
	CHECK(bob.LeftOut() == leftOut + 1);
	CHECK(bob.loot.Stats().emptiedApplied == 0);
}

// A friend's take at what is our player's storage takes only what the session put there: whatever else is in our copy is our
// own stash, which their copy never held. So a modified game's take of a million rounds from anywhere leaves it, and an honest
// friend still takes back out what the session put in (ours or theirs), in both games.
TEST("loot sync: a friend's take at our home's container takes only what the session put there; our own stash stays")
{
	constexpr std::uint32_t HOME_CHEST = 0x0002C003;
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->Join(f, "P");
	}
	bob.holderFacts[HOME_CHEST] = { .kind = Holder::kContainer, .storage = true };  // his home
	bob.holders[HOME_CHEST] = { { AMMO_38, 300 }, { STEEL, 40 } };                  // his stash, from his save

	// A modified game takes it all, and more, without ever being there.
	alice.SendRaw(f, HOME_CHEST, AMMO_38, -1000000);
	alice.SendRaw(f, HOME_CHEST, STEEL, -40);
	bob.Receive(f);
	CHECK(bob.In(HOME_CHEST, AMMO_38) == 300);
	CHECK(bob.In(HOME_CHEST, STEEL) == 40);
	CHECK(bob.loot.Stats().stashKept == 1000040);

	// Honest: he puts 20 rounds in, she takes them out of her copy, and they leave his too; his stash stays.
	bob.carried[AMMO_38] = 20;
	bob.Put(f, HOME_CHEST, AMMO_38, 20);
	alice.Receive(f);
	REQUIRE(alice.In(HOME_CHEST, AMMO_38) == 20);
	alice.Take(f, HOME_CHEST, AMMO_38, 20);
	bob.Receive(f);
	CHECK(bob.In(HOME_CHEST, AMMO_38) == 300);
	CHECK(alice.Carried(AMMO_38) == 20);
	CHECK(bob.Carried(AMMO_38) == 0);
	// ...and the same from her side: what she puts in, she can take out again.
	alice.Put(f, HOME_CHEST, AMMO_38, 5);
	bob.Receive(f);
	CHECK(bob.In(HOME_CHEST, AMMO_38) == 305);
	alice.Take(f, HOME_CHEST, AMMO_38, 5);
	bob.Receive(f);
	CHECK(bob.In(HOME_CHEST, AMMO_38) == 300);
	CHECK(bob.loot.Stats().stashKept == 1000040);
}

TEST("loot sync: a player who takes from their home's container uses up what the session put there: a friend's later take leaves the rest of theirs")
{
	constexpr std::uint32_t HOME_CHEST = 0x0002C003;
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->holderFacts[HOME_CHEST] = { .kind = Holder::kContainer, .storage = true };
		game->holders[HOME_CHEST] = { { STEEL, 1 } };  // each their own
		game->Join(f, "P");
	}
	alice.carried[STEEL] = 3;
	alice.Put(f, HOME_CHEST, STEEL, 1);
	bob.Receive(f);
	bob.Take(f, HOME_CHEST, STEEL, 1);
	alice.Receive(f);
	alice.Put(f, HOME_CHEST, STEEL, 2);
	bob.Receive(f);
	CHECK(bob.In(HOME_CHEST, STEEL) == 3);
	alice.Take(f, HOME_CHEST, STEEL, 3);  // the two of the session's, and her own
	bob.Receive(f);
	CHECK(bob.In(HOME_CHEST, STEEL) == 1);  // his own stays

	// A load in between forgets nothing of it.
	alice.Put(f, HOME_CHEST, STEEL, 2);
	bob.Receive(f);
	bob.LoadGame(f, bob.SaveGame(f));
	bob.Receive(f);
	alice.Take(f, HOME_CHEST, STEEL, 2);
	bob.Receive(f);
	CHECK(bob.In(HOME_CHEST, STEEL) == 1);
	CHECK(alice.In(HOME_CHEST, STEEL) == 0);
}

TEST("loot sync: what a friend puts in a chest just as another player takes it bare stays in both games, whichever the server orders first")
{
	constexpr std::uint32_t JET = 0x0004A008;
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->items[JET] = { .kind = Item::kAid };
		game->Join(f, "P");
	}
	// Bob's put reaches the server first; Alice hadn't seen it when she took her copy bare.
	alice.holders[CHEST_REF] = { { AMMO_38, 20 } };
	bob.holders[CHEST_REF] = { { AMMO_38, 25 }, { CAPS, 12 } };
	bob.carried[JET] = 1;
	bob.Put(f, CHEST_REF, JET, 1);
	alice.Take(f, CHEST_REF, AMMO_38, 20);
	CHECK(alice.loot.Stats().emptiedSent == 1);
	bob.Receive(f);
	alice.Receive(f);
	CHECK(bob.In(CHEST_REF, AMMO_38) == 0);  // what his roll had over hers of what she took goes
	CHECK(bob.In(CHEST_REF, CAPS) == 12);    // his roll's own stays
	CHECK(bob.In(CHEST_REF, JET) == 1);      // his put stays
	CHECK(alice.In(CHEST_REF, JET) == 1);
	CHECK(bob.loot.Stats().emptiedKept == 1);

	// Alice's emptying reaches the server first; Bob put his in before it came.
	alice.holders[CHEST_2] = { { STEEL, 3 } };
	bob.holders[CHEST_2] = { { STEEL, 4 }, { CAPS, 7 } };
	bob.carried[JET] = 1;
	alice.Take(f, CHEST_2, STEEL, 3);
	bob.Put(f, CHEST_2, JET, 1);
	bob.Receive(f);
	alice.Receive(f);
	CHECK(bob.In(CHEST_2, STEEL) == 0);
	CHECK(bob.In(CHEST_2, CAPS) == 7);
	CHECK(bob.In(CHEST_2, JET) == 1);
	CHECK(alice.In(CHEST_2, JET) == 1);

	// Once taken, what was put in is the friend's to lose like anything else: Alice takes the jet, and hers is bare again.
	alice.Take(f, CHEST_2, JET, 1);
	CHECK(alice.loot.Stats().emptiedSent == 3);
	bob.Receive(f);
	CHECK(bob.In(CHEST_2, JET) == 0);
}

TEST("loot sync: a friend's take of the chest's own roll doesn't use up what another friend put in the same moment, of the same item")
{
	constexpr std::uint32_t STIM = 0x0004A009;
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->items[STIM] = { .kind = Item::kAid };
		game->Join(f, "P");
	}
	// A raider's chest: each game rolled two stimpaks in it. Bob puts three of his in just as Alice takes her copy's two
	// and leaves it bare, before his put has reached her.
	alice.holders[CHEST_REF] = { { STIM, 2 } };
	bob.holders[CHEST_REF] = { { STIM, 2 }, { CAPS, 9 } };
	bob.carried[STIM] = 3;
	bob.Put(f, CHEST_REF, STIM, 3);
	alice.Take(f, CHEST_REF, STIM, 2);
	CHECK(alice.loot.Stats().emptiedSent == 1);
	bob.Receive(f);
	alice.Receive(f);
	// Her take is taken from his copy's own two first; his three stay, as they are in hers.
	CHECK(bob.In(CHEST_REF, STIM) == 3);
	CHECK(alice.In(CHEST_REF, STIM) == 3);
	CHECK(bob.In(CHEST_REF, CAPS) == 9);  // his roll's own: Alice took no caps
	CHECK(bob.loot.Stats().emptiedKept == 3);
}

TEST("loot sync: a chest told bare whose loot respawns is told again when only a gun is taken from it; a gun put back and taken again is not")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->Join(f, "P");
	}
	alice.holders[CHEST_REF] = { { PIPE_PISTOL, 1 } };
	bob.holders[CHEST_REF] = { { PIPE_PISTOL, 1 }, { STEEL, 5 } };
	alice.Take(f, CHEST_REF, PIPE_PISTOL, 1);
	CHECK(alice.loot.Stats().emptiedSent == 1);
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, STEEL) == 5);  // nobody took steel from it: his roll's own

	// She puts the gun back and takes it again: nothing new in it, nothing new goes out.
	alice.Put(f, CHEST_REF, PIPE_PISTOL, 1);
	alice.Take(f, CHEST_REF, PIPE_PISTOL, 1);
	CHECK(alice.loot.Stats().emptiedSent == 1);

	// Days later the cell resets: each game rolls the chest again.
	alice.holders[CHEST_REF] = { { PIPE_PISTOL, 1 } };
	bob.holders[CHEST_REF] = { { PIPE_PISTOL, 1 }, { STEEL, 2 }, { CAPS, 9 } };
	alice.Take(f, CHEST_REF, PIPE_PISTOL, 1);
	CHECK(alice.loot.Stats().emptiedSent == 2);
	bob.Receive(f);
	CHECK(bob.loot.Stats().emptiedApplied == 2);
	CHECK(bob.In(CHEST_REF, STEEL) == 2);
	CHECK(bob.In(CHEST_REF, CAPS) == 9);
	CHECK(bob.In(CHEST_REF, PIPE_PISTOL) == 1);
}

TEST("loot sync: taking every item from a chest leaves a friend's copy as taking all but one does: what only their game has stays, their own roll, a mod's item, their stash")
{
	constexpr std::uint32_t MOD_STIM = 0x0104A00A;  // an item only a mod of Bob's adds
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->items[STIMPAK_ID] = { .kind = Item::kAid };
		game->Join(f, "P");
	}
	bob.items[MOD_STIM] = { .kind = Item::kAid };
	// The same rolls in two chests: Alice leaves one item in the first and takes everything from the second. Bob's copies
	// hold his own roll's stimpaks, his mod's item, and the steel he hid there before he joined (never reported).
	for (const auto chest : { CHEST_REF, CHEST_2 }) {
		alice.holders[chest] = { { AMMO_38, 10 }, { CAPS, 5 }, { CORE, 1 } };
		bob.holders[chest] = { { AMMO_38, 12 }, { CAPS, 5 }, { STIMPAK_ID, 2 }, { MOD_STIM, 1 }, { STEEL, 30 } };
	}
	alice.Take(f, CHEST_REF, AMMO_38, 10);
	alice.Take(f, CHEST_REF, CAPS, 5);
	CHECK(alice.loot.Stats().emptiedSent == 0);  // the fusion core is still there
	alice.Take(f, CHEST_2, AMMO_38, 10);
	alice.Take(f, CHEST_2, CAPS, 5);
	alice.Take(f, CHEST_2, CORE, 1);
	CHECK(alice.loot.Stats().emptiedSent == 1);
	bob.Receive(f);
	CHECK(bob.loot.Stats().emptiedApplied == 1);

	for (const auto chest : { CHEST_REF, CHEST_2 }) {
		CHECK(bob.In(chest, CAPS) == 0);
		CHECK(bob.In(chest, STIMPAK_ID) == 2);
		CHECK(bob.In(chest, MOD_STIM) == 1);
		CHECK(bob.In(chest, STEEL) == 30);
	}
	// Of what she took, the leftovers of his bigger roll go only once hers is bare.
	CHECK(bob.In(CHEST_REF, AMMO_38) == 2);
	CHECK(bob.In(CHEST_2, AMMO_38) == 0);
	CHECK(bob.loot.Stats().emptiedStacks == 1);
	CHECK(bob.loot.Stats().emptiedOwn == 3);

	// Days later both copies of the second chest respawn. An emptying knows only the takes since the last one: the ammo
	// and caps Alice took before don't take Bob's new ones.
	alice.holders[CHEST_2] = { { STEEL, 2 } };
	bob.holders[CHEST_2] = { { AMMO_38, 9 }, { CAPS, 4 }, { STEEL, 5 } };
	alice.Take(f, CHEST_2, STEEL, 2);
	CHECK(alice.loot.Stats().emptiedSent == 2);
	bob.Receive(f);
	CHECK(bob.loot.Stats().emptiedApplied == 2);
	CHECK(bob.In(CHEST_2, STEEL) == 0);
	CHECK(bob.In(CHEST_2, AMMO_38) == 9);
	CHECK(bob.In(CHEST_2, CAPS) == 4);
}

TEST("loot sync: an emptying takes the leftovers of what any friend took from the holder; what only our own player took stays")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		Describe(*game);
		game->Join(f, "P");
	}
	alice.holders[CHEST_REF] = { { AMMO_38, 4 }, { CAPS, 2 } };
	bob.holders[CHEST_REF] = { { AMMO_38, 9 }, { CAPS, 8 }, { STEEL, 3 } };
	carol.holders[CHEST_REF] = { { AMMO_38, 1 }, { CAPS, 2 } };

	// Bob takes some steel himself: Alice's and Carol's copies never had any.
	bob.Take(f, CHEST_REF, STEEL, 1);
	// Carol takes her ammo, then Alice takes the rest of hers bare.
	carol.Take(f, CHEST_REF, AMMO_38, 1);
	alice.Receive(f);
	alice.Take(f, CHEST_REF, AMMO_38, 3);
	alice.Take(f, CHEST_REF, CAPS, 2);
	CHECK(alice.loot.Stats().emptiedSent == 1);
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, AMMO_38) == 0);  // 9 less Carol's 1 and Alice's 3, and the five left over
	CHECK(bob.In(CHEST_REF, CAPS) == 0);
	CHECK(bob.In(CHEST_REF, STEEL) == 2);    // only he took steel: what's left is his roll's own
}

TEST("loot scope: a workbench shared storage keeps (the host's) shares its junk, ammo and aid; weapons, armor and keys stay each player's")
{
	constexpr HolderFacts SHARED_BENCH{ .kind = Holder::kContainer, .workshop = true, .sharedBench = true, .storage = true };
	CHECK(Every(WORKBENCH, JUNK, Scope::kPerPlayer));  // one nobody keeps: each player's own, as with the rule off
	CHECK(Every(SHARED_BENCH, JUNK, Scope::kShared));
	CHECK(Every(SHARED_BENCH, AMMO, Scope::kShared));
	CHECK(Every(SHARED_BENCH, STIMPAK, Scope::kShared));
	CHECK(Every(SHARED_BENCH, ItemFacts{ .kind = Item::kComponent }, Scope::kShared));
	CHECK(Every(SHARED_BENCH, ItemFacts{ .kind = Item::kWeapon }, Scope::kWeaponArmor));
	CHECK(Every(SHARED_BENCH, ItemFacts{ .kind = Item::kArmor }, Scope::kWeaponArmor));
	CHECK(Every(SHARED_BENCH, ItemFacts{ .kind = Item::kKey }, Scope::kPersonal));
	CHECK(!LootScope::Rolled(SHARED_BENCH));  // never emptied by a friend's word
}

// ---- per-player loot: the host's rule (bPerPlayerLoot, Protocol::SessionRules::perPlayerLoot) -----------------------

namespace
{
	// The server a host with a_on in its ini starts (Session: HostRules::FromSettings), every game welcomed with its rule.
	Server::Options HostedWith(bool a_on, std::string a_sessionFile = {})
	{
		Config::Settings host;
		host.perPlayerLoot = a_on;
		host.sharedStorage = false;  // the loot rule alone
		Server::Options options;
		options.rules = HostRules::FromSettings(host);
		options.sessionFile = std::move(a_sessionFile);
		return options;
	}

	// Two players in a session, the chest's own roll the same in both games.
	void TwoAtTheChest(Fixture& a_f, Game& a_alice, Game& a_bob)
	{
		for (auto* game : { &a_alice, &a_bob }) {
			Describe(*game);
			game->Join(a_f, "P");
			game->holders[CHEST_REF][AMMO_38] = 50;
			game->holders[CHEST_REF][STEEL] = 4;
		}
	}
}

TEST("loot sync: with the host's per-player loot every game keeps its moves at a chest and leaves friends' moves and emptyings out")
{
	Fixture f{ HostedWith(true) };
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	TwoAtTheChest(f, alice, bob);
	// The welcome carried the host's rule to both games, the joiner's too.
	CHECK(alice.PerPlayerLoot());
	CHECK(bob.PerPlayerLoot());

	// Alice's take stays hers: nothing is sent, and Bob's chest is as it was.
	alice.Take(f, CHEST_REF, AMMO_38, 20);
	CHECK(alice.loot.Stats().sent == 0);
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, AMMO_38) == 50);

	// Bob's game plays by the same rule: his take of everything goes nowhere either.
	bob.Take(f, CHEST_REF, AMMO_38, 50);
	bob.Take(f, CHEST_REF, STEEL, 4);
	CHECK(bob.loot.Stats().sent == 0);
	CHECK(bob.loot.Stats().emptiedSent == 0);
	alice.Receive(f);
	CHECK(alice.In(CHEST_REF, AMMO_38) == 30);
	CHECK(alice.In(CHEST_REF, STEEL) == 4);

	// A put stays in the putter's game too: shared, Alice could take back what reached Bob's copy unseen by it, and the ammo
	// would be had twice.
	alice.carried[AMMO_38] += 5;
	alice.Put(f, CHEST_REF, AMMO_38, 5);
	CHECK(alice.loot.Stats().sent == 0);
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, AMMO_38) == 0);

	// A take and an emptying a game reports all the same (a build that ignores the rule) are left out where the rule holds.
	bob.SendRaw(f, CHEST_REF, AMMO_38, -10);
	bob.SendRaw(f, CHEST_REF, Protocol::CONTAINER_EMPTIED, -1);
	alice.Receive(f);
	CHECK(alice.In(CHEST_REF, AMMO_38) == 35);
	CHECK(alice.In(CHEST_REF, STEEL) == 4);
	CHECK(alice.loot.Stats().keptApplied[static_cast<std::size_t>(Scope::kPerPlayer)] >= 2);
	CHECK(alice.loot.Stats().emptiedApplied == 0);
}

// The friend's own bPerPlayerLoot is never what the session plays by: with the host's off, the loot is the session's.
TEST("loot sync: with the host's per-player loot off the chest is shared, whatever a joiner's own ini says")
{
	Fixture f{ HostedWith(false) };
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	TwoAtTheChest(f, alice, bob);
	CHECK(!alice.PerPlayerLoot());
	CHECK(!bob.PerPlayerLoot());

	bob.Take(f, CHEST_REF, AMMO_38, 20);
	CHECK(bob.loot.Stats().sent >= 1);
	alice.Receive(f);
	CHECK(alice.In(CHEST_REF, AMMO_38) == 30);

	alice.Take(f, CHEST_REF, AMMO_38, 30);
	alice.Take(f, CHEST_REF, STEEL, 4);
	bob.Receive(f);
	CHECK(bob.In(CHEST_REF, AMMO_38) == 0);
	CHECK(bob.In(CHEST_REF, STEEL) == 0);
	CHECK(bob.LeftOut() == 0);
}

// The games of a session don't agree on what is storage (IsStorage reads each game's own save: a home bought, a settlement
// owned), so under the rule nothing of it decides: a home's container one game owns and the other doesn't is each
// player's own in both, with shared storage off. Judged by each game's own facts, the owner's put would go out and be
// left out by the other game, and the other's take would stay while the owner's game applied a friend's.
TEST("loot sync: with the host's per-player loot and shared storage off, a home's container one game owns and the other doesn't is each player's own in both")
{
	constexpr std::uint32_t HOME_CHEST = 0x0002C003;
	Fixture f{ HostedWith(true) };
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	for (auto* game : { &alice, &bob }) {
		Describe(*game);
		game->Join(f, "P");
		game->holders[HOME_CHEST][AMMO_38] = 6;
	}
	alice.holderFacts[HOME_CHEST] = { .kind = Holder::kContainer, .storage = true };  // her home, bought in her save
	bob.holderFacts[HOME_CHEST] = { .kind = Holder::kContainer };                     // a roll of loot in his
	CHECK(LootSync::PerPlayerHolder(alice, HOME_CHEST, false));
	CHECK(LootSync::PerPlayerHolder(bob, HOME_CHEST, false));

	alice.carried[AMMO_38] = 10;
	alice.Put(f, HOME_CHEST, AMMO_38, 10);
	bob.Take(f, HOME_CHEST, AMMO_38, 6);
	CHECK(alice.loot.Stats().sent == 0);
	CHECK(bob.loot.Stats().sent == 0);
	CHECK(bob.loot.Stats().emptiedSent == 0);
	alice.Receive(f);
	bob.Receive(f);
	CHECK(alice.In(HOME_CHEST, AMMO_38) == 16);  // her stash and her roll, as she left them
	CHECK(bob.In(HOME_CHEST, AMMO_38) == 0);     // his roll, taken
	CHECK(alice.Carried(AMMO_38) + alice.In(HOME_CHEST, AMMO_38) == 16);  // nothing lost, nothing had twice in either game
	CHECK(bob.Carried(AMMO_38) + bob.In(HOME_CHEST, AMMO_38) == 6);

	// What a build reports anyway is left out in both games alike.
	alice.SendRaw(f, HOME_CHEST, AMMO_38, 5);
	bob.SendRaw(f, HOME_CHEST, AMMO_38, -6);
	alice.Receive(f);
	bob.Receive(f);
	CHECK(alice.In(HOME_CHEST, AMMO_38) == 16);
	CHECK(bob.In(HOME_CHEST, AMMO_38) == 0);
}

// A session played without the rule and hosted again with it (the session file, a save from before): what the session holds
// of the chest from before is left out of a joiner's game, and the new session's moves are each player's own. And back:
// turned off again, what was left out isn't brought back (done, not held), and the chest is shared from there on.
TEST("loot sync: a session saved without per-player loot and hosted again with it: its old chest moves are left out, and none come back after")
{
	const TestServer::TempSessionFile file;
	Game                  alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	{
		Fixture f{ HostedWith(false, file.path.string()) };
		TwoAtTheChest(f, alice, bob);
		bob.Take(f, CHEST_REF, AMMO_38, 30);
		alice.Receive(f);
		CHECK(alice.In(CHEST_REF, AMMO_38) == 20);  // shared, as before the rule
	}  // stopping saves the session

	// A third player, new to the session, joins it hosted with per-player loot: the old take is in the world state, left out.
	Game carol{ 3, 0xCA401 };
	Describe(carol);
	carol.holders[CHEST_REF][AMMO_38] = 50;
	{
		Fixture f{ HostedWith(true, file.path.string()) };
		carol.Join(f, "P");
		CHECK(carol.PerPlayerLoot());
		carol.Receive(f);
		CHECK(carol.In(CHEST_REF, AMMO_38) == 50);
		CHECK(carol.LeftOut() >= 1);
		carol.Take(f, CHEST_REF, AMMO_38, 5);
		CHECK(carol.loot.Stats().sent == 0);
		carol.Disconnect(f);
	}

	// Hosted again without it: the chest is shared again, and nothing carol's game left out comes back into it.
	{
		Fixture f{ HostedWith(false, file.path.string()) };
		carol.Join(f, "P");
		CHECK(!carol.PerPlayerLoot());
		carol.Receive(f);
		CHECK(carol.In(CHEST_REF, AMMO_38) == 45);
	}
}

namespace
{
	// One game's facts about a holder, as the classification may meet them, and how many of its own facts it was asked.
	struct OneHolder final : LootSync::World
	{
		LootScope::HolderFacts facts;
		StorageView::Keeper    keeper = StorageView::Keeper::kNone;
		bool                   rule = true;
		int                    reads = 0;

		bool                   Loaded(std::uint32_t) override { return true; }
		LootScope::HolderFacts Holder(std::uint32_t) override
		{
			++reads;
			return facts;
		}
		LootScope::ItemFacts Item(std::uint32_t) override { return { .kind = Item::kAmmo }; }
		bool                 QuestAlias(std::uint32_t, std::uint32_t) override { return false; }
		void                 Apply(const Protocol::ContainerChange&) override {}
		StorageView::Keeper  Keeper(std::uint32_t) override { return keeper; }
		bool                 PerPlayerLoot() override { return rule; }
	};
}

namespace
{
	// The host's game with one chest of its own, and what it was told of the corrections made there (LootSync::Loot::Correct).
	struct HostsChest final : LootSync::World
	{
		std::int64_t                     held = 9;
		bool                             here = true;
		bool                             takesIn = true;  // false: the engine puts nothing in
		LootScope::Item                  kind = LootScope::Item::kAid;
		std::vector<LootSync::Corrected> told;

		bool                         Loaded(std::uint32_t) override { return here; }
		LootScope::HolderFacts       Holder(std::uint32_t) override { return { .kind = Holder::kContainer, .storage = true }; }
		LootScope::ItemFacts         Item(std::uint32_t) override { return { .kind = kind }; }
		bool                         QuestAlias(std::uint32_t, std::uint32_t) override { return false; }
		std::vector<LootSync::Stack> Stacks(std::uint32_t) override { return { { AMMO_38, static_cast<std::int32_t>(held), false } }; }
		StorageView::Keeper          Keeper(std::uint32_t) override { return StorageView::Keeper::kUs; }
		bool                         PileBack(std::uint32_t) override { return true; }
		void                         Corrected(const LootSync::Corrected& a_told) override { told.push_back(a_told); }
		void                         Apply(const Protocol::ContainerChange& a_change) override
		{
			if (takesIn) {
				held = (std::max)(held + a_change.count, std::int64_t{ 0 });
			}
		}
	};
}

// The stash's count has a correction as done from the moment it is asked for, so what becomes of it has to be known.
TEST("loot sync: what became of a correction of the shared pile is told: in, waiting and in later, not in, short, or left out")
{
	using What = LootSync::Corrected::What;
	const Protocol::ContainerChange five{ CHEST_REF, AMMO_38, 5 };
	{
		HostsChest     world;
		LootSync::Loot loot;
		loot.Correct(five, world);
		CHECK(world.told.size() == 1);
		CHECK(world.told.back().what == What::kIn);
		CHECK(world.told.back().before == 9);
		CHECK(world.told.back().after == 14);
		CHECK(world.told.back().Whole());
	}
	{
		// Not in our loaded world: told once as it is held, not at every try, and again as it goes in.
		HostsChest world;
		world.here = false;
		LootSync::Loot loot;
		loot.Correct(five, world);
		loot.Retry(CHEST_REF, world);
		loot.Retry(CHEST_REF, world);
		CHECK(world.told.size() == 1);
		CHECK(world.told.back().what == What::kWaits);
		CHECK(!world.told.back().reachable);
		CHECK(world.held == 9);
		world.here = true;
		loot.Retry(CHEST_REF, world);
		CHECK(world.told.size() == 2);
		CHECK(world.told.back().Whole());
		CHECK(world.held == 14);
		CHECK(loot.Waiting().empty());
	}
	{
		HostsChest world;
		world.takesIn = false;
		LootSync::Loot loot;
		loot.Correct(five, world);
		CHECK(world.told.size() == 1);
		CHECK(world.told.back().what == What::kIn);
		CHECK(!world.told.back().Whole());
	}
	{
		HostsChest     world;
		LootSync::Loot loot;
		loot.Correct({ CHEST_REF, AMMO_38, -12 }, world);
		CHECK(world.told.size() == 1);
		CHECK(world.told.back().after == 0);
		CHECK(!world.told.back().Whole());  // nine of the twelve
	}
	{
		HostsChest world;
		world.kind = Item::kWeapon;
		LootSync::Loot loot;
		loot.Correct(five, world);
		CHECK(world.told.size() == 1);
		CHECK(world.told.back().what == What::kLeftOut);
		CHECK(world.told.back().scope == Scope::kWeaponArmor);
		CHECK(world.held == 9);
	}
}

// The one judge both ends use (LootSync::PerPlayerHolder): a container whose own facts differ between two games of a session
// (owned in one save only, a settlement claimed in one, the host's scan listing it or not yet) is judged the same in both,
// by what the session tells every game alike: who keeps it, and whether a player built it.
TEST("loot sync: under per-player loot, two games whose own facts of a container differ judge it the same, by what the session says of it")
{
	using StorageView::Keeper;
	// What one game reads of its save and the other of its own: the first is storage (owned, or in a settlement its
	// player owns), the second a roll of loot; a corpse in one and a chest in the other (another mod's form); alive in one.
	const std::array<std::pair<HolderFacts, HolderFacts>, 4> differing{ {
		{ { .kind = Holder::kContainer, .storage = true }, { .kind = Holder::kContainer } },
		{ { .kind = Holder::kContainer, .workshop = true }, { .kind = Holder::kContainer, .storage = true } },
		{ { .kind = Holder::kActor, .alive = false }, { .kind = Holder::kContainer, .storage = true } },
		{ { .kind = Holder::kActor, .alive = true }, { .kind = Holder::kActor, .alive = false, .knownDead = true } },
	} };
	// What the session says, as each game hears it: nobody keeps it (in both), or the keeper's game keeps it and the other
	// views it.
	const std::array<std::pair<Keeper, Keeper>, 3> keepers{ { { Keeper::kNone, Keeper::kNone }, { Keeper::kUs, Keeper::kFriend }, { Keeper::kFriend, Keeper::kUs } } };
	for (const auto& [here, there] : differing) {
		for (const auto& [keptHere, keptThere] : keepers) {
			for (const bool built : { false, true }) {
				OneHolder one, other;
				one.facts = here;
				other.facts = there;
				one.keeper = keptHere;
				other.keeper = keptThere;
				const bool judged = LootSync::PerPlayerHolder(one, CHEST_REF, built);
				CHECK(judged == LootSync::PerPlayerHolder(other, CHEST_REF, built));
				CHECK(judged == (keptHere == Keeper::kNone && !built));  // each player's own unless kept or built
				CHECK(one.reads == 0);  // nothing a game reads of its own save
				CHECK(other.reads == 0);
			}
		}
	}
	// With the rule off nothing is each player's own, and nothing is read for it.
	OneHolder off;
	off.rule = false;
	CHECK(!LootSync::PerPlayerHolder(off, CHEST_REF, false));
	CHECK(off.reads == 0);
}

// A friend's change is judged only once the holder is here and ready for it: until then it waits, unread and not left out,
// rule on or off (judged while its cell isn't here, it would be dropped for good by what our game can't read yet).
TEST("loot sync: a friend's change at a chest not here waits unjudged, nothing read of it, with per-player loot on or off")
{
	for (const bool on : { false, true }) {
		Fixture f{ HostedWith(on) };
		Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
		TwoAtTheChest(f, alice, bob);
		alice.away.insert(CHEST_REF);
		const auto reads = alice.holderReads;
		bob.SendRaw(f, CHEST_REF, AMMO_38, -10);
		alice.Receive(f);
		alice.Wait(f, std::chrono::seconds{ 1 });
		CHECK(alice.loot.Waiting().size() == 1);
		CHECK(alice.holderReads == reads);  // nothing read of a holder that isn't here
		CHECK(alice.LeftOut() == 0);

		// Here, but not ready for item work (an actor the engine is still making): it waits on.
		alice.away.erase(CHEST_REF);
		alice.busy.insert(CHEST_REF);
		alice.Wait(f, std::chrono::seconds{ 1 });
		CHECK(alice.loot.Waiting().size() == 1);
		CHECK(alice.loot.Stats().notReady >= 1);
		CHECK(alice.holderReads == reads);
		CHECK(alice.LeftOut() == 0);

		// Ready: judged now. With the rule on it is left out; off, it goes in.
		alice.busy.erase(CHEST_REF);
		alice.Wait(f, std::chrono::seconds{ 1 });
		CHECK(alice.loot.Waiting().empty());
		CHECK(alice.In(CHEST_REF, AMMO_38) == (on ? 50 : 40));
		CHECK(alice.loot.KeptApplied(Scope::kPerPlayer) == (on ? 1u : 0u));
		CHECK((alice.holderReads == reads) == on);  // under the rule the chest's own facts are never asked
	}
}

// The rule is the session's: kept while a moment disconnected, gone once our game leaves the session. A move made while
// loading into another host's session, before its welcome, is not judged by the old one's rule.
TEST("loot sync: the session's per-player loot holds through a moment disconnected, and ends as our game leaves the session")
{
	LootSync::SessionRule rule;
	CHECK(!rule.PerPlayerLoot());
	rule.OnWelcome(true);
	CHECK(rule.PerPlayerLoot());
	rule.OnSessionLeft();
	CHECK(!rule.PerPlayerLoot());
	rule.OnWelcome(true);
	rule.OnWelcome(false);  // the next session's welcome says
	CHECK(!rule.PerPlayerLoot());

	Fixture f{ HostedWith(true) };
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	TwoAtTheChest(f, alice, bob);
	alice.Disconnect(f);  // a moment disconnected: still the session's rule
	CHECK(alice.PerPlayerLoot());
	const std::array<LootSync::Move, 1> before{ { { CHEST_REF, AMMO_38, -5 } } };
	CHECK(alice.loot.Report(before, alice).empty());
	CHECK(alice.loot.KeptSent(Scope::kPerPlayer) == 1);

	alice.Join(f, "P");  // back in the session
	CHECK(alice.PerPlayerLoot());
	alice.LeaveSession(f);  // she left: on her way to another host's session
	CHECK(!alice.PerPlayerLoot());
	const std::array<LootSync::Move, 1> after{ { { CHEST_REF, AMMO_38, -5 } } };
	CHECK(!alice.loot.Report(after, alice).empty());  // loot as out of any rule, not kept by the old session's
	CHECK(alice.loot.KeptSent(Scope::kPerPlayer) == 1);
}

TEST("loot scope: a catch-up's pickups take loose loot out of our world, but not a weapon or armor")
{
	CHECK(!CatchUpTakes(Item::kWeapon));
	CHECK(!CatchUpTakes(Item::kArmor));
	for (const auto kind : { Item::kMisc, Item::kAmmo, Item::kAid, Item::kIngredient, Item::kComponent }) {
		CHECK(CatchUpTakes(kind));
		CHECK(OfPickup(ItemFacts{ .kind = kind }) == Scope::kShared);  // still shared, live and in a catch-up
	}
	CHECK(OfPickup(ItemFacts{ .kind = Item::kArmor }) == Scope::kShared);  // a live pickup still takes it
}
