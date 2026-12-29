// Items players give each other by dropping them: the server tells every game, grants each to one taker, makes a
// game's reloaded world agree with the session, and keeps what lies there through a restart.

#include "ServerFixture.h"

#include "DropStore.h"
#include "SessionFile.h"
#include "game/DropBook.h"

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Packets = std::vector<std::vector<std::uint8_t>>;

	Protocol::DroppedItem Gun(std::uint64_t a_nonce)
	{
		Protocol::DroppedItem item;
		item.nonce = a_nonce;
		item.base = 0x0004F46A;
		item.count = 1;
		item.templateIndex = 3;
		item.mods = { { 0x0004F46B, 0, 0 }, { 0x001C3D37, 1, 0 } };
		item.name = "Old Reliable";
		item.worldspace = 0x0000003C;
		item.x = -59420.5f;
		item.y = 72560.25f;
		item.z = 6174.0f;
		return item;
	}

	std::vector<Protocol::DroppedItem> Placed(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kDropPlaced, [](auto a_data) { return Protocol::DecodeDroppedItem(a_data); });
	}

	std::vector<Protocol::DropGone> Gone(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kDropGone, [](auto a_data) { return Protocol::DecodeDropGone(a_data); });
	}

	// The drops the lists in a_packets name, and whether the last packet said it was the last.
	std::pair<std::vector<Protocol::DroppedItem>, bool> Listed(const Packets& a_packets)
	{
		std::vector<Protocol::DroppedItem> out;
		bool                               last = false;
		for (const auto& list : Decoded(a_packets, MT::kDropList, [](auto a_data) { return Protocol::DecodeDropList(a_data); })) {
			out.insert(out.end(), list.drops.begin(), list.drops.end());
			last = list.last;
		}
		return { out, last };
	}

	// a_peer's player stands where a_item lies: a drop is kept only near its dropper.
	void StandBy(Fixture& a_f, PeerId a_peer, const Protocol::DroppedItem& a_item)
	{
		StandAt(a_f, a_peer, a_item.cell, a_item.worldspace, a_item.x, a_item.y + 64.0f, a_item.z);
	}

	// a_peer's player drops a_item: the offer they get (to them alone).
	Protocol::DroppedItem Offer(Fixture& a_f, PeerId a_peer, const Protocol::DroppedItem& a_item)
	{
		StandBy(a_f, a_peer, a_item);
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_item, MT::kReportDrop));
		const auto placed = Placed(Received(a_f, a_peer));
		REQUIRE(placed.size() == 1);
		return placed[0];
	}

	// a_peer's player drops a_item and their game swaps it for a copy (kPlaced): it lies there for everyone. The drop.
	Protocol::DroppedItem Drop(Fixture& a_f, PeerId a_peer, const Protocol::DroppedItem& a_item)
	{
		const auto offer = Offer(a_f, a_peer, a_item);
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::ClaimDrop{ offer.dropId, Protocol::DropClaim::kPlaced }));
		CHECK(Placed(Received(a_f, a_peer)).size() == 1);  // their game hears it lies there (it has its copy already)
		return offer;
	}

	void Claim(Fixture& a_f, PeerId a_peer, std::uint32_t a_dropId, Protocol::DropClaim a_op = Protocol::DropClaim::kTake)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::ClaimDrop{ a_dropId, a_op }));
	}

	void SendRecord(Fixture& a_f, PeerId a_peer, const Protocol::DropRecord& a_record)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_record));
	}
}

