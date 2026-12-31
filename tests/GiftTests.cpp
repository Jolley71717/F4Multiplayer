// Giving weapons and armor through a container (the host's bContainerGifts), against a real server: GiftGame.h plays
// each game with the plugin's own GiftBook::Client and DropBook::Record in it. Every test counts the items of a class
// across the session's worlds and what lies in the session, with every menu closed and every packet read: whatever is
// raced, reloaded, cut off, late, forged or replayed, an item given is never made twice and never lost, but for the one
// case the install guide names (a giver's save from before the put, loaded after a friend took it).

#include "GiftGame.h"

#include "DropStore.h"
#include "SessionFile.h"

#include <cstring>
#include <fstream>
#include <iterator>

using namespace GiftTest;
using namespace std::chrono_literals;

namespace
{
	using GiftBook::ClassOf;
	using GiftBook::Notice;

	constexpr std::uint64_t ALICE_ID = 0x0000'A11C'E000'0001;
	constexpr std::uint64_t BOB_ID = 0x0000'B0B0'0000'0002;
	constexpr std::uint64_t CAROL_ID = 0x0000'C0C0'0000'0003;

	Server::Options Gifts(bool a_on = true)
	{
		Server::Options options;
		options.rules.containerGifts = a_on;
		return options;
	}

	// Every game reads what the server sent it, a few times over, so what one sends reaches the others and back.
	void SettleAll(Fixture& a_f, std::initializer_list<Game*> a_games)
	{
		for (int round = 0; round < 3; ++round) {
			for (auto* game : a_games) {
				game->Receive(a_f);
			}
		}
	}

	// The items of a_class in every world, and lying in the session as a_seenBy heard (every menu closed: no copy counted).
	std::int64_t Total(const GiftBook::Class& a_class, std::initializer_list<const Game*> a_games, const Game& a_seenBy)
	{
		std::int64_t n = a_seenBy.Lying(a_class);
		for (const auto* game : a_games) {
			n += game->Holds(a_class);
		}
		return n;
	}

	// Alice's gun put in the chest and given: it lies in the session (Alice's menu closed again). Its drop ID.
	std::uint32_t GiveGun(Fixture& a_f, Game& a_alice, std::initializer_list<Game*> a_all, const GiftBook::Stack& a_gun = Gun())
	{
		a_alice.Give(PLAYER, a_gun);
		a_alice.Open(a_f, CHEST);
		REQUIRE(a_alice.Put(a_f, CHEST, ClassOf(a_gun)));
		a_alice.Receive(a_f);  // the offer: the gun is her copy of the gift now
		a_alice.Close(a_f);
		SettleAll(a_f, a_all);
		std::uint32_t id = 0;
		for (const auto& [dropId, drop] : a_alice.gifts.Lying()) {
			if (GiftBook::ClassOf(StackOf(drop)) == ClassOf(a_gun) && dropId > id) {
				id = dropId;
			}
		}
		REQUIRE(id != 0);
		return id;
	}

	// a_game opens the chest, takes the gift's copy and reads the answer; the menu closes again.
	void TakeGift(Fixture& a_f, Game& a_game, const GiftBook::Class& a_class, std::initializer_list<Game*> a_all)
	{
		a_game.Open(a_f, CHEST);
		REQUIRE(a_game.gifts.Copies() >= 1);
		REQUIRE(a_game.Take(a_f, CHEST, a_class));
		SettleAll(a_f, a_all);
		a_game.Close(a_f);
	}

	void Send(Fixture& a_f, const Game& a_game, std::vector<std::uint8_t> a_packet)
	{
		a_f.fake->Deliver(a_game.peer, std::move(a_packet));
	}

	std::vector<std::uint8_t> Claim(std::uint32_t a_dropId, Protocol::DropClaim a_op)
	{
		return Protocol::Encode(Protocol::ClaimDrop{ a_dropId, a_op });
	}

	// What a game counts going wrong stayed at nothing (a test of one of them checks it on its own).
	void NoFailures(const Game& a_game)
	{
		const auto& s = a_game.gifts.Counters();
		CHECK(s.copyMissing == 0);
		CHECK(s.unheld == 0);
		CHECK(s.unsignaled == 0);
		CHECK(s.giveFailed == 0);
		CHECK(s.takenBack == 0);
		CHECK(s.dupRisk == 0);
		CHECK(s.overflow == 0);
		CHECK(s.notGear == 0);
		CHECK(s.addUndone == 0);
	}

	void NoFailures(std::initializer_list<const Game*> a_games)
	{
		for (const auto* game : a_games) {
			NoFailures(*game);
		}
	}

	// The items of a_base, whatever their class, in every world and lying in the session as a_seenBy heard.
	std::int64_t TotalBase(std::uint32_t a_base, std::initializer_list<const Game*> a_games, const Game& a_seenBy)
	{
		std::int64_t n = std::ranges::count_if(a_seenBy.gifts.Lying(), [&](const auto& a_entry) { return a_entry.second.base == a_base; });
		for (const auto* game : a_games) {
			n += game->HoldsBase(a_base);
		}
		return n;
	}
}

// ---- give and take ---------------------------------------------------------------------------------------------

TEST("gifts: a gun put in a chest lies there for a friend, who takes it once, and the giver's chest shows it go")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	const auto aliceId = alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	CHECK(alice.rule);
	const auto gun = ClassOf(Gun());
	alice.Give(PLAYER, Gun());
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);

	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	CHECK(alice.gifts.Puts() == 1);
	CHECK(bob.Lying(gun) == 0);
	alice.Receive(f);  // the offer: her gun stays on screen as her copy of the gift
	CHECK(alice.In(CHEST, gun) == 1);
	CHECK(alice.gifts.Copies() == 1);
	CHECK(alice.Noticed(Notice::kGiven) == 1);
	SettleAll(f, { &alice, &bob });
	REQUIRE(bob.Lying(gun) == 1);
	const auto drop = bob.gifts.Lying().begin()->second;
	CHECK(drop.ownerId == aliceId);
	CHECK(drop.holder == CHEST);
	CHECK(drop.name == "Old Reliable");
	CHECK(drop.mods == Gun().mods);

	// Bob's copy of the chest shows it; he takes it while Alice still looks.
	bob.Open(f, CHEST);
	CHECK(bob.In(CHEST, gun) == 1);
	REQUIRE(bob.Take(f, CHEST, gun));
	CHECK(bob.Carried(gun) == 0);  // held back until the server says
	CHECK(bob.gifts.Claiming(drop.dropId));
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	CHECK(bob.addsToPlayer == 1);
	CHECK(bob.gifts.Counters().received == 1);
	CHECK(alice.In(CHEST, gun) == 0);  // gone from her chest as she watched
	CHECK(alice.gifts.Copies() == 0);
	CHECK(alice.Lying(gun) == 0);
	bob.Close(f);
	alice.Close(f);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);

	// Neither a second take nor a second look makes another.
	bob.Open(f, CHEST);
	CHECK(bob.gifts.Copies() == 0);
	bob.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: the quick list shows a gift and it is taken from there once, and a look at any other chest reads nothing")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());

	// Nothing given yet: no inventory is read, and nothing is viewed.
	auto read = bob.stacksRead;
	CHECK(!bob.Look(f, CHEST));
	CHECK(bob.stacksRead == read);

	GiveGun(f, alice, { &alice, &bob });

	// A chest no gift lies in, and a workbench: the same.
	read = bob.stacksRead;
	CHECK(!bob.Look(f, CHEST + 1));
	CHECK(!bob.Look(f, BENCH));
	CHECK(bob.stacksRead == read);

	// The chest shows it, and it is gone again as Bob looks away: no copy is left.
	REQUIRE(bob.Look(f, CHEST));
	CHECK(bob.gifts.Copies() == 1);
	CHECK(bob.HoldsBase(GUN) == 1);
	bob.Close(f);
	CHECK(bob.HoldsBase(GUN) == 0);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);

	// Both take it from the list: the first gets it, the other gets none.
	REQUIRE(bob.Look(f, CHEST));
	REQUIRE(alice.Look(f, CHEST));
	REQUIRE(bob.Take(f, CHEST, gun));
	REQUIRE(alice.Take(f, CHEST, gun));
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	alice.Close(f);
	CHECK(bob.Carried(gun) == 1);
	CHECK(alice.Carried(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a player who travels with the quick list up leaves no copy behind, and what they took is theirs once")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	GiveGun(f, alice, { &alice, &bob });

	// The chest is out of memory before the view closes: the copy in it goes as soon as it is back, before any look counts it.
	REQUIRE(bob.Look(f, CHEST));
	CHECK(bob.HoldsBase(GUN) == 1);
	bob.away.insert(CHEST);
	bob.Close(f);
	CHECK(bob.gifts.Counters().strays == 1);
	bob.gifts.Frame();
	CHECK(bob.gifts.Counters().straysOut == 0);
	bob.away.erase(CHEST);
	bob.gifts.Frame();
	CHECK(bob.gifts.Counters().straysOut == 1);
	CHECK(bob.HoldsBase(GUN) == 0);
	REQUIRE(bob.Look(f, CHEST));
	CHECK(bob.HoldsBase(GUN) == 1);

	// Taken, and gone from there at once: the take is asked for all the same.
	REQUIRE(bob.Take(f, CHEST, gun, false));
	bob.away.insert(CHEST);
	bob.Close(f);
	SettleAll(f, { &alice, &bob });
	bob.away.erase(CHEST);
	bob.gifts.Frame();
	CHECK(bob.Carried(gun) == 1);
	CHECK(bob.HoldsBase(GUN) == 1);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a copy that left a chest out of memory is never paid for with the chest's own gun")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	bob.Give(CHEST, Gun());
	GiveGun(f, alice, { &alice, &bob });
	REQUIRE(bob.Look(f, CHEST));
	REQUIRE(bob.HoldsBase(GUN) == 2);
	bob.away.insert(CHEST);
	bob.Close(f);
	REQUIRE(bob.gifts.Counters().strays == 1);
	REQUIRE(bob.ScriptMove(CHEST, NPC, gun));  // with no view of ours to see it
	bob.away.erase(CHEST);
	bob.gifts.Frame();
	CHECK(bob.In(CHEST, gun) == 1);
	CHECK(bob.gifts.Counters().straysOut == 0);
	CHECK(bob.gifts.Counters().copyMissing == 1);
}

TEST("gifts: our player and a companion take two kinds of one gun in the same frame, and each has their own")
{
	auto other = Gun();
	other.mods.clear();
	REQUIRE(ClassOf(other) != ClassOf(Gun()));
	for (const bool swap : { false, true }) {  // whichever of the two is looked at first
		Fixture    f{ Gifts() };
		Game       alice{ 1, ALICE_ID };
		Game       bob{ 2, BOB_ID };
		alice.Join(f, "Alice");
		bob.Join(f, "Bob");
		const auto mine = ClassOf(swap ? other : Gun());
		const auto theirs = ClassOf(swap ? Gun() : other);
		GiveGun(f, alice, { &alice, &bob });
		GiveGun(f, alice, { &alice, &bob }, other);
		REQUIRE(bob.Look(f, CHEST));
		REQUIRE(bob.HoldsBase(GUN) == 2);
		REQUIRE(bob.Take(f, CHEST, mine, false));
		REQUIRE(bob.ScriptMove(CHEST, NPC, theirs));
		bob.gifts.MovedAway(CHEST, GUN, 1);
		SettleAll(f, { &alice, &bob });
		bob.Close(f);
		CHECK(bob.Carried(mine) == 1);
		CHECK(bob.Carried(theirs) == 0);
		CHECK(bob.In(NPC, theirs) == 1);
		CHECK(bob.gifts.Counters().taken == 1);
		CHECK(bob.gifts.Counters().takenByNpc == 1);
		CHECK(alice.gifts.Lying().empty());
		NoFailures({ &alice, &bob });
	}
}

TEST("gifts: a companion who loots the chest our player looks at has the gift, once, and it lies there no more")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	bob.Give(CHEST, Gun());  // and one of the chest's own, of the same kind
	const auto id = GiveGun(f, alice, { &alice, &bob });
	REQUIRE(bob.Look(f, CHEST));
	REQUIRE(bob.HoldsBase(GUN) == 2);
	for (int i = 0; i < 2; ++i) {
		REQUIRE(bob.ScriptMove(CHEST, NPC, gun));
		bob.gifts.MovedAway(CHEST, GUN, 1);
	}
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.In(NPC, gun) == 2);
	CHECK(bob.HoldsBase(GUN) == 2);
	CHECK(bob.Carried(gun) == 0);
	CHECK(bob.gifts.Counters().takenByNpc == 1);
	CHECK(!alice.gifts.Lying().contains(id));
	CHECK(!bob.gifts.Lying().contains(id));
	CHECK(!bob.Look(f, CHEST));
	NoFailures({ &alice, &bob });
}