TEST("server drops: a drop is offered to its dropper alone, and goes to every other game, as theirs, once their game swapped it")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice", 0xA);
	JoinAs(f, 2, "Bob", 0xB);
	Clear(f, { 1, 2 });
	const auto drop = Offer(f, 1, Gun(77));
	CHECK(drop.dropId != 0);
	CHECK(drop.ownerId == alice);
	CHECK(drop.nonce == 77);
	CHECK(drop.mods == Gun(77).mods);
	CHECK(drop.name == "Old Reliable");
	CHECK(Placed(Received(f, 2)).empty());  // Alice's game still has her item
	Claim(f, 2, drop.dropId, Protocol::DropClaim::kPlaced);  // nor can anyone but her say it swapped it
	CHECK(Placed(Received(f, 2)).empty());
	Claim(f, 1, drop.dropId, Protocol::DropClaim::kPlaced);
	const auto bob = Placed(Received(f, 2));
	REQUIRE(bob.size() == 1);
	CHECK(bob[0] == drop);
	// Alice's game hears it too: until then it would give the item back to her world if she left (her kPlaced may
	// have gone with the link).
	const auto alice2 = Placed(Received(f, 1));
	REQUIRE(alice2.size() == 1);
	CHECK(alice2[0] == drop);
}

// The dropper's game hasn't swapped its item for a copy yet (or never will: it left first): nobody else can have it.
TEST("server drops: an offer can't be taken, listed or kept past its dropper leaving or picking it up again")
{
	Fixture    f;
	JoinAs(f, 1, "Alice", 0xA);
	const auto welcome = f.Join(2, Fixture::MakeHello("Bob", 0xB));
	REQUIRE(welcome);
	Clear(f, { 1, 2 });
	const auto offered = Offer(f, 1, Gun(1));
	Claim(f, 2, offered.dropId);
	auto gone = Gone(Received(f, 2));
	REQUIRE(gone.size() == 1);
	CHECK(gone[0].takerId == 0);  // refused: not granted to Bob
	CHECK(Gone(Received(f, 1)).empty());
	SendRecord(f, 2, { welcome->sessionId, {}, {} });
	CHECK(Listed(Received(f, 2)).first.empty());

	// Picked up again before the offer came: it never lay there.
	const auto kept = Offer(f, 1, Gun(2));
	Claim(f, 1, kept.dropId, Protocol::DropClaim::kKept);
	Claim(f, 1, kept.dropId, Protocol::DropClaim::kPlaced);  // too late: gone
	CHECK(Placed(Received(f, 2)).empty());

	// Alice leaves before her game says it swapped the first: it goes with her.
	f.fake->Drop(1);
	Claim(f, 2, offered.dropId);
	gone = Gone(Received(f, 2));
	REQUIRE(gone.size() == 1);
	CHECK(gone[0].takerId == 0);
	JoinAs(f, 1, "Alice", 0xA);
	Clear(f, { 1, 2 });
	Claim(f, 1, offered.dropId, Protocol::DropClaim::kPlaced);
	CHECK(Placed(Received(f, 2)).empty());
}

// The dropper loaded a save before the offer reached their game: their record says whether their world still has it.
TEST("server drops: a dropper's record settles an offer a load overtook: laid down if their world swapped it out, else gone")
{
	Fixture    f;
	const auto welcome = f.Join(1, Fixture::MakeHello("Alice", 0xA));
	REQUIRE(welcome);
	JoinAs(f, 2, "Bob", 0xB);
	Clear(f, { 1, 2 });
	const auto swapped = Offer(f, 1, Gun(1));
	const auto held = Offer(f, 1, Gun(2));
	SendRecord(f, 1, { welcome->sessionId, { 1 }, {} });
	const auto aliceGot = Received(f, 1);
	const auto gone = Gone(aliceGot);
	REQUIRE(gone.size() == 1);
	CHECK(gone[0].dropId == held.dropId);
	const auto [list, last] = Listed(aliceGot);
	REQUIRE(list.size() == 1);
	CHECK(list[0].dropId == swapped.dropId);
	const auto bobGot = Received(f, 2);
	const auto bob = Placed(bobGot);
	REQUIRE(bob.size() == 1);
	CHECK(bob[0].dropId == swapped.dropId);
	CHECK(Gone(bobGot).empty());  // he never heard of the other
}

TEST("server drops: two players taking the same item at once: one gets it, and every game hears who")
{
	Fixture    f;
	JoinAs(f, 1, "Alice", 0xA);
	const auto bob = JoinAs(f, 2, "Bob", 0xB);
	JoinAs(f, 3, "Carol", 0xC);
	Clear(f, { 1, 2, 3 });
	const auto drop = Drop(f, 1, Gun(77));
	Clear(f, { 2, 3 });
	Claim(f, 2, drop.dropId);
	Claim(f, 3, drop.dropId);
	for (const PeerId peer : { 1, 2, 3 }) {
		const auto gone = Gone(Received(f, peer));
		REQUIRE(!gone.empty());
		for (const auto& entry : gone) {
			CHECK(entry.dropId == drop.dropId);
			CHECK(entry.takerId == bob);  // Carol's refusal names Bob too: her copy goes, and nobody else's take is said
		}
	}
}

// Workshop mode scraps a loose item: Bob's game claims the drop as his take (Drops' Scraps), and his record says his world
// took it from that moment. Nothing new on the wire: the server's rules for a take are what keeps the item in one place.
TEST("server drops: an item scrapped in workshop mode is the scrapper's take: gone for everyone, and never listed or laid down again")
{
	Fixture    f;
	JoinAs(f, 1, "Alice", 0xA);
	const auto bobWelcome = f.Join(2, Fixture::MakeHello("Bob", 0xB));
	REQUIRE(bobWelcome);
	const auto carolWelcome = f.Join(3, Fixture::MakeHello("Carol", 0xC));
	REQUIRE(carolWelcome);
	const auto session = bobWelcome->sessionId;
	Clear(f, { 1, 2, 3 });
	const auto scrapped = Drop(f, 1, Gun(1));
	const auto lying = Drop(f, 1, Gun(2));
	Clear(f, { 1, 2, 3 });

	Claim(f, 2, scrapped.dropId);  // Bob's copy went in a scrap
	for (const PeerId peer : { 1, 2, 3 }) {
		const auto gone = Gone(Received(f, peer));
		REQUIRE(gone.size() == 1);
		CHECK(gone[0].dropId == scrapped.dropId);
		CHECK(gone[0].takerId == bobWelcome->playerId);  // every friend's copy goes
	}
	// Carol's game, a moment behind, asks for it: refused, naming Bob.
	Claim(f, 3, scrapped.dropId);
	const auto refused = Gone(Received(f, 3));
	REQUIRE(refused.size() == 1);
	CHECK(refused[0].takerId == bobWelcome->playerId);

	// Bob's record (he took it at the scrap) changes nothing, and lists only what still lies there.
	SendRecord(f, 2, { session, {}, { scrapped.dropId } });
	const auto bobGot = Received(f, 2);
	const auto [bobList, bobLast] = Listed(bobGot);
	CHECK(bobLast);
	REQUIRE(bobList.size() == 1);
	CHECK(bobList[0].dropId == lying.dropId);
	CHECK(Placed(Received(f, 1)).empty());
	CHECK(Placed(Received(f, 3)).empty());
	SendRecord(f, 3, { carolWelcome->sessionId, {}, {} });
	const auto [carolList, carolLast] = Listed(Received(f, 3));
	REQUIRE(carolList.size() == 1);
	CHECK(carolList[0].dropId == lying.dropId);
}

TEST("server drops: a scrap a moment after someone else's take leaves the item theirs, and the scrapper's record lays nothing down")
{
	Fixture    f;
	JoinAs(f, 1, "Alice", 0xA);
	const auto bobWelcome = f.Join(2, Fixture::MakeHello("Bob", 0xB));
	REQUIRE(bobWelcome);
	const auto carol = JoinAs(f, 3, "Carol", 0xC);
	Clear(f, { 1, 2, 3 });
	const auto drop = Drop(f, 1, Gun(1));
	Clear(f, { 2, 3 });
	Claim(f, 3, drop.dropId);  // Carol takes it
	Claim(f, 2, drop.dropId);  // Bob's copy went in a scrap just after
	const auto lost = Gone(Received(f, 2));
	REQUIRE(!lost.empty());
	for (const auto& entry : lost) {
		CHECK(entry.takerId == carol);  // Bob's game takes the scrap back out of its record (Record::Untook)
	}
	Clear(f, { 1, 3 });
	SendRecord(f, 2, { bobWelcome->sessionId, {}, {} });
	CHECK(Listed(Received(f, 2)).first.empty());
	CHECK(Placed(Received(f, 1)).empty());
	CHECK(Placed(Received(f, 3)).empty());
}