TEST("gifts: the chest a player looks at and then opens gives what they put in, and looking away before the answer keeps their take")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	GiveGun(f, alice, { &alice, &bob });

	// The menu opens on the chest the list showed: the same view, and a second gun put in is given.
	const auto second = Gun("Second");
	bob.Give(PLAYER, second);
	REQUIRE(bob.Look(f, CHEST));
	bob.Open(f, CHEST);
	CHECK(bob.gifts.Copies() == 1);
	REQUIRE(bob.Put(f, CHEST, ClassOf(second)));
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(alice.Lying(ClassOf(second)) == 1);
	CHECK(Total(ClassOf(second), { &alice, &bob }, alice) == 1);

	// Taken from the list, and the list gone before the server answered.
	REQUIRE(bob.Look(f, CHEST));
	REQUIRE(bob.Take(f, CHEST, gun));
	bob.Close(f);
	CHECK(bob.Carried(gun) == 0);  // held back until it is granted
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	CHECK(bob.HoldsBase(GUN) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: the giver sees their own gift in the chest and can take it back, through the server like anyone")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob });
	CHECK(alice.Holds(gun) == 0);  // out of her world: it lies in the session
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);

	alice.Open(f, CHEST);
	CHECK(alice.gifts.Shows(id));
	REQUIRE(alice.Take(f, CHEST, gun));
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	CHECK(alice.Carried(gun) == 1);
	CHECK(bob.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);

	// Taken back before the menu closed: her copy is the gift, and her take of it is a claim like Bob's would be.
	const auto again = GiveGun(f, alice, { &alice, &bob });
	alice.Open(f, CHEST);
	REQUIRE(alice.Take(f, CHEST, gun));
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	CHECK(alice.Carried(gun) == 2);  // (GiveGun gave her another)
	CHECK(!bob.gifts.Lying().contains(again));
	CHECK(Total(gun, { &alice, &bob }, bob) == 2);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a giver takes home all they gave, from no chest's menu, and a friend's own gift stays")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto first = ClassOf(Gun("First"));
	const auto second = ClassOf(Gun("Second"));
	const auto bobs = ClassOf(Gun("Bob's"));
	GiveGun(f, alice, { &alice, &bob }, Gun("First"));
	GiveGun(f, alice, { &alice, &bob }, Gun("Second"));
	GiveGun(f, bob, { &alice, &bob }, Gun("Bob's"));
	CHECK(alice.gifts.Own().size() == 2);
	CHECK(bob.gifts.Own().size() == 1);

	alice.gifts.TakeHome();
	CHECK(alice.Carried(first) == 0);  // the server's to say
	CHECK(alice.gifts.Own().empty());  // and no more to ask for meanwhile
	alice.gifts.TakeHome();            // pressed again
	SettleAll(f, { &alice, &bob });
	CHECK(alice.Carried(first) == 1);
	CHECK(alice.Carried(second) == 1);
	CHECK(alice.Lying(bobs) == 1);
	CHECK((alice.home == std::vector<std::size_t>{ 2 }));
	for (const auto& gun : { first, second, bobs }) {
		CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	}
	NoFailures({ &alice, &bob });
}

TEST("gifts: a giver takes home while a friend takes one of them: it is one player's, and the giver is told what came")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto first = ClassOf(Gun("First"));
	const auto second = ClassOf(Gun("Second"));
	GiveGun(f, alice, { &alice, &bob }, Gun("First"));
	GiveGun(f, alice, { &alice, &bob }, Gun("Second"));
	bob.Open(f, CHEST);
	REQUIRE(bob.Take(f, CHEST, first));  // his claim reaches the server first
	Sync(f, bob.peer);
	alice.gifts.TakeHome();
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Carried(first) == 1);
	CHECK(alice.Carried(first) == 0);
	CHECK(alice.Carried(second) == 1);
	CHECK((alice.home == std::vector<std::size_t>{ 1 }));
	CHECK(Total(first, { &alice, &bob }, alice) == 1);
	CHECK(Total(second, { &alice, &bob }, alice) == 1);
}

TEST("gifts: a giver takes home with the chest open before them: its copy goes and the gun comes once")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	GiveGun(f, alice, { &alice, &bob });
	alice.Open(f, CHEST);
	REQUIRE(alice.In(CHEST, gun) == 1);
	alice.gifts.TakeHome();
	CHECK(alice.In(CHEST, gun) == 0);
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.Carried(gun) == 1);
	CHECK((alice.home == std::vector<std::size_t>{ 1 }));
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a load or a lost link while the gifts come home leaves each in one place")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	GiveGun(f, alice, { &alice, &bob });
	const auto save = alice.SaveGame(f);
	alice.gifts.TakeHome();
	alice.Frame(f);
	alice.LoadGame(f, save);
	SettleAll(f, { &alice, &bob });
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	CHECK(alice.home.empty());

	// Asked again, and the link goes with the answer on its way.
	if (alice.Carried(gun) == 0) {
		alice.gifts.TakeHome();
		alice.Frame(f);
		alice.Disconnect(f);
		alice.Join(f, "Alice");
		SettleAll(f, { &alice, &bob });
		alice.gifts.TakeHome();
		SettleAll(f, { &alice, &bob });
	}
	CHECK(alice.Carried(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
}

TEST("gifts: more gifts than can wait for an answer at once all come home")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	alice.Join(f, "Alice");
	const std::size_t many = GiftBook::MAX_CLAIMS + 7;
	for (std::size_t i = 0; i < many; ++i) {
		GiveGun(f, alice, { &alice }, Gun("Gun " + std::to_string(i)));
	}
	CHECK(alice.gifts.Own().size() == many);
	alice.gifts.TakeHome();
	for (int i = 0; i < 40 && alice.home.empty(); ++i) {
		alice.Wait(f, 1s);
		alice.Receive(f);
	}
	CHECK((alice.home == std::vector<std::size_t>{ many }));
	CHECK(alice.gifts.Lying().empty());
	CHECK(alice.InBase(PLAYER, GUN) == static_cast<std::int64_t>(many));
}

TEST("gifts: an item taken back before its offer came was never given, and one whose menu closed first leaves the chest")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	REQUIRE(alice.Take(f, CHEST, gun));  // straight back, before the server answered
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	CHECK(alice.Carried(gun) == 1);
	CHECK(alice.gifts.Counters().kept == 1);
	CHECK(bob.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	CHECK(alice.Noticed(Notice::kGiven) == 0);

	// Put and the menu closed before the offer: the offer takes it out of the chest, and it lies in the session.
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	CHECK(alice.gifts.Puts() == 1);
	alice.Close(f);
	CHECK(alice.In(CHEST, gun) == 1);  // until the offer
	SettleAll(f, { &alice, &bob });
	CHECK(alice.In(CHEST, gun) == 0);
	CHECK(bob.Lying(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: two friends taking one gift at once: the server's first gets it, the other's take is undone with a notice")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	Game       carol{ 3, CAROL_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	carol.Join(f, "Carol");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob, &carol });
	bob.Open(f, CHEST);
	carol.Open(f, CHEST);
	REQUIRE(bob.gifts.Shows(id));
	REQUIRE(carol.gifts.Shows(id));
	REQUIRE(bob.Take(f, CHEST, gun));
	REQUIRE(carol.Take(f, CHEST, gun));
	CHECK(bob.Carried(gun) + carol.Carried(gun) == 0);
	SettleAll(f, { &alice, &bob, &carol });
	bob.Close(f);
	carol.Close(f);
	CHECK(bob.Carried(gun) == 1);
	CHECK(carol.Carried(gun) == 0);
	CHECK(carol.Noticed(Notice::kTakenFirst) == 1);
	CHECK(carol.gifts.Counters().takenFirst == 1);
	CHECK(carol.gifts.Claims() == 0);
	CHECK(carol.addsToPlayer == 0);
	CHECK(Total(gun, { &alice, &bob, &carol }, carol) == 1);
	NoFailures({ &alice, &bob, &carol });
}

// ---- reloads ---------------------------------------------------------------------------------------------------

TEST("gifts: a taker's save from before the take puts the gift back in the chest for anyone; one from after keeps it")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob });
	const auto before = bob.SaveGame(f);
	TakeGift(f, bob, gun, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	const auto after = bob.SaveGame(f);

	bob.LoadGame(f, before);
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Carried(gun) == 0);
	CHECK(bob.gifts.Lying().contains(id));
	CHECK(alice.gifts.Lying().contains(id));
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);

	// Taken again, then the save from after the first take: the record says Bob's world holds the take it made then.
	TakeGift(f, bob, gun, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	bob.LoadGame(f, after);
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	CHECK(!alice.gifts.Lying().contains(id));
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	CHECK(!f.Logged("someone else holds too"));
	NoFailures({ &alice, &bob });
}