TEST("server drops: a take its game couldn't finish lies there again for everyone")
{
	Fixture f;
	JoinAs(f, 1, "Alice", 0xA);
	JoinAs(f, 2, "Bob", 0xB);
	Clear(f, { 1, 2 });
	const auto drop = Drop(f, 1, Gun(77));
	Claim(f, 2, drop.dropId);
	Clear(f, { 1, 2 });
	Claim(f, 2, drop.dropId, Protocol::DropClaim::kGiveBack);
	const auto again = Placed(Received(f, 1));
	REQUIRE(again.size() == 1);
	CHECK(again[0].dropId == drop.dropId);
	CHECK(again[0].takerId == 0);
	CHECK(Placed(Received(f, 2)).size() == 1);
}

TEST("server drops: a drop past the session's share is refused to its dropper only (no drop ID), so their game keeps it")
{
	Fixture f;
	JoinAs(f, 1, "Alice", 0xA);
	JoinAs(f, 2, "Bob", 0xB);
	Clear(f, { 1, 2 });
	StandBy(f, 1, Gun(1));
	for (std::uint64_t n = 1; n <= DropStore::Limits{}.perOwner; ++n) {
		f.fake->Deliver(1, Protocol::Encode(Gun(n), MT::kReportDrop));
	}
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Protocol::Encode(Gun(50000), MT::kReportDrop));
	const auto refused = Placed(Received(f, 1));
	REQUIRE(refused.size() == 1);
	CHECK(refused[0].dropId == 0);
	CHECK(refused[0].nonce == 50000);
	CHECK(Placed(Received(f, 2)).empty());
}

TEST("server drops: a record answers with what lies there; a taker's reload from before the take puts it back for everyone")
{
	Fixture    f;
	JoinAs(f, 1, "Alice", 0xA);
	JoinAs(f, 2, "Bob", 0xB);
	const auto welcome = f.Join(3, Fixture::MakeHello("Carol", 0xC));
	REQUIRE(welcome);
	Clear(f, { 1, 2, 3 });
	const auto lying = Drop(f, 1, Gun(1));
	const auto taken = Drop(f, 1, Gun(2));
	Claim(f, 2, taken.dropId);
	Clear(f, { 1, 2, 3 });

	// Carol's world says it has nothing of the session: she is told what lies there.
	SendRecord(f, 3, { welcome->sessionId, {}, {} });
	auto [carolList, last] = Listed(Received(f, 3));
	CHECK(last);
	REQUIRE(carolList.size() == 1);
	CHECK(carolList[0].dropId == lying.dropId);

	// Bob loads a save from before his take: the gun lies there again, in every game.
	SendRecord(f, 2, { welcome->sessionId, {}, {} });
	const auto bobGot = Received(f, 2);
	const auto [bobList, bobLast] = Listed(bobGot);
	CHECK(bobLast);
	CHECK(bobList.size() == 2);
	const auto aliceGot = Placed(Received(f, 1));
	REQUIRE(aliceGot.size() == 1);
	CHECK(aliceGot[0].dropId == taken.dropId);
	CHECK(f.Logged("lacks 1 it was said to hold"));
}