TEST("gifts: a giver's save from before the put takes the gift back out of the session")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	alice.Give(PLAYER, Gun());
	const auto before = alice.SaveGame(f);
	alice.inventories.clear();  // (GiveGun gives her the gun again)
	const auto id = GiveGun(f, alice, { &alice, &bob });
	const auto after = alice.SaveGame(f);
	bob.Open(f, CHEST);  // Bob watches the chest
	REQUIRE(bob.gifts.Shows(id));

	alice.LoadGame(f, before);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.Carried(gun) == 1);
	CHECK(!bob.gifts.Lying().contains(id));
	CHECK(bob.In(CHEST, gun) == 0);  // his copy left his chest as he watched
	bob.Close(f);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);

	// Her save from after the put: the gun left her world in it, so it lies there again.
	alice.LoadGame(f, after);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.Holds(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

// Found on the rig: a host who started over as a fresh character (no save loaded) was offered again the gifts their old
// character had taken, so each was in the old character's saves and in the chest (4 items became 6). A new character's
// world never had them; the old character's own save from before the take still lacks them, and gets them back.
TEST("gifts: a player who starts over as a new character gets back none of the old one's takes, and keeps its gifts lying; its older save still does")
{
	for (const bool newGame : { false, true }) {  // a coc character from the main menu (the same engine ID), a new game
		Fixture    f{ Gifts() };
		Game       alice{ 1, ALICE_ID };
		Game       bob{ 2, BOB_ID };
		alice.Join(f, "Alice");
		bob.Join(f, "Bob");
		const auto gun = ClassOf(Gun());
		const auto spare = Gun("Spare");
		const auto spareClass = ClassOf(spare);
		const auto id = GiveGun(f, alice, { &alice, &bob });
		const auto before = bob.SaveGame(f);
		TakeGift(f, bob, gun, { &alice, &bob });
		const auto bobsSpare = GiveGun(f, bob, { &alice, &bob }, spare);  // and Bob gives one, lying there
		const auto after = bob.SaveGame(f);  // his old character's world: Alice's gun in it, his spare gone from it
		CHECK(Total(gun, { &alice, &bob }, alice) == 1);
		CHECK(Total(spareClass, { &alice, &bob }, alice) == 1);

		bob.Disconnect(f);
		bob.StartOver(newGame);
		bob.Join(f, "Bob");
		SettleAll(f, { &alice, &bob });
		CHECK(!alice.gifts.Lying().contains(id));  // was: lying again (a copy of the one in his old saves)
		CHECK(!bob.gifts.Lying().contains(id));
		CHECK(Total(gun, { &alice, &bob }, alice) == 0);  // it is in the old character's saves alone
		CHECK(alice.gifts.Lying().contains(bobsSpare));  // was: withdrawn into a world that never had it (lost)
		CHECK(Total(spareClass, { &alice, &bob }, alice) == 1);
		CHECK(!f.Logged("someone else holds too"));

		// Back to the old character, its save from after: as it was.
		bob.LoadGame(f, after);
		SettleAll(f, { &alice, &bob });
		CHECK(Total(gun, { &alice, &bob }, alice) == 1);
		CHECK(!alice.gifts.Lying().contains(id));
		CHECK(alice.gifts.Lying().contains(bobsSpare));
		CHECK(Total(spareClass, { &alice, &bob }, alice) == 1);

		// Its save from before the take: the gun isn't in it, so it lies there again for anyone (the reload rule).
		bob.LoadGame(f, before);
		SettleAll(f, { &alice, &bob });
		CHECK(alice.gifts.Lying().contains(id));
		CHECK(Total(gun, { &alice, &bob }, alice) == 1);
		CHECK(!f.Logged("someone else holds too"));
		NoFailures({ &alice, &bob });
	}
}

// The same with the host's server restarting between (the host quit and started over): the session file keeps whose
// world took each gift.
TEST("gifts: a new character after the host's server restarted still gets back none of the old one's takes")
{
	const TempSessionFile file;
	auto                  options = Gifts();
	options.sessionFile = file.path.string();
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	const auto gun = ClassOf(Gun());
	std::uint32_t id = 0;
	Game::Save    before;
	{
		Fixture f{ options };
		alice.Join(f, "Alice");
		bob.Join(f, "Bob");
		id = GiveGun(f, bob, { &alice, &bob });
		before = alice.SaveGame(f);
		TakeGift(f, alice, gun, { &alice, &bob });
		CHECK(alice.Carried(gun) == 1);
		alice.LinkLost();
		bob.LinkLost();
	}  // stopping saves
	alice.StartOver(false);
	{
		Fixture f{ options };
		alice.Join(f, "Alice");
		bob.Join(f, "Bob");
		SettleAll(f, { &alice, &bob });
		CHECK(!bob.gifts.Lying().contains(id));
		CHECK(Total(gun, { &alice, &bob }, bob) == 0);  // in the old character's saves alone
		alice.LoadGame(f, before);
		SettleAll(f, { &alice, &bob });
		CHECK(bob.gifts.Lying().contains(id));
		CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	}
	NoFailures({ &alice, &bob });
}

// The case that can't be put right, as for a dropped item: behind the host's setting, and in the install guide.
TEST("gifts: a giver's save from before the put loaded after a friend took it: both have it, and the server says so")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	alice.Give(PLAYER, Gun());
	const auto before = alice.SaveGame(f);
	alice.inventories.clear();
	GiveGun(f, alice, { &alice, &bob });
	TakeGift(f, bob, gun, { &alice, &bob });
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	alice.LoadGame(f, before);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.Carried(gun) == 1);
	CHECK(bob.Carried(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, bob) == 2);
	CHECK(f.Logged("someone else holds too"));
	NoFailures({ &alice, &bob });
}

// ---- links that go ---------------------------------------------------------------------------------------------