TEST("server drops: a giver's reload from before the drop takes it back from every game; a record of another session counts as none")
{
	Fixture    f;
	JoinAs(f, 1, "Alice", 0xA);
	const auto welcome = f.Join(2, Fixture::MakeHello("Bob", 0xB));
	REQUIRE(welcome);
	Clear(f, { 1, 2 });
	const auto kept = Drop(f, 1, Gun(1));
	const auto undone = Drop(f, 1, Gun(2));
	Clear(f, { 2 });

	SendRecord(f, 1, { welcome->sessionId, { 1 }, {} });
	const auto aliceGot = Received(f, 1);
	const auto gone = Gone(Received(f, 2));
	REQUIRE(gone.size() == 1);
	CHECK(gone[0].dropId == undone.dropId);
	CHECK(gone[0].takerId == 0);
	const auto [list, last] = Listed(aliceGot);
	REQUIRE(list.size() == 1);
	CHECK(list[0].dropId == kept.dropId);

	// A save of another session (another host's, or from before this one) has none of it: the rest goes back too.
	std::this_thread::sleep_for(300ms);  // past the time between two records
	SendRecord(f, 1, { welcome->sessionId + 1, { 1 }, {} });
	const auto back = Gone(Received(f, 2));
	REQUIRE(back.size() == 1);
	CHECK(back[0].dropId == kept.dropId);
}

// The list is up to ~385 KB: a game sending records over and over must not have it sent each time.
TEST("server drops: records sent over and over are settled at most four times a second, the last one too, and the list goes once")
{
	Fixture    f;
	const auto welcome = f.Join(1, Fixture::MakeHello("Alice", 0xA));
	REQUIRE(welcome);
	JoinAs(f, 2, "Bob", 0xB);
	Clear(f, { 1, 2 });
	Drop(f, 1, Gun(1));
	const auto undone = Drop(f, 1, Gun(2));
	Clear(f, { 2 });
	for (int i = 0; i < 50; ++i) {
		SendRecord(f, 1, { welcome->sessionId, { 1, 2 }, {} });
	}
	SendRecord(f, 1, { welcome->sessionId, { 1 }, {} });  // the last: a save from before the second drop
	const auto first = Received(f, 1);
	CHECK(Count(first, MT::kDropList) == 1);
	// The last one is settled at the tick (the second drop goes back to her)...
	Packets bob;
	REQUIRE(Await(f, 2, MT::kDropGone, bob, 30s));
	const auto gone = Gone(bob);
	REQUIRE(gone.size() == 1);
	CHECK(gone[0].dropId == undone.dropId);
	// ... but not answered with the list again.
	CHECK(Count(During(f, 1, 500ms), MT::kDropList) == 0);
	std::this_thread::sleep_for(300ms);
	SendRecord(f, 1, { welcome->sessionId, { 1 }, {} });
	CHECK(Count(Received(f, 1), MT::kDropList) == 0);
}

// Two records of one player within DROP_RECORD_INTERVAL: the second waits, and what their game does meanwhile isn't in it.
namespace
{
	struct HeldRecord
	{
		Fixture       f;
		std::uint64_t session = 0;

		// Alice (1) and Bob (2); the clock stands still, and a_peer's second record in a row waits.
		explicit HeldRecord(PeerId a_peer, bool a_otherSession = false)
		{
			f.HoldClock();
			const auto welcome = f.Join(1, Fixture::MakeHello("Alice", 0xA));
			REQUIRE(welcome);
			session = welcome->sessionId;
			JoinAs(f, 2, "Bob", 0xB);
			StandBy(f, 1, Gun(1));
			StandBy(f, 2, Gun(1));
			f.Advance(1s);
			before = Drop(f, 1, Gun(1));
			Clear(f, { 1, 2 });
			const auto record = a_peer == 1 ? Protocol::DropRecord{ session, { 1 }, {} } : Protocol::DropRecord{ session, {}, {} };
			SendRecord(f, a_peer, record);
			SendRecord(f, a_peer, a_otherSession ? Protocol::DropRecord{ session + 1, {}, {} } : record);
			Clear(f, { 1, 2 });
		}

		// The record that waited is settled.
		void Settle()
		{
			f.Advance(1s);
			f.fake->Settle();
			std::this_thread::sleep_for(100ms);  // its tick
		}