TEST("gifts: a take whose grant was lost with the link lies there again once the taker is back")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	REQUIRE(bob.Take(f, CHEST, gun));  // the claim goes; the grant never reaches Bob's game
	bob.Disconnect(f);
	CHECK(bob.Holds(gun) == 0);  // nothing given back by the link going
	SettleAll(f, { &alice });
	CHECK(!alice.gifts.Lying().contains(id));  // granted to Bob, as the server saw it
	bob.Join(f, "Bob");
	SettleAll(f, { &alice, &bob });
	CHECK(bob.gifts.Lying().contains(id));
	CHECK(alice.gifts.Lying().contains(id));
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	TakeGift(f, bob, gun, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a take whose claim never went still lies there, and the taker's copy leaves with the link")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	REQUIRE(bob.Take(f, CHEST, gun, false));  // no frame before the link goes
	bob.Disconnect(f);
	CHECK(bob.Holds(gun) == 0);
	CHECK(bob.In(CHEST, gun) == 0);
	SettleAll(f, { &alice });
	CHECK(alice.gifts.Lying().contains(id));
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	bob.Join(f, "Bob");
	SettleAll(f, { &alice, &bob });
	CHECK(bob.gifts.Lying().contains(id));
	TakeGift(f, bob, gun, { &alice, &bob });
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a giver's kPlaced lost with the link: their record says it left their world, and it lies there")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	alice.Handle(f, alice.Fetch(f), false);  // the offer: the gun leaves her world, and her kPlaced waits for the frame
	alice.Disconnect(f);
	CHECK(alice.Holds(gun) == 0);
	SettleAll(f, { &bob });
	CHECK(bob.Lying(gun) == 0);  // only an offer: nobody can take it
	CHECK(Total(gun, { &alice, &bob }, bob) == 0);  // nowhere until her record (it waits on the server, saved)
	alice.Join(f, "Alice");
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Lying(gun) == 1);
	CHECK(alice.Lying(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	TakeGift(f, bob, gun, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a giver's offer lost with the link: the item stays in their chest, and the offer goes on their record")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	alice.Disconnect(f);  // before the offer came
	CHECK(alice.In(CHEST, gun) == 1);
	alice.Join(f, "Alice");
	SettleAll(f, { &alice, &bob });
	CHECK(alice.In(CHEST, gun) == 1);
	CHECK(bob.Lying(gun) == 0);
	CHECK(alice.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	// Nothing of it is left on the server: Bob can't take it, and it isn't saved.
	CHECK(alice.gifts.Counters().given == 0);
	NoFailures({ &alice, &bob });
}

// ---- late answers ----------------------------------------------------------------------------------------------

TEST("gifts: a claim asked again before its answer is granted once, and the second answer adds nothing")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	REQUIRE(bob.Take(f, CHEST, gun));
	bob.Wait(f, GiftBook::CLAIM_RETRY + 1s);  // the answer is late: asked again
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.Carried(gun) == 1);
	CHECK(bob.addsToPlayer == 1);
	CHECK(bob.gifts.Claims() == 0);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a grant that comes after the taker loaded a save gives the gift back, and it lies there once")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob });
	const auto before = bob.SaveGame(f);
	bob.Open(f, CHEST);
	REQUIRE(bob.Take(f, CHEST, gun));
	bob.LoadGame(f, before);  // before the grant came
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Holds(gun) == 0);
	CHECK(bob.addsToPlayer == 0);
	CHECK(bob.gifts.Lying().contains(id));
	CHECK(alice.gifts.Lying().contains(id));
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	// And its giving back (if the server heard it before the record) never lays it twice.
	Send(f, bob, Claim(id, Protocol::DropClaim::kGiveBack));
	SettleAll(f, { &alice, &bob });
	CHECK(alice.Lying(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: an offer that comes after the giver stopped waiting for it is kept: the item never left their chest")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	alice.Close(f);
	alice.Wait(f, GiftBook::PUT_FORGET + 1s);
	CHECK(alice.gifts.Puts() == 0);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.gifts.Counters().lateOffers == 1);
	CHECK(alice.In(CHEST, gun) == 1);
	CHECK(bob.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	// The server forgot the offer: a later record of hers changes nothing.
	alice.LoadGame(f, alice.SaveGame(f));
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

// ---- forged and replayed messages ------------------------------------------------------------------------------

TEST("gifts: the server acts only on a player's own moves, once each: others' confirms, keeps and give-backs do nothing")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	Game       carol{ 3, CAROL_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	carol.Join(f, "Carol");
	const auto gun = ClassOf(Gun());

	// Alice's offer: Bob can't say it lies there, nor that it was kept.
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	const auto offers = Decoded(alice.Fetch(f), MT::kDropPlaced, [](auto a_data) { return Protocol::DecodeDroppedItem(a_data); });
	REQUIRE(offers.size() == 1);
	const auto id = offers[0].dropId;
	Send(f, bob, Claim(id, Protocol::DropClaim::kPlaced));
	Send(f, bob, Claim(id, Protocol::DropClaim::kKept));
	Send(f, bob, Claim(id, Protocol::DropClaim::kTake));
	SettleAll(f, { &bob, &carol });
	CHECK(bob.Lying(gun) == 0);
	CHECK(bob.Holds(gun) == 0);
	alice.Handle(f, { Protocol::Encode(offers[0], MT::kDropPlaced) });  // her game has it still: the offer goes through
	alice.Close(f);
	SettleAll(f, { &alice, &bob, &carol });
	REQUIRE(carol.Lying(gun) == 1);

	// Her report again (the same nonce) is the same gift, and her kPlaced again changes nothing.
	Send(f, alice, Protocol::Encode(offers[0], MT::kReportDrop));
	Send(f, alice, Claim(id, Protocol::DropClaim::kPlaced));
	SettleAll(f, { &alice, &bob, &carol });
	CHECK(carol.Lying(gun) == 1);
	CHECK(alice.gifts.Counters().lateOffers == 0);
	CHECK(Total(gun, { &alice, &bob, &carol }, carol) == 1);

	// Bob takes it. His take again, Carol's take, and Carol's give-back of his take do nothing; nor does Alice's keep.
	TakeGift(f, bob, gun, { &alice, &bob, &carol });
	CHECK(bob.Carried(gun) == 1);
	Send(f, bob, Claim(id, Protocol::DropClaim::kTake));
	Send(f, carol, Claim(id, Protocol::DropClaim::kTake));
	Send(f, carol, Claim(id, Protocol::DropClaim::kGiveBack));
	Send(f, alice, Claim(id, Protocol::DropClaim::kKept));
	Send(f, alice, Claim(id, Protocol::DropClaim::kGiveBack));
	SettleAll(f, { &alice, &bob, &carol });
	CHECK(bob.Carried(gun) == 1);
	CHECK(bob.addsToPlayer == 1);
	CHECK(carol.Holds(gun) == 0);
	CHECK(carol.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob, &carol }, carol) == 1);

	// A give-back is the taker's own move, once: after it the gift lies there, and the same again does nothing more.
	// (His game sends it only when the item couldn't go into his inventory.)
	bob.inventories[PLAYER].clear();
	Send(f, bob, Claim(id, Protocol::DropClaim::kGiveBack));
	SettleAll(f, { &alice, &bob, &carol });
	Send(f, bob, Claim(id, Protocol::DropClaim::kGiveBack));
	SettleAll(f, { &alice, &bob, &carol });
	CHECK(carol.Lying(gun) == 1);
	CHECK(alice.Lying(gun) == 1);
	CHECK(Total(gun, { &alice, &bob, &carol }, carol) == 1);
	NoFailures({ &alice, &bob, &carol });
}

TEST("gifts: without the host's rule a gift is refused, and a game with it off reports none")
{
	Fixture    f{ Gifts(false) };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	CHECK(!alice.rule);
	const auto gun = ClassOf(Gun());
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	CHECK(!alice.gifts.Viewing());  // no gift lies in it: the chest isn't watched, nor read, at all
	REQUIRE(alice.Put(f, CHEST, gun));
	alice.Wait(f, 2s);
	CHECK(alice.stacksRead == 0);
	CHECK(alice.gifts.Puts() == 0);
	CHECK(alice.gifts.Counters().reported == 0);
	alice.Close(f);
	CHECK(alice.In(CHEST, gun) == 1);  // in her own copy of the chest, as in 0.9.x

	// A modified game's report anyway is refused (no drop ID), and nobody else hears of it.
	auto item = GiftBook::ItemOf(Gun(), GiftBook::Holder{ CHEST }, { .worldspace = 0x0000003C, .x = -79000.0f, .y = 89000.0f, .z = 7800.0f }, 42);
	Send(f, alice, Protocol::Encode(item, MT::kReportDrop));
	const auto answer = Decoded(alice.Fetch(f), MT::kDropPlaced, [](auto a_data) { return Protocol::DecodeDroppedItem(a_data); });
	REQUIRE(answer.size() == 1);
	CHECK(answer[0].dropId == 0);
	CHECK(Count(bob.Fetch(f), MT::kDropPlaced) == 0);

	// Nor is a gift of two decoded, rule or not: a gift is one item.
	item.count = 2;
	CHECK(!Protocol::DecodeDroppedItem(Protocol::Encode(item, MT::kReportDrop)));
	NoFailures({ &alice, &bob });
}

// A game that took the rule for on (it can't: the welcome says) or a session full: the server keeps nothing, so the item
// stays where it was put, in that player's own copy of the chest.
TEST("gifts: a gift the server refuses stays in the giver's chest, with a notice")
{
	Fixture    f{ Gifts(false) };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	alice.gifts.Welcome(alice.localId, true);
	const auto gun = ClassOf(Gun());
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	CHECK(alice.gifts.Counters().reported == 1);
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	CHECK(alice.gifts.Counters().refused == 1);
	CHECK(alice.gifts.Puts() == 0);
	CHECK(alice.Noticed(Notice::kNotGiven) == 1);
	CHECK(alice.In(CHEST, gun) == 1);
	CHECK(bob.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

// ---- the host leaving ------------------------------------------------------------------------------------------

TEST("gifts: what lies in a chest and a giver's offer waiting for its record outlive the host's server stopping")
{
	const TempSessionFile file;
	auto                  options = Gifts();
	options.sessionFile = file.path.string();
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	const auto spare = Gun("Spare");
	{
		Fixture f{ options };
		alice.Join(f, "Alice");
		bob.Join(f, "Bob");
		GiveGun(f, alice, { &alice, &bob });
		// A second gun's offer whose kPlaced never went: the host quit (its server with it).
		alice.Give(PLAYER, spare);
		alice.Open(f, CHEST);
		REQUIRE(alice.Put(f, CHEST, ClassOf(spare)));
		alice.Handle(f, alice.Fetch(f), false);
		alice.LinkLost();
		bob.LinkLost();
	}  // stopping saves
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->drops.size() == 2);
	CHECK(std::ranges::count(saved->drops, Protocol::DROP_OFFERED, &Protocol::DroppedItem::takerId) == 1);
	{
		std::ifstream       in{ file.path, std::ios::binary };
		std::array<char, 6> header{};
		in.read(header.data(), header.size());
		std::uint16_t version = 0;
		std::memcpy(&version, header.data() + 4, sizeof(version));
		CHECK(version == SessionFile::CHARACTERS);
	}
	const auto gun = ClassOf(Gun());
	const auto spareClass = ClassOf(spare);
	{
		Fixture f{ options };
		alice.Join(f, "Alice");
		bob.Join(f, "Bob");
		SettleAll(f, { &alice, &bob });
		CHECK(bob.Lying(gun) == 1);
		CHECK(bob.Lying(spareClass) == 1);  // her record says it left her world: it lies there now
		CHECK(Total(gun, { &alice, &bob }, bob) == 1);
		CHECK(Total(spareClass, { &alice, &bob }, bob) == 1);
		TakeGift(f, bob, gun, { &alice, &bob });
		TakeGift(f, bob, spareClass, { &alice, &bob });
		CHECK(bob.Carried(gun) == 1);
		CHECK(bob.Carried(spareClass) == 1);
		CHECK(Total(gun, { &alice, &bob }, bob) == 1);
		CHECK(Total(spareClass, { &alice, &bob }, bob) == 1);
	}
	NoFailures({ &alice, &bob });
}

TEST("gifts: a gift lies there while its giver is away, and their return changes nothing")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob });
	alice.Disconnect(f);
	SettleAll(f, { &bob });
	CHECK(bob.gifts.Lying().contains(id));
	TakeGift(f, bob, gun, { &bob });
	CHECK(bob.Carried(gun) == 1);
	alice.Join(f, "Alice");
	SettleAll(f, { &alice, &bob });
	CHECK(alice.Holds(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	CHECK(!f.Logged("someone else holds too"));
	NoFailures({ &alice, &bob });
}

// ---- what is a gift --------------------------------------------------------------------------------------------

TEST("gifts: a workbench, a merchant's chest and a companion aren't gift places, and a quest item or runtime mod is no gift")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	alice.holderFacts[BENCH] = { .kind = LootScope::Holder::kContainer, .workshop = true };
	alice.holderFacts[VENDOR] = { .kind = LootScope::Holder::kContainer, .vendorChest = true };
	constexpr std::uint32_t COMPANION = 0x0002A1B4;
	alice.holderFacts[COMPANION] = { .kind = LootScope::Holder::kContainer, .companion = true };
	const auto gun = ClassOf(Gun());
	for (const auto holder : { BENCH, VENDOR, COMPANION }) {
		alice.Give(PLAYER, Gun());
		alice.Open(f, holder);
		CHECK(!alice.gifts.Viewing());
		REQUIRE(alice.Put(f, holder, gun));
		alice.Close(f);
		CHECK(alice.In(holder, gun) == 1);
	}
	CHECK(alice.gifts.Counters().reported == 0);

	auto quest = Gun("Kellogg's Pistol");
	quest.quest = true;
	auto runtime = Gun("Odd", { { 0xFF000801, 0, 0 } });
	// A copy of a piece a friend lent Alice with their frame (FrameLoans): theirs, never given.
	auto lent = Armor(0.5f);
	lent.name = "Bob's T-60 Left Arm";
	lent.lent = true;
	CHECK(!GiftBook::Givable(lent));
	lent.lent = false;
	CHECK(GiftBook::Givable(lent));
	lent.lent = true;
	alice.Give(PLAYER, quest);
	alice.Give(PLAYER, runtime);
	alice.Give(PLAYER, lent);
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, ClassOf(quest)));
	REQUIRE(alice.Put(f, CHEST, ClassOf(runtime)));
	REQUIRE(alice.Put(f, CHEST, ClassOf(lent)));
	alice.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.gifts.Counters().notGiven == 3);
	CHECK(alice.Noticed(Notice::kNotGiven) == 1);  // said once a session
	CHECK(alice.In(CHEST, ClassOf(quest)) == 1);
	CHECK(alice.In(CHEST, ClassOf(runtime)) == 1);
	CHECK(alice.In(CHEST, ClassOf(lent)) == 1);
	CHECK(bob.gifts.Lying().empty());
	NoFailures({ &alice, &bob });
}