		// What lies in the session, as a list sent to a player who joins now.
		std::set<std::uint32_t> Lying()
		{
			const auto carol = f.Join(3, Fixture::MakeHello("Carol", 0xC));
			REQUIRE(carol);
			SendRecord(f, 3, { carol->sessionId, {}, {} });
			std::set<std::uint32_t> out;
			for (const auto& drop : Listed(Received(f, 3)).first) {
				out.insert(drop.dropId);
			}
			return out;
		}

		Protocol::DroppedItem before;  // Alice's, lying there since before the records
	};
}

TEST("server drops: a record that waits its turn keeps what its player took meanwhile")
{
	HeldRecord h(2);
	Claim(h.f, 2, h.before.dropId);
	const auto gone = Gone(Received(h.f, 2));
	REQUIRE(gone.size() == 1);
	CHECK(gone[0].takerId != 0);
	Clear(h.f, { 1, 2 });
	h.Settle();
	CHECK(Placed(Received(h.f, 1)).empty());  // not laid down again: Bob has it
	CHECK(h.Lying().empty());
}

TEST("server drops: a record that waits its turn keeps what its player dropped meanwhile, one of another session too")
{
	for (const bool other : { false, true }) {
		HeldRecord h(1, other);
		const auto drop = Drop(h.f, 1, Gun(2));
		Clear(h.f, { 1, 2 });
		h.Settle();
		const auto gone = Gone(Received(h.f, 2));
		CHECK(std::ranges::none_of(gone, [&](const auto& a_gone) { return a_gone.dropId == drop.dropId; }));
		CHECK(h.Lying().contains(drop.dropId));  // else it is in nobody's world
	}
}

TEST("server drops: a record that waits its turn leaves an item its player took and gave back lying there")
{
	HeldRecord h(2);
	Claim(h.f, 2, h.before.dropId);
	Claim(h.f, 2, h.before.dropId, Protocol::DropClaim::kGiveBack);
	Clear(h.f, { 1, 2 });
	h.Settle();
	CHECK(Gone(Received(h.f, 1)).empty());
	CHECK((h.Lying() == std::set<std::uint32_t>{ h.before.dropId }));
}

// The offer goes out, the record that waited is settled, and only then does the game's answer come: its item has left its
// world by then, so an offer dropped meanwhile would leave the item nowhere.
TEST("server drops: a record settled between an offer and its answer leaves the offer waiting, a drop's and a gift's")
{
	for (const bool gift : { false, true }) {
		HeldRecord h(1);
		auto       item = Gun(2);
		if (gift) {
			item.holder = 0x000DEAD1;
		}
		const auto offer = Offer(h.f, 1, item);
		REQUIRE(offer.dropId != 0);
		h.Settle();
		CHECK(Gone(Received(h.f, 1)).empty());
		Claim(h.f, 1, offer.dropId, Protocol::DropClaim::kPlaced);
		const auto bob = Placed(Received(h.f, 2));
		REQUIRE(bob.size() == 1);
		CHECK(bob[0].dropId == offer.dropId);
		CHECK(h.Lying().contains(offer.dropId));
	}
}

// An offer from before the record is settled by it as ever: the game that said the record had forgotten the item it offered.
TEST("server drops: a record that waited still settles an offer from before it came")
{
	HeldRecord h(1);
	h.Settle();
	Clear(h.f, { 1, 2 });
	const auto offer = Offer(h.f, 1, Gun(2));
	h.f.Advance(1s);
	SendRecord(h.f, 1, { h.session, { 1, 2 }, {} });  // answered at once: her world swapped it out
	CHECK(Placed(Received(h.f, 2)).size() == 1);
	const auto second = Offer(h.f, 1, Gun(3));
	SendRecord(h.f, 1, { h.session, { 1, 2 }, {} });  // waits
	CHECK(Gone(Received(h.f, 1)).empty());
	h.Settle();
	const auto gone = Gone(Received(h.f, 1));
	REQUIRE(gone.size() == 1);
	CHECK(gone[0].dropId == second.dropId);
	CHECK(h.Lying().contains(offer.dropId));
}