TEST("gifts: a gun put in a weapon rack stays in it for the rack's script, and one given there before is still there to take")
{
	constexpr std::uint32_t RACK = 0x03000BC5;
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());

	// Alice's version knows racks: her gun stays in the rack, its menu closed, for the script to hang up.
	alice.holderFacts[RACK] = { .kind = LootScope::Holder::kContainer, .ownPuts = true };
	alice.Give(PLAYER, Gun());
	alice.Open(f, RACK);
	CHECK(!alice.gifts.Viewing());
	CHECK(!alice.gifts.Gives(RACK));
	REQUIRE(alice.Put(f, RACK, gun));
	alice.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.In(RACK, gun) == 1);
	CHECK(alice.gifts.Counters().ownPuts == 1);
	CHECK(alice.gifts.Counters().reported == 0);
	CHECK(bob.gifts.Lying().empty());

	// Bob's is an older one (his facts don't say so): his gun goes in as a gift. Alice finds it there, and takes it.
	const auto other = ClassOf(Gun("Bob's"));
	bob.Give(PLAYER, Gun("Bob's"));
	bob.Open(f, RACK);
	REQUIRE(bob.Put(f, RACK, other));
	SettleAll(f, { &bob, &alice });
	bob.Close(f);
	SettleAll(f, { &bob, &alice });
	REQUIRE(alice.gifts.Lying().size() == 1);
	alice.Open(f, RACK);
	CHECK(alice.gifts.Viewing() == RACK);
	CHECK(alice.In(RACK, other) == 1);
	// With his gift shown, a gun she puts in beside it is still the rack's own.
	alice.Give(PLAYER, Gun("Spare"));
	REQUIRE(alice.Put(f, RACK, ClassOf(Gun("Spare"))));
	REQUIRE(alice.Take(f, RACK, other));
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.In(PLAYER, other) == 1);
	CHECK(alice.In(RACK, gun) == 1);
	CHECK(alice.In(RACK, ClassOf(Gun("Spare"))) == 1);
	CHECK(alice.gifts.Counters().reported == 0);
	CHECK(Total(other, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: no save holds a copy, and a gift whose mod a game lacks shows there not at all")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	Game       carol{ 3, CAROL_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	carol.Join(f, "Carol");
	const auto gun = ClassOf(Gun());
	GiveGun(f, alice, { &alice, &bob, &carol });
	bob.Open(f, CHEST);
	CHECK(bob.In(CHEST, gun) == 1);
	const auto save = bob.SaveGame(f);
	CHECK(bob.In(CHEST, gun) == 0);
	CHECK(GiftBook::CountOf(GiftBook::Count(save.inventories.contains(CHEST) ? save.inventories.at(CHEST) : std::vector<GiftBook::Stack>{}), gun) == 0);
	CHECK(Total(gun, { &alice, &bob, &carol }, bob) == 1);

	const auto dlc = Gun("Far Harbor", { { DLC_MOD, 0, 0 } });
	bob.lacking.insert(DLC_MOD);
	GiveGun(f, alice, { &alice, &bob, &carol }, dlc);
	bob.Open(f, CHEST);
	CHECK(bob.gifts.Copies() == 1);  // the first gun's, not this one
	CHECK(bob.In(CHEST, ClassOf(dlc)) == 0);
	CHECK(bob.gifts.Counters().unplaceable == 1);
	bob.Close(f);
	TakeGift(f, carol, ClassOf(dlc), { &alice, &bob, &carol });
	CHECK(carol.Carried(ClassOf(dlc)) == 1);
	CHECK(Total(ClassOf(dlc), { &alice, &bob, &carol }, bob) == 1);
	NoFailures({ &alice, &bob, &carol });
}

TEST("gifts: a power armor piece keeps its condition, and a take-all with the taker's own like gun takes both once")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto armor = ClassOf(Armor(0.42f));
	alice.Give(PLAYER, Armor(0.42f));
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, armor));
	alice.Receive(f);
	alice.Close(f);
	SettleAll(f, { &alice, &bob });
	TakeGift(f, bob, armor, { &alice, &bob });
	CHECK(bob.Carried(armor) == 1);
	CHECK(bob.Carried(ClassOf(Armor(0.43f))) == 0);
	CHECK(Total(armor, { &alice, &bob }, bob) == 1);

	// Bob's own chest holds a gun like the gift: Take All takes both, his own straight and the gift once granted.
	const auto gun = ClassOf(Gun());
	bob.Give(CHEST, Gun());
	GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	CHECK(bob.In(CHEST, gun) == 2);
	REQUIRE(bob.Take(f, CHEST, gun, false));
	REQUIRE(bob.Take(f, CHEST, gun));
	CHECK(bob.gifts.Claims() == 1);
	CHECK(bob.Carried(gun) == 1);  // his own; the gift held back
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.Carried(gun) == 2);
	CHECK(Total(gun, { &alice, &bob }, alice) == 2);

	// Taking just one of two like guns takes the gift first: his own stays in his chest.
	bob.Give(CHEST, Gun());
	bob.inventories[PLAYER].clear();
	GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	REQUIRE(bob.Take(f, CHEST, gun));
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.Carried(gun) == 1);
	CHECK(bob.In(CHEST, gun) == 1);
	CHECK(alice.Lying(gun) == 0);
}

// The game's own shared storage and container loot run beside the gifts (GiftGame's loot: LootSync::Loot and
// StorageView::Client on the same packets, menus and moves): they never move a weapon or armor, nor does the session
// send them one, while the stimpaks in the same chest are the host's one true copy as ever.
TEST("gifts: shared storage on, a gift in the host's home chest: storage and the loot code run beside it and never move or send it")
{
	auto options = Gifts();
	options.rules.sharedStorage = true;
	options.hostIdentity = ALICE_ID;
	Fixture f{ options };
	f.fake->SetLocal(1);
	constexpr std::uint32_t STIMPAK = 0x00023736;
	LootTest::Game          aliceLoot{ 1, ALICE_ID };
	LootTest::Game          bobLoot{ 2, BOB_ID };
	aliceLoot.host = true;
	Game alice{ 1, ALICE_ID };
	Game bob{ 2, BOB_ID };
	alice.loot = &aliceLoot;
	bob.loot = &bobLoot;
	for (auto* game : { &alice, &bob }) {
		game->holderFacts[CHEST] = { .kind = LootScope::Holder::kContainer, .storage = true };
		game->loot->holderFacts[CHEST] = game->holderFacts[CHEST];
		game->loot->items[GUN] = { .kind = LootScope::Item::kWeapon };
	}
	aliceLoot.holders[CHEST][STIMPAK] = 5;
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	SettleAll(f, { &alice, &bob });
	REQUIRE(aliceLoot.storage.State().Rule());
	REQUIRE(bobLoot.storage.State().Rule());
	const auto gun = ClassOf(Gun());

	// Alice (the host) gives a gun in her home's chest; Bob's menu shows her chest's stimpaks and the gift.
	GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	SettleAll(f, { &alice, &bob });
	REQUIRE(bobLoot.storage.State().Viewing());
	CHECK(bobLoot.In(CHEST, STIMPAK) == 5);
	CHECK(bob.In(CHEST, gun) == 1);
	REQUIRE(bob.Take(f, CHEST, gun));
	bob.LootTake(f, CHEST, STIMPAK, 2);
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	CHECK(bobLoot.Carried(STIMPAK) == 2);
	CHECK(aliceLoot.In(CHEST, STIMPAK) == 3);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);

	// Bob gives it back in the host's chest (a friend's storage to him): a gift there too, and Alice takes it.
	bob.Open(f, CHEST);
	SettleAll(f, { &alice, &bob });
	REQUIRE(bob.Put(f, CHEST, gun));
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Holds(gun) == 0);
	CHECK(alice.Lying(gun) == 1);
	TakeGift(f, alice, gun, { &alice, &bob });
	CHECK(alice.Carried(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	CHECK(aliceLoot.In(CHEST, STIMPAK) + bobLoot.Carried(STIMPAK) == 5);
	for (const auto* game : { &alice, &bob }) {
		CHECK(game->lootChangedGear == 0);
		CHECK(game->lootSentGear == 0);
	}
	NoFailures({ &alice, &bob });
}

// ---- the engine misbehaving ---------------------------------------------------------------------------------------

TEST("gifts: a Take All whose events never came: the copy that went to the taker is claimed by their count, never kept twice")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	bob.Give(CHEST, Gun());  // his own, like the gift
	const auto id = GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	REQUIRE(bob.In(CHEST, gun) == 2);
	bob.loseMoves = 2;  // a Take All past the inbox once did this, or a take in a trade's tail
	REQUIRE(bob.Take(f, CHEST, gun, false));
	REQUIRE(bob.Take(f, CHEST, gun));
	CHECK(bob.gifts.Claiming(id));
	CHECK(bob.Carried(gun) == 1);  // his own; the gift held back
	SettleAll(f, { &alice, &bob });
	bob.Wait(f, 2s);
	bob.Close(f);
	CHECK(bob.Carried(gun) == 2);
	CHECK(bob.addsToPlayer == 1);
	CHECK(bob.gifts.Counters().unsignaled == 1);
	CHECK(bob.gifts.Counters().copyMissing == 0);
	CHECK(!alice.gifts.Lying().contains(id));
	CHECK(Total(gun, { &alice, &bob }, alice) == 2);
	bob.Open(f, CHEST);
	CHECK(bob.gifts.Copies() == 0);  // and no fresh copy to take again
	bob.Close(f);

	// One take alone, its event lost: the same.
	const auto again = GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	bob.loseMoves = 1;
	REQUIRE(bob.Take(f, CHEST, gun));
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.Carried(gun) == 3);
	CHECK(!alice.gifts.Lying().contains(again));
	CHECK(Total(gun, { &alice, &bob }, alice) == 3);
	CHECK(bob.gifts.Counters().unsignaled == 2);

	// Gifts.cpp's inbox: a Take All of hundreds of kinds, the gift's among them, reaches the view whole.
	const auto third = GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	bob.loseMoves = 1;
	REQUIRE(bob.Take(f, CHEST, gun, false));
	GiftBook::Inbox inbox;
	for (std::uint32_t i = 0; i < 600; ++i) {
		REQUIRE(inbox.Add(CHEST, 0x00030000 + i, -1));
	}
	REQUIRE(inbox.Add(CHEST, GUN, -1));
	inbox.Drain([&](std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count) { bob.gifts.Moved(a_holder, a_base, a_count); });
	bob.Frame(f);
	CHECK(bob.gifts.Claiming(third));
	CHECK(bob.gifts.Counters().unsignaled == 2);  // by its event this time
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.Carried(gun) == 4);
	CHECK(Total(gun, { &alice, &bob }, alice) == 4);
	CHECK(bob.gifts.Counters().unheld == 0);
	CHECK(bob.gifts.Counters().dupRisk == 0);
	CHECK(bob.gifts.Counters().copyMissing == 0);
	NoFailures(alice);
}

TEST("gifts: the move inbox sums moves by container and item, so a Take All of hundreds of kinds leaves none out")
{
	GiftBook::Inbox inbox;
	for (std::uint32_t i = 0; i < 300; ++i) {
		CHECK(inbox.Add(CHEST, 0x00030000 + i, -5));
	}
	CHECK(inbox.Add(CHEST, GUN, -1));
	CHECK(inbox.Add(CHEST, GUN, 1));
	CHECK(inbox.Add(CHEST, GUN, -1));
	CHECK(inbox.Add(BENCH, GUN, 1));
	CHECK(inbox.Size() == 302);
	std::map<std::pair<std::uint32_t, std::uint32_t>, std::pair<std::int64_t, std::int64_t>> seen;
	inbox.Drain([&](std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count) {
		auto& sums = seen[{ a_holder, a_base }];
		(a_count > 0 ? sums.first : sums.second) += a_count;
	});
	CHECK(seen.size() == 302);
	CHECK((seen[{ CHEST, GUN }] == std::pair<std::int64_t, std::int64_t>{ 1, -2 }));
	CHECK((seen[{ BENCH, GUN }] == std::pair<std::int64_t, std::int64_t>{ 1, 0 }));
	CHECK((seen[{ CHEST, 0x00030000 }] == std::pair<std::int64_t, std::int64_t>{ 0, -5 }));
	CHECK(inbox.Size() == 0);
	CHECK(inbox.TakeDropped() == 0);

	// Only a container of more kinds than any holds fills it: the rest is counted, not kept.
	for (std::uint32_t i = 0; i < GiftBook::Inbox::MAX_KINDS + 3; ++i) {
		inbox.Add(CHEST, 0x00100000 + i, 1);
	}
	CHECK(inbox.Size() == GiftBook::Inbox::MAX_KINDS);
	CHECK(inbox.TakeDropped() == 3);
	CHECK(inbox.Add(CHEST, 0x00100000, 1));  // a kind already waiting still sums
}