// "Take all" from a big chest, or a long fight, can spend a player's event budget: a drop or a claim dropped then would
// leave an item in no inventory, or in two.
TEST("server drops: reports and claims get through while the player's event budget is spent")
{
	Fixture f;
	JoinAs(f, 1, "Alice", 0xA);
	JoinAs(f, 2, "Bob", 0xB);
	Clear(f, { 1, 2 });
	const auto spend = [&](PeerId a_peer) {
		for (int i = 0; i < 600; ++i) {
			f.fake->Deliver(a_peer, Protocol::Encode(Protocol::PlayerStatus{}, MT::kReportStatus));
		}
	};
	spend(1);
	const auto drop = Drop(f, 1, Gun(1));
	CHECK(f.Logged("sends too many events"));
	const auto bobGot = Placed(Received(f, 2));
	REQUIRE(bobGot.size() == 1);
	CHECK(bobGot[0].dropId == drop.dropId);
	spend(2);
	Claim(f, 2, drop.dropId);
	const auto gone = Gone(Received(f, 1));
	REQUIRE(gone.size() == 1);
	CHECK(gone[0].takerId != 0);
	spend(2);
	Claim(f, 2, drop.dropId, Protocol::DropClaim::kGiveBack);
	CHECK(Placed(Received(f, 1)).size() == 1);
}

TEST("server drops: what lies in the session, and who took what, survive the host's server restarting")
{
	const TempSessionFile file;
	Server::Options       options;
	options.sessionFile = file.path.string();
	Protocol::DroppedItem lying;
	Protocol::DroppedItem taken;
	std::uint64_t         session = 0;
	{
		Fixture    f{ options };
		const auto welcome = f.Join(1, Fixture::MakeHello("Alice", 0xA));
		REQUIRE(welcome);
		session = welcome->sessionId;
		JoinAs(f, 2, "Bob", 0xB);
		Clear(f, { 1, 2 });
		lying = Drop(f, 1, Gun(1));
		taken = Drop(f, 1, Gun(2));
		Claim(f, 2, taken.dropId);
		Clear(f, { 1, 2 });
	}  // stopping saves
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->drops.size() == 2);
	{
		Fixture    f{ options };
		const auto welcome = f.Join(1, Fixture::MakeHello("Alice", 0xA));
		REQUIRE(welcome);
		CHECK(welcome->sessionId == session);
		JoinAs(f, 2, "Bob", 0xB);
		Clear(f, { 1, 2 });
		SendRecord(f, 1, { session, { 1, 2 }, {} });
		const auto [list, last] = Listed(Received(f, 1));
		REQUIRE(list.size() == 1);
		CHECK(list[0] == lying);
		// Bob's save from before his take still puts it back after the restart.
		SendRecord(f, 2, { session, {}, {} });
		const auto [bobList, bobLast] = Listed(Received(f, 2));
		CHECK(bobList.size() == 2);
		const auto back = Placed(Received(f, 1));
		REQUIRE(back.size() == 1);
		CHECK(back[0].dropId == taken.dropId);
		// And a new drop doesn't take a number the old session used.
		const auto next = Drop(f, 1, Gun(3));
		CHECK(next.dropId > taken.dropId);
	}
}

TEST("server drops: a joiner's drops wait for their welcome, and a broken one is ignored")
{
	Fixture f;
	JoinAs(f, 1, "Alice", 0xA);
	f.fake->Connect(2);
	f.fake->Deliver(2, Protocol::Encode(Gun(1), MT::kReportDrop));  // before any hello
	auto broken = Gun(2);
	broken.count = 0;
	f.fake->Deliver(1, Protocol::Encode(broken, MT::kReportDrop));
	CHECK(Placed(Received(f, 1)).empty());
}