TEST("gifts: a take or a put whose event comes after its frame: the take is claimed by the count, the put stays its player's")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob });
	bob.Open(f, CHEST);
	bob.lateMoves = 1;
	REQUIRE(bob.Take(f, CHEST, gun));
	CHECK(bob.gifts.Claiming(id));
	CHECK(bob.Carried(gun) == 0);
	SettleAll(f, { &alice, &bob });
	bob.Wait(f, 2s);  // the late event changes nothing
	bob.Close(f);
	CHECK(bob.Carried(gun) == 1);
	CHECK(bob.addsToPlayer == 1);
	CHECK(bob.gifts.Counters().unsignaled == 1);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);

	// A put whose event is late isn't given (it can't be told from a script's): it stays in his chest, his own.
	bob.Open(f, CHEST);
	bob.lateMoves = 1;
	REQUIRE(bob.Put(f, CHEST, gun));
	SettleAll(f, { &alice, &bob });
	bob.Wait(f, 2s);
	bob.Close(f);
	CHECK(bob.In(CHEST, gun) == 1);
	CHECK(bob.gifts.Counters().reported == 0);
	CHECK(alice.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	CHECK(bob.gifts.Counters().copyMissing == 0);
	CHECK(bob.gifts.Counters().unheld == 0);
	NoFailures(alice);
}

TEST("gifts: a copy another mod's script moves out of the chest makes one item at most: it isn't shown again until a load")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob });
	const auto save = bob.SaveGame(f);
	bob.Open(f, CHEST);
	REQUIRE(bob.gifts.Shows(id));
	for (int i = 0; i < 12; ++i) {
		bob.ScriptMove(CHEST, NPC, gun);  // every frame: whatever weapon is in the chest goes to the settler
		bob.Wait(f, 250ms);
	}
	CHECK(bob.In(NPC, gun) == 1);
	CHECK(bob.gifts.Copies() == 0);
	CHECK(bob.gifts.Claims() == 0);
	CHECK(bob.gifts.Counters().copyMissing == 1);
	CHECK(bob.gifts.Counters().shown == 1);
	bob.Close(f);
	bob.Open(f, CHEST);
	CHECK(bob.gifts.Copies() == 0);
	bob.Close(f);
	SettleAll(f, { &alice, &bob });
	// The documented case, bounded: the settler has one, and the gift still lies there for the others.
	CHECK(alice.gifts.Lying().contains(id));
	CHECK(Total(gun, { &alice, &bob }, alice) == 2);

	// A load of a save from before (the settler has none): it shows again.
	bob.LoadGame(f, save);
	SettleAll(f, { &alice, &bob });
	bob.Open(f, CHEST);
	CHECK(bob.gifts.Shows(id));
	bob.Close(f);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	CHECK(bob.gifts.Counters().unheld == 0);
	CHECK(bob.gifts.Counters().dupRisk == 0);
	NoFailures(alice);
}

TEST("gifts: a gun put in a chest that holds a like one and taken back before its offer: neither is given")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	alice.Give(CHEST, Gun());  // her own Old Reliable, kept there
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	REQUIRE(alice.Take(f, CHEST, gun));  // she changes her mind before the offer comes
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.In(CHEST, gun) == 1);
	CHECK(alice.Carried(gun) == 1);
	CHECK(alice.gifts.Counters().kept == 1);
	CHECK(alice.gifts.Counters().given == 0);
	CHECK(alice.Noticed(Notice::kGiven) == 0);
	CHECK(bob.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, bob) == 2);

	// Put two, take one back: one is given, and her own stays.
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	REQUIRE(alice.Put(f, CHEST, gun));
	REQUIRE(alice.Take(f, CHEST, gun));
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.gifts.Counters().kept == 2);
	CHECK(alice.gifts.Counters().given == 1);
	CHECK(alice.In(CHEST, gun) == 1);
	CHECK(alice.Carried(gun) == 1);
	CHECK(bob.Lying(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, bob) == 3);

	// Taken back in the very tick the offer is handled (no frame between them): still neither is given.
	TakeGift(f, bob, gun, { &alice, &bob });  // (so no copy of a gift shows in her chest)
	alice.Give(PLAYER, Gun());
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, gun));
	REQUIRE(alice.Take(f, CHEST, gun, false));
	alice.Receive(f);  // the offer, read before the frame that would see the take
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(alice.gifts.Counters().kept == 3);
	CHECK(alice.gifts.Counters().given == 1);
	CHECK(alice.In(CHEST, gun) == 1);
	CHECK(alice.Carried(gun) == 2);
	CHECK(bob.Carried(gun) == 1);
	CHECK(bob.Lying(gun) == 0);
	CHECK(Total(gun, { &alice, &bob }, bob) == 4);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a modified game's gift of no weapon or armor never shows: nothing goes into anyone's chest")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	bob.notGear.insert(AMMO);
	const GiftBook::Stack ammo{ .base = AMMO, .kind = LootScope::Item::kAmmo, .count = 1 };
	const auto            item = GiftBook::ItemOf(ammo, GiftBook::Holder{ CHEST }, { .worldspace = 0x0000003C, .x = -79000.0f, .y = 89000.0f, .z = 7800.0f }, 7);
	Send(f, alice, Protocol::Encode(item, MT::kReportDrop));
	const auto offers = Decoded(alice.Fetch(f), MT::kDropPlaced, [](auto a_data) { return Protocol::DecodeDroppedItem(a_data); });
	REQUIRE(offers.size() == 1);
	REQUIRE(offers[0].dropId != 0);  // the server can't tell a box of ammo from a gun
	Send(f, alice, Claim(offers[0].dropId, Protocol::DropClaim::kPlaced));
	SettleAll(f, { &bob });
	REQUIRE(bob.gifts.Lying().contains(offers[0].dropId));
	bob.Open(f, CHEST);
	bob.Wait(f, 1s);
	CHECK(bob.gifts.Copies() == 0);
	CHECK(bob.InBase(CHEST, AMMO) == 0);
	CHECK(bob.gifts.Counters().notGear == 1);
	bob.Close(f);
	bob.Open(f, CHEST);
	bob.Close(f);
	CHECK(bob.HoldsBase(AMMO) == 0);
	CHECK(bob.gifts.Counters().notGear == 1);  // tried once a load

	// Nor a weapon with a mod made at runtime, nor one that isn't one item.
	auto odd = Gun("Odd", { { 0xFF000801, 0, 0 } });
	CHECK(!GiftBook::Receivable(GiftBook::ItemOf(odd, GiftBook::Holder{ CHEST }, {}, 1), LootScope::Item::kWeapon));
	auto two = GiftBook::ItemOf(Gun(), GiftBook::Holder{ CHEST }, {}, 1);
	CHECK(GiftBook::Receivable(two, LootScope::Item::kWeapon));
	two.count = 2;
	CHECK(!GiftBook::Receivable(two, LootScope::Item::kWeapon));
	CHECK(!GiftBook::Receivable(GiftBook::ItemOf(Gun(), GiftBook::Holder{ CHEST }, {}, 1), std::nullopt));
	CHECK(!GiftBook::Receivable(GiftBook::ItemOf(Gun(), GiftBook::Holder{ CHEST }, {}, 1), LootScope::Item::kAid));
}

TEST("gifts: an add that fails shows no copy and leaves nothing, and a grant that can't go into the taker's inventory lies there again")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	const auto gun = ClassOf(Gun());
	const auto id = GiveGun(f, alice, { &alice, &bob });

	// The copy's add fails: no copy, nothing in the chest.
	bob.failAdds = 1;
	bob.Open(f, CHEST);
	CHECK(bob.gifts.Copies() == 0);
	CHECK(bob.In(CHEST, gun) == 0);
	CHECK(bob.gifts.Counters().unplaceable == 1);
	bob.Close(f);

	// It fails after putting the item in all the same: taken out again (tried again after a load).
	bob.LoadGame(f, bob.SaveGame(f));
	SettleAll(f, { &alice, &bob });
	bob.failAdds = 1;
	bob.failAfterAdding = true;
	bob.Open(f, CHEST);
	CHECK(bob.gifts.Copies() == 0);
	CHECK(bob.In(CHEST, gun) == 0);
	CHECK(bob.gifts.Counters().addUndone == 1);
	bob.Close(f);
	CHECK(bob.Holds(gun) == 0);

	// The grant's add to his inventory fails (after adding, too): undone, given back, and it lies there again.
	bob.LoadGame(f, bob.SaveGame(f));
	SettleAll(f, { &alice, &bob });
	bob.Open(f, CHEST);
	REQUIRE(bob.gifts.Shows(id));
	REQUIRE(bob.Take(f, CHEST, gun));
	bob.failAdds = 1;
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Holds(gun) == 0);
	CHECK(bob.gifts.Counters().giveFailed == 1);
	CHECK(bob.gifts.Counters().addUndone == 2);
	CHECK(alice.gifts.Lying().contains(id));
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);

	// Taken again, it comes.
	bob.failAfterAdding = false;
	TakeGift(f, bob, gun, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	CHECK(bob.gifts.Counters().unheld == 0);
	CHECK(bob.gifts.Counters().dupRisk == 0);
	CHECK(bob.gifts.Counters().copyMissing == 0);
	NoFailures(alice);
}

TEST("gifts: an item whose class the engine changes, as it makes the copy or as it moves, is still taken once")
{
	Fixture f{ Gifts() };
	Game    alice{ 1, ALICE_ID };
	Game    bob{ 2, BOB_ID };
	Game    carol{ 3, CAROL_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	carol.Join(f, "Carol");
	const auto gun = ClassOf(Gun());

	// Bob's engine makes the copy with a condition of its own: the copy is that class, and taken as one.
	bob.reshapeAdd = [](std::uint32_t, GiftBook::Stack& a_stack) { a_stack.health = 0.99f; };
	const auto id = GiveGun(f, alice, { &alice, &bob, &carol });
	bob.Open(f, CHEST);
	REQUIRE(bob.gifts.Shows(id));
	auto shown = Gun();
	shown.health = 0.99f;
	REQUIRE(bob.Take(f, CHEST, ClassOf(shown)));
	CHECK(bob.InBase(PLAYER, GUN) == 0);  // held back
	SettleAll(f, { &alice, &bob, &carol });
	bob.Close(f);
	CHECK(bob.InBase(PLAYER, GUN) == 1);
	CHECK(bob.addsToPlayer == 1);
	CHECK(TotalBase(GUN, { &alice, &bob, &carol }, alice) == 1);
	NoFailures(bob);
	bob.reshapeAdd = nullptr;

	// The move loses its name on the way: it can't be held back, so it stays with Bob and the grant adds nothing.
	bob.reshapeMove = [](GiftBook::Stack& a_stack) { a_stack.name.clear(); };
	GiveGun(f, alice, { &alice, &bob, &carol });
	bob.Open(f, CHEST);
	REQUIRE(bob.Take(f, CHEST, gun));
	SettleAll(f, { &alice, &bob, &carol });
	bob.Close(f);
	CHECK(bob.InBase(PLAYER, GUN) == 2);
	CHECK(bob.addsToPlayer == 1);
	CHECK(bob.gifts.Counters().unheld == 1);
	CHECK(bob.gifts.Counters().received == 2);
	CHECK(TotalBase(GUN, { &alice, &bob, &carol }, alice) == 2);

	// ... and lost to Carol, who was first: both have it, and Bob's game counts it (the rig watches dupRisk).
	GiveGun(f, alice, { &alice, &bob, &carol });
	carol.Open(f, CHEST);
	bob.Open(f, CHEST);
	REQUIRE(carol.Take(f, CHEST, gun));
	REQUIRE(bob.Take(f, CHEST, gun));
	SettleAll(f, { &alice, &bob, &carol });
	carol.Close(f);
	bob.Close(f);
	CHECK(carol.Carried(gun) == 1);
	CHECK(bob.InBase(PLAYER, GUN) == 3);
	CHECK(bob.gifts.Counters().unheld == 2);
	CHECK(bob.gifts.Counters().dupRisk == 1);
	CHECK(TotalBase(GUN, { &alice, &bob, &carol }, alice) == 4);  // three given, one counted twice
	NoFailures({ &alice, &carol });
}

// ---- containers players built (0.30.0) ---------------------------------------------------------------------------
//
// A chest built in workshop mode is a reference its builder's game made at runtime; every friend's game has a copy of its
// own under another ID. A gift there names the piece by its key (its builder, as the server tells it to each game, and the
// builder's own ID for it), so it lies in the builder's piece and in every copy of it, and falls loose where it stood when
// the piece goes.

namespace
{
	constexpr std::uint32_t CRATE = 0x0010C3C3;          // a workshop chest's base
	constexpr std::uint32_t WORKBENCH = 0x000250FE;
	constexpr std::uint32_t PIECE = 0xFF000800;          // Alice's chest, in Alice's game
	constexpr std::uint32_t BOB_COPY = 0xFF000A01;       // Bob's copy of it
	constexpr std::uint32_t BOB_COPY_AGAIN = 0xFF000A02;  // ...made again (a cell loaded again, a rejoin)
	constexpr std::uint32_t CAROL_COPY = 0xFF000B07;     // Carol's copy of it
	constexpr std::uint32_t BOB_PIECE = 0xFF000C10;      // a chest of Bob's own the session never kept

	Protocol::WorkshopItem Chest(std::uint32_t a_ref, std::uint8_t a_op = Protocol::WorkshopOp::kPlaced, float a_x = -79000.0f)
	{
		Protocol::WorkshopItem item;
		item.refId = a_ref;
		item.op = a_op;
		item.base = CRATE;
		item.workshop = WORKBENCH;
		item.position[0] = a_x;
		item.position[1] = 89000.0f;
		item.position[2] = 7800.0f;
		return item;
	}

	// a_builder's game reports a_ref built (or moved, or scrapped), as WorkshopSync does.
	void Report(Fixture& a_f, const Game& a_builder, const Protocol::WorkshopItem& a_item)
	{
		Send(a_f, a_builder, Protocol::Encode(a_item, MT::kReportWorkshopItem));
	}

	// Alice built a chest the session keeps, and Bob's game has its copy (WorkshopSync's copy book).
	std::uint32_t BuildChest(Fixture& a_f, Game& a_alice, Game& a_bob, std::initializer_list<Game*> a_all)
	{
		Report(a_f, a_alice, Chest(PIECE));
		a_alice.built[PIECE] = { 0, PIECE };
		a_bob.built[BOB_COPY] = { a_alice.localId, PIECE };
		SettleAll(a_f, a_all);
		return a_alice.localId;
	}

	// a_game puts a_stack in a_holder (its own reference for the container), and its offer comes: the menu closes again.
	std::uint32_t PutIn(Fixture& a_f, Game& a_game, std::uint32_t a_holder, const GiftBook::Stack& a_stack, std::initializer_list<Game*> a_all)
	{
		a_game.Give(PLAYER, a_stack);
		a_game.Open(a_f, a_holder);
		REQUIRE(a_game.Put(a_f, a_holder, ClassOf(a_stack)));
		a_game.Receive(a_f);
		a_game.Close(a_f);
		SettleAll(a_f, a_all);
		std::uint32_t id = 0;
		for (const auto& [dropId, drop] : a_game.gifts.Lying()) {
			if (GiftBook::ClassOf(StackOf(drop)) == ClassOf(a_stack) && dropId > id) {
				id = dropId;
			}
		}
		return id;
	}

	// The items of a_class in every world, lying in a container and lying loose, as a_seenBy heard.
	std::int64_t TotalWithLoose(const GiftBook::Class& a_class, std::initializer_list<const Game*> a_games, const Game& a_seenBy)
	{
		return Total(a_class, a_games, a_seenBy) + a_seenBy.Loose(a_class);
	}
}

TEST("gifts: the session's name of a container: a plugin's by its ID, a built one by its piece's key, nothing else made at runtime")
{
	using GiftBook::Holder;
	using GiftBook::HolderOf;
	using Key = std::optional<std::pair<std::uint32_t, std::uint32_t>>;
	CHECK((HolderOf(CHEST, std::nullopt, 7) == Holder{ CHEST, 0 }));
	CHECK((HolderOf(PIECE, Key{ { 0, PIECE } }, 7) == Holder{ PIECE, 7 }));                   // our own piece: under our player id
	CHECK((HolderOf(BOB_COPY, Key{ { 3, PIECE } }, 7) == Holder{ PIECE, 3 }));                 // our copy of player 3's piece
	CHECK((HolderOf(BOB_COPY, Key{ { 0x8001'0003, PIECE } }, 7) == Holder{ PIECE, 0x8001'0003 }));  // a builder id's
	CHECK(!HolderOf(PIECE, Key{ { 0, PIECE } }, 0));                                          // no player id yet
	CHECK(!HolderOf(PIECE, std::nullopt, 7));                                                 // made at runtime, no piece
	CHECK(!HolderOf(PIECE, Key{ { 0, PIECE + 1 } }, 7));                                      // not this reference's
	CHECK(!HolderOf(BOB_COPY, Key{ { Protocol::BUILT_ELSEWHERE, PIECE } }, 7));
	CHECK(!HolderOf(BOB_COPY, Key{ { 3, CHEST } }, 7));                                       // a key of no built piece
	CHECK(!HolderOf(Protocol::PLAYER_REF_ID, std::nullopt, 7));
}

TEST("gifts: a gun put in a chest the host built lies in the friend's copy of it, who takes it once")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	const auto aliceId = alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	BuildChest(f, alice, bob, { &alice, &bob });
	const auto gun = ClassOf(Gun());
	const auto id = PutIn(f, alice, PIECE, Gun(), { &alice, &bob });
	REQUIRE(id != 0);
	CHECK(alice.Noticed(Notice::kGiven) == 1);
	CHECK(alice.Holds(gun) == 0);  // out of her world: it lies in the session
	REQUIRE(bob.gifts.Lying().contains(id));
	const auto drop = bob.gifts.Lying().at(id);
	CHECK(drop.holder == PIECE);
	CHECK(drop.holderBuilder == aliceId);  // the piece's key, as Bob's copy is kept under it
	CHECK(alice.gifts.Lying().at(id).holderBuilder == aliceId);  // her own piece, named as hers
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);

	// Alice's own piece shows it to her; Bob's copy shows it to him, and he takes it.
	alice.Open(f, PIECE);
	CHECK(alice.gifts.Shows(id));
	alice.Close(f);
	bob.Open(f, BOB_COPY);
	REQUIRE(bob.gifts.Shows(id));
	CHECK(bob.In(BOB_COPY, gun) == 1);
	REQUIRE(bob.Take(f, BOB_COPY, gun));
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.Carried(gun) == 1);
	CHECK(bob.gifts.Counters().received == 1);
	CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	// A plugin's chest of the same ID range is no such piece: nothing lies there.
	alice.Open(f, CHEST);
	CHECK(alice.gifts.Copies() == 0);
	alice.Close(f);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a gun the friend puts in their copy of the host's chest lies in the host's piece, and the host takes it")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	const auto aliceId = alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	BuildChest(f, alice, bob, { &alice, &bob });
	const auto armor = ClassOf(Armor(0.5f));
	const auto id = PutIn(f, bob, BOB_COPY, Armor(0.5f), { &alice, &bob });
	REQUIRE(id != 0);
	CHECK(bob.Holds(armor) == 0);
	REQUIRE(alice.gifts.Lying().contains(id));
	CHECK(alice.gifts.Lying().at(id).holder == PIECE);
	CHECK(alice.gifts.Lying().at(id).holderBuilder == aliceId);
	CHECK(bob.gifts.Lying().at(id).holderBuilder == aliceId);

	alice.Open(f, PIECE);
	REQUIRE(alice.gifts.Shows(id));
	REQUIRE(alice.Take(f, PIECE, armor));
	SettleAll(f, { &alice, &bob });
	alice.Close(f);
	CHECK(alice.Carried(armor) == 1);
	CHECK(Total(armor, { &alice, &bob }, alice) == 1);
	CHECK(Total(armor, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a friend who joins later finds the gift in their copy of the built chest, made again or not")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	Game       carol{ 3, CAROL_ID };
	const auto aliceId = alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	BuildChest(f, alice, bob, { &alice, &bob });
	const auto gun = ClassOf(Gun());
	const auto id = PutIn(f, alice, PIECE, Gun(), { &alice, &bob });
	REQUIRE(id != 0);

	// Carol joins: the list after her welcome names the piece by its key, and her copy of it shows the gift.
	carol.Join(f, "Carol");
	carol.built[CAROL_COPY] = { aliceId, PIECE };
	SettleAll(f, { &alice, &bob, &carol });
	REQUIRE(carol.gifts.Lying().contains(id));
	carol.Open(f, CAROL_COPY);
	CHECK(carol.gifts.Shows(id));
	carol.Close(f);

	// The piece is moved: its key stays, and so does the gift. Bob's copy made again under another ID shows it too.
	Report(f, alice, Chest(PIECE, Protocol::WorkshopOp::kPlaced, -78800.0f));
	bob.built.erase(BOB_COPY);
	bob.built[BOB_COPY_AGAIN] = { aliceId, PIECE };
	SettleAll(f, { &alice, &bob, &carol });
	CHECK(bob.gifts.Lying().contains(id));
	bob.Open(f, BOB_COPY_AGAIN);
	REQUIRE(bob.gifts.Shows(id));
	REQUIRE(bob.Take(f, BOB_COPY_AGAIN, gun));
	SettleAll(f, { &alice, &bob, &carol });
	bob.Close(f);
	CHECK(bob.Carried(gun) == 1);
	carol.Open(f, CAROL_COPY);
	CHECK(carol.gifts.Copies() == 0);
	carol.Close(f);
	CHECK(Total(gun, { &alice, &bob, &carol }, carol) == 1);
	NoFailures({ &alice, &bob, &carol });
}

TEST("gifts: a built chest scrapped while it holds a gift lets it fall loose where it stood, the same drop, never lost")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	BuildChest(f, alice, bob, { &alice, &bob });
	const auto gun = ClassOf(Gun());
	const auto armor = ClassOf(Armor(0.5f));
	const auto id = PutIn(f, alice, PIECE, Gun(), { &alice, &bob });
	REQUIRE(id != 0);
	// Bob takes an armor piece he gave back out first: a taken gift lies loose if it is ever given back.
	const auto armorId = PutIn(f, bob, BOB_COPY, Armor(0.5f), { &alice, &bob });
	REQUIRE(armorId != 0);
	bob.Open(f, BOB_COPY);
	REQUIRE(bob.Take(f, BOB_COPY, armor));
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.Carried(armor) == 1);

	// Bob has his copy's menu open as Alice scraps the chest (his game closes its view as the copy goes: Gifts::ContainerGoing).
	bob.Open(f, BOB_COPY);
	CHECK(bob.gifts.Shows(id));
	Report(f, alice, Chest(PIECE, Protocol::WorkshopOp::kScrapped, -78900.0f));
	bob.Close(f);
	bob.built.erase(BOB_COPY);
	alice.built.erase(PIECE);
	SettleAll(f, { &alice, &bob });
	CHECK(f.Logged("they lie loose where it stood"));
	CHECK(bob.gifts.Lying().empty());
	CHECK(alice.gifts.Lying().empty());
	REQUIRE(bob.loose.contains(id));
	REQUIRE(alice.loose.contains(id));
	const auto loose = bob.loose.at(id);
	CHECK(loose.holder == 0);
	CHECK(loose.holderBuilder == 0);
	CHECK(loose.x == -78900.0f);  // the piece's last place
	CHECK(loose.z == 7800.0f + DropStore::LOOSE_LIFT);
	CHECK(bob.gifts.Counters().loosened == 1);
	CHECK(TotalWithLoose(gun, { &alice, &bob }, bob) == 1);
	CHECK(TotalWithLoose(gun, { &alice, &bob }, alice) == 1);
	CHECK(TotalWithLoose(armor, { &alice, &bob }, alice) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a take of a built chest's gift waiting for its answer as the chest is scrapped is settled by that take, once")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	BuildChest(f, alice, bob, { &alice, &bob });
	const auto gun = ClassOf(Gun());
	const auto id = PutIn(f, alice, PIECE, Gun(), { &alice, &bob });
	REQUIRE(id != 0);

	// The scrap reaches the server first, Bob's take just after: it lies loose by then, and is still his to take.
	bob.Open(f, BOB_COPY);
	Report(f, alice, Chest(PIECE, Protocol::WorkshopOp::kScrapped));
	REQUIRE(bob.Take(f, BOB_COPY, gun));
	CHECK(bob.gifts.Claiming(id));
	bob.Receive(f);  // the drop lying loose: Gifts keeps it, its take waits
	CHECK(!bob.loose.contains(id));
	bob.Close(f);
	bob.built.erase(BOB_COPY);
	SettleAll(f, { &alice, &bob });
	CHECK(bob.Carried(gun) == 1);
	CHECK(bob.addsToPlayer == 1);
	CHECK(!bob.loose.contains(id));
	CHECK(!alice.loose.contains(id));
	CHECK(TotalWithLoose(gun, { &alice, &bob }, alice) == 1);
	CHECK(TotalWithLoose(gun, { &alice, &bob }, bob) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a built chest the session doesn't keep, or one scrapped, is no gift's place: the gun stays put, with a notice")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, ALICE_ID };
	Game       bob{ 2, BOB_ID };
	alice.Join(f, "Alice");
	const auto bobId = bob.Join(f, "Bob");
	BuildChest(f, alice, bob, { &alice, &bob });
	const auto gun = ClassOf(Gun());

	// Bob's own chest from before the session, which the session never kept: refused, it stays in it.
	bob.built[BOB_PIECE] = { 0, BOB_PIECE };
	bob.Give(PLAYER, Gun());
	bob.Open(f, BOB_PIECE);
	REQUIRE(bob.Put(f, BOB_PIECE, gun));
	CHECK(bob.gifts.Counters().reported == 1);
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.In(BOB_PIECE, gun) == 1);
	CHECK(bob.gifts.Counters().refused == 1);
	CHECK(bob.Noticed(Notice::kNotGiven) == 1);
	CHECK(alice.gifts.Lying().empty());

	// A forged report naming a piece the session doesn't keep, or another player's own as theirs: refused alike.
	auto forged = GiftBook::ItemOf(Gun(), { PIECE + 7, bobId + 5 }, { .worldspace = 0x3C, .x = 1, .y = 2, .z = 3 }, 99);
	Send(f, bob, Protocol::Encode(forged, MT::kReportDrop));
	forged.nonce = 100;
	forged.holder = PIECE;
	forged.holderBuilder = bobId;  // Alice's piece, named as Bob's own
	Send(f, bob, Protocol::Encode(forged, MT::kReportDrop));
	SettleAll(f, { &alice, &bob });
	CHECK(alice.gifts.Lying().empty());
	CHECK(bob.gifts.Lying().empty());

	// Alice's chest scrapped: a gun put in Bob's copy of it as it went is refused, and stays in his copy.
	Report(f, alice, Chest(PIECE, Protocol::WorkshopOp::kScrapped));
	SettleAll(f, { &alice, &bob });
	REQUIRE(bob.Take(f, BOB_PIECE, gun, false));
	bob.Open(f, BOB_COPY);
	REQUIRE(bob.Put(f, BOB_COPY, gun));
	SettleAll(f, { &alice, &bob });
	bob.Close(f);
	CHECK(bob.In(BOB_COPY, gun) == 1);
	CHECK(bob.gifts.Counters().refused == 2);
	CHECK(alice.gifts.Lying().empty());
	CHECK(Total(gun, { &alice, &bob }, alice) == 1);
	NoFailures({ &alice, &bob });
}

TEST("gifts: a gift in a built chest outlives the host's server stopping (layout 48), and a file before 48 with one doesn't read")
{
	const TempSessionFile file;
	auto                  options = Gifts();
	options.sessionFile = file.path.string();
	Game                  alice{ 1, ALICE_ID };
	Game                  bob{ 2, BOB_ID };
	const auto            gun = ClassOf(Gun());
	std::uint32_t         id = 0;
	{
		Fixture f{ options };
		alice.Join(f, "Alice");
		bob.Join(f, "Bob");
		BuildChest(f, alice, bob, { &alice, &bob });
		id = PutIn(f, alice, PIECE, Gun(), { &alice, &bob });
		REQUIRE(id != 0);
		alice.LinkLost();
		bob.LinkLost();
	}  // stopping saves
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	REQUIRE(saved->drops.size() == 1);
	CHECK(saved->drops.front().holder == PIECE);
	CHECK(saved->drops.front().holderBuilder == alice.localId);
	std::vector<char> bytes;
	{
		std::ifstream in{ file.path, std::ios::binary };
		bytes.assign(std::istreambuf_iterator<char>{ in }, {});
	}
	REQUIRE(bytes.size() > 6);
	std::uint16_t version = 0;
	std::memcpy(&version, bytes.data() + 4, sizeof(version));
	CHECK(version == SessionFile::BUILT_GIFTS);
	{
		Fixture f{ options };
		alice.Join(f, "Alice");
		bob.Join(f, "Bob");
		SettleAll(f, { &alice, &bob });
		REQUIRE(bob.gifts.Lying().contains(id));
		bob.Open(f, BOB_COPY);
		REQUIRE(bob.gifts.Shows(id));
		REQUIRE(bob.Take(f, BOB_COPY, gun));
		SettleAll(f, { &alice, &bob });
		bob.Close(f);
		CHECK(bob.Carried(gun) == 1);
		CHECK(Total(gun, { &alice, &bob }, bob) == 1);
	}
	// The same bytes under layout 47 are a damaged file's.
	const std::uint16_t older = SessionFile::BUILT_GIFTS - 1;
	std::memcpy(bytes.data() + 4, &older, sizeof(older));
	const TempSessionFile damaged;
	{
		std::ofstream out{ damaged.path, std::ios::binary };
		out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
	}
	CHECK(!SessionFile::Load(damaged.path));
	NoFailures({ &alice, &bob });
}

TEST("gifts: which of a chest's guns are copies of gifts is known, but not while one just moved")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, 0xA }, bob{ 2, 0xB };
	const auto gun = Gun();
	bob.Give(CHEST, gun);  // one of their own just like it
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	(void)GiveGun(f, alice, { &alice, &bob }, gun);
	const auto among = [&] { return bob.gifts.CopiesAmong(CHEST, bob.inventories[CHEST]); };
	REQUIRE(among());
	CHECK(among()->empty());  // no menu open: none is there

	bob.Open(f, CHEST);
	REQUIRE(among());
	REQUIRE(among()->size() == 1u);
	CHECK(among()->front() == ClassOf(gun));
	CHECK(bob.gifts.Touches(CHEST, ClassOf(gun)));
	CHECK(bob.gifts.CopiesOf(CHEST, ClassOf(gun), bob.inventories[CHEST]) == 1);
	auto other = ClassOf(gun);
	other.name = "Another";
	CHECK(!bob.gifts.Touches(CHEST, other));
	CHECK(!bob.gifts.Touches(CHEST + 1, ClassOf(gun)));

	auto chest = bob.inventories[CHEST];
	--chest.front().count;  // taken, and our view hasn't seen it: which of the two it was isn't known
	CHECK(!bob.gifts.CopiesAmong(CHEST, chest));
	CHECK(!bob.gifts.CopiesOf(CHEST, ClassOf(gun), chest));
	CHECK(bob.gifts.CopiesOf(CHEST, other, chest) == 0);  // (of another kind it is known)
	bob.Close(f);
	REQUIRE(among());
	CHECK(among()->empty());

	bob.Open(f, CHEST);
	bob.away.insert(CHEST);  // out of memory with our copy in it
	bob.Close(f);
	bob.away.erase(CHEST);
	CHECK(!among());
	CHECK(bob.gifts.Touches(CHEST, ClassOf(gun)));
	CHECK(!bob.gifts.CopiesOf(CHEST, ClassOf(gun), bob.inventories[CHEST]));
	CHECK(bob.gifts.CopiesOf(CHEST, other, bob.inventories[CHEST]) == 0);
	CHECK(bob.gifts.CopiesOf(CHEST + 1, ClassOf(gun), bob.inventories[CHEST]) == 0);
	bob.Receive(f);  // back, and taken out
	REQUIRE(among());
	CHECK(among()->empty());
}

TEST("gifts: a gun put where shared storage has the guns too is no gift")
{
	Fixture    f{ Gifts() };
	Game       alice{ 1, 0xA };
	const auto gun = Gun();
	alice.holderFacts[CHEST] = { .kind = LootScope::Holder::kContainer, .storage = true, .pileGear = true };
	alice.Give(PLAYER, gun);
	alice.Join(f, "Alice");
	CHECK(!alice.gifts.Gives(CHEST));
	alice.Open(f, CHEST);
	REQUIRE(alice.Put(f, CHEST, ClassOf(gun)));
	alice.Receive(f);
	alice.Close(f);
	CHECK(alice.gifts.Counters().reported == 0u);
	CHECK(alice.gifts.Lying().empty());
	CHECK(alice.Holds(ClassOf(gun)) == 1);
}