// A drop is made where its dropper stands: one reported far from them (at another player's feet across the map, by a
// modified game) is refused to them alone, and kept by their game as the ordinary item it was. One made just before they
// went through a door, or fast travelled, is still theirs to give for a while.
TEST("server drops: a drop or gift far from its dropper is refused; one made just before they changed place is kept")
{
	Fixture f;
	const auto alice = JoinAs(f, 1, "Alice", 0xA);
	JoinAs(f, 2, "Bob", 0xB);
	Clear(f, { 1, 2 });
	// Never said where she is: near nothing.
	f.fake->Deliver(1, Protocol::Encode(Gun(1), MT::kReportDrop));
	auto refused = Placed(Received(f, 1));
	REQUIRE(refused.size() == 1);
	CHECK(refused[0].dropId == 0);
	// Across the map from her.
	StandAt(f, 1, 0, 0x0000003C, 10000.0f, 10000.0f, 0.0f);
	f.fake->Deliver(1, Protocol::Encode(Gun(2), MT::kReportDrop));
	refused = Placed(Received(f, 1));
	REQUIRE(refused.size() == 1);
	CHECK(refused[0].dropId == 0);
	CHECK(refused[0].nonce == 2);
	// In an interior, at the same coordinates: another space.
	auto inside = Gun(3);
	inside.worldspace = 0;
	inside.cell = 0x0001F2A5;
	StandBy(f, 1, Gun(3));
	f.fake->Deliver(1, Protocol::Encode(inside, MT::kReportDrop));
	refused = Placed(Received(f, 1));
	REQUIRE(refused.size() == 1);
	CHECK(refused[0].dropId == 0);
	CHECK(f.Logged(std::format("refused player {}'s drop far from them", alice)));
	CHECK(f.LoggedCount("drop far from them") == 1);  // once a connection
	CHECK(Placed(Received(f, 2)).empty());

	// Honest: she drops it where she stands, then goes through a door before it settles.
	StandBy(f, 1, Gun(4));
	StandAt(f, 1, 0x0001F2A5, 0, 0.0f, 0.0f, 0.0f);
	f.fake->Deliver(1, Protocol::Encode(Gun(4), MT::kReportDrop));
	const auto kept = Placed(Received(f, 1));
	REQUIRE(kept.size() == 1);
	CHECK(kept[0].dropId != 0);
	// ...but not once that grace is over.
	f.HoldClock();
	f.Advance(std::chrono::seconds(31));
	f.fake->Deliver(1, Protocol::Encode(Gun(5), MT::kReportDrop));
	refused = Placed(Received(f, 1));
	REQUIRE(refused.size() == 1);
	CHECK(refused[0].dropId == 0);
}

// Four games: every gun dropped from the Pip-Boy by a player whose old gun lies there too is told to each of them, the late
// one with the list, though each drop has the ID the one before it had (the engine gives a freed ID out again).
TEST("server drops: drops that have the last one's ID each reach three games and a late joiner")
{
	Fixture f;
	JoinAs(f, 1, "Alice", 0xA);
	JoinAs(f, 2, "Bob", 0xB);
	JoinAs(f, 3, "Carol", 0xC);
	Clear(f, { 1, 2, 3 });

	using Ref = DropBook::LooseSeen::Ref;
	const Ref           old{ 0xFF000900, 1, 50.0f };
	DropBook::LooseSeen seen;
	seen.Opened(std::vector{ old });
	std::size_t told = 0;
	for (std::uint32_t i = 0; i < 3; ++i) {
		const std::vector<Ref> lying{ old, { 0xFF000801, 2 + i, 80.0f } };
		const auto             found = seen.Pick(lying);
		if (found && lying[*found].id == 0xFF000801) {
			Drop(f, 1, Gun(100 + i));  // reported, offered and swapped: its ID is free again
			++told;
		}
	}
	CHECK(told == 3);
	CHECK(Placed(Received(f, 2)).size() == 3);
	CHECK(Placed(Received(f, 3)).size() == 3);
	const auto dave = f.Join(4, Fixture::MakeHello("Dave", 0xD));
	REQUIRE(dave);
	SendRecord(f, 4, { dave->sessionId, {}, {} });
	CHECK(Listed(Received(f, 4)).first.size() == 3);
}
