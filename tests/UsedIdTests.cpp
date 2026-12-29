// A runtime reference's ID is used again once it is gone (src/game/UsedIds.h): what our game, a friend's and the server
// kept of the creature that had it before is never told of the one that has it now.

#include "ServerFixture.h"

#include "game/KilledHere.h"
#include "game/MirrorGear.h"
#include "game/SpawnBook.h"

#include <chrono>
#include <map>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t RAIDER = 0x0001D4D2;   // plugin NPC bases
	constexpr std::uint32_t ROBOT = 0x00101010;
	constexpr std::uint32_t USED = 0xFF001234;     // the ID both creatures have, one after the other
	constexpr std::uint32_t FIRST = 0x00100007;    // their handles
	constexpr std::uint32_t SECOND = 0x00200007;
	constexpr std::uint32_t KNIFE = 0x0002F21A;
	const std::vector<Protocol::ItemMod> SAWS{ { 0x0100A102, 0, 0 } };

	const auto T0 = SpawnBook::Clock::time_point{} + 1h;

	Protocol::Spawn SpawnOf(std::uint32_t a_id, std::uint32_t a_base)
	{
		return { 0, a_id, a_base, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f };
	}

	// One game: what it shares, what it knows of the others' spawns and of their gear, as Session feeds them.
	struct Game
	{
		std::uint32_t                                    us = 0;
		SpawnBook::Ours                                  ours;
		SpawnBook::Theirs                                theirs;
		MirrorGear::Known                                gear;
		std::map<std::uint32_t, Protocol::NpcEquipment>  told;  // the last gear report heard of each

		void Hear(const std::vector<std::vector<std::uint8_t>>& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (Protocol::PeekType(packet) == MT::kSpawned) {
					const auto spawn = *Protocol::DecodeSpawn(packet);
					if (theirs.Add(spawn, us)) {
						gear.Forget(spawn.refId);
					}
				} else if (Protocol::PeekType(packet) == MT::kActorOwners) {
					const auto owners = Protocol::DecodeOwners(packet);
					for (const auto& owner : *owners) {
						if (!ours.Answered(owner.refId, owner.playerId, us, T0) && owner.playerId == 0) {
							theirs.Gone(owner.refId);
							gear.Forget(owner.refId);
						}
					}
				} else if (Protocol::PeekType(packet) == MT::kNpcEquipment) {
					const auto report = *Protocol::DecodeNpcEquipment(packet);
					told[report.refId] = report;
					gear.gear[report.refId] = report.items;
					if (report.modsRead && !report.actorMods.empty()) {
						gear.mods[report.refId].Want(report.actorMods);
					}
				} else if (Protocol::PeekType(packet) == MT::kActorDied) {
					theirs.Died(Protocol::DecodeActorDeath(packet)->refId);
				}
			}
		}

		// Its scan meets the runtime creature a_handle under a_local: the spawn id to report it as, if it is to be.
		std::optional<std::uint32_t> Scan(std::uint32_t a_local, std::uint32_t a_handle, SpawnBook::Clock::time_point a_now)
		{
			return ours.Offer(a_local, a_handle, a_now, [&](std::uint32_t a_id) { return theirs.Knows(a_id); });
		}
	};

	auto Gear(std::uint32_t a_id, std::vector<std::uint32_t> a_items, std::vector<Protocol::ItemMod> a_mods)
	{
		return Protocol::Encode(Protocol::NpcEquipment{ 0, a_id, std::move(a_items), true, std::move(a_mods), 0 }, MT::kReportNpcEquipment);
	}
}

TEST("used ids: a plugin's reference is known by its ID, a runtime one by its handle too")
{
	CHECK(UsedIds::Of(USED, FIRST) != UsedIds::Of(USED, SECOND));
	CHECK(UsedIds::Of(0x0001A2B3, FIRST) == UsedIds::Of(0x0001A2B3, SECOND));  // unloaded and back
}

TEST("used ids: a copy placed under the last one's ID is given its owner's gear afresh")
{
	RolledGear::Given book;
	constexpr std::uint32_t NPC = 0xFE000123;
	book.Set(NPC, UsedIds::Of(USED, FIRST), { KNIFE });
	CHECK(book.Of(NPC, UsedIds::Of(USED, FIRST)) == std::vector<std::uint32_t>{ KNIFE });
	CHECK(book.Of(NPC, UsedIds::Of(USED, SECOND)).empty());  // another copy: never given the knife yet
	book.Set(NPC, UsedIds::Of(0x0001A2B3, FIRST), { KNIFE });
	CHECK(!book.Of(NPC, UsedIds::Of(0x0001A2B3, SECOND)).empty());  // a plugin's: the same one
}

TEST("used ids: a creature that stood through its kill is reported when it dies later, and so is another under its ID")
{
	const UsedIds::Reference first{ USED, FIRST }, second{ USED, SECOND };
	Spawns::KilledHereBook   killed;
	CopyKill::Book           kills;
	auto                     now = CopyKill::Clock::time_point{} + 1h;

	// The kill lands: its death is ours, once.
	killed.Add(first);
	CHECK(killed.Is(first));
	CHECK(killed.Take(first));
	CHECK(!killed.Take(first));

	// It stands through every kill, and is given up on. Its own death, a minute later, goes to the friends.
	kills.Add(USED);
	auto verdict = CopyKill::Verdict::kNone;
	for (int frame = 0; frame < 100000 && verdict != CopyKill::Verdict::kGiveUp; ++frame, now += 16ms) {
		verdict = kills.Judge(USED, { .there = true, .deadHere = false, .inWorld = true, .loaded = true }, now);
		killed.Judged(USED, verdict, true);
		if (verdict == CopyKill::Verdict::kKill) {
			killed.Add(first);
		}
	}
	REQUIRE(verdict == CopyKill::Verdict::kGiveUp);
	CHECK(!killed.Is(first));
	CHECK(!killed.Take(first));

	// Killed, and gone before its death event: another with its ID dies, and that death is no friend's word come back.
	killed.Add(first);
	CHECK(!killed.Is(second));
	CHECK(!killed.Take(second));
	CHECK(killed.Size() == 0);
	killed.Add(first);
	killed.Judged(USED, CopyKill::Verdict::kDone, false);
	CHECK(killed.Size() == 0);
	// Gone as its death is looked at: known by its ID.
	killed.Add(first);
	CHECK(killed.Take({ USED, 0 }));
}

TEST("used ids: what we knew of an ended spawn's gear goes with it, but a loan its copy still has on")
{
	MirrorGear::Known known;
	known.gear[USED] = { KNIFE };
	known.frame[USED] = 0x0019DED9;
	known.rolled[USED].refId = USED;
	for (int i = 0; i < RolledGear::MAX_DRESSINGS; ++i) {
		known.dressings.Dressed(USED, true);
	}
	known.given.Set(USED, UsedIds::Of(USED, FIRST), { KNIFE });
	known.mods[USED].Want(SAWS);
	known.noScript.insert(USED);
	known.redresses[USED] = 2;
	known.names[USED] = "Rusty";
	known.loans[USED].taken = { KNIFE };
	CHECK(known.Knows(USED));
	CHECK(!known.dressings.May(USED));
	known.Forget(USED);
	CHECK(!known.Knows(USED));
	CHECK(known.dressings.May(USED));

	known.loans[USED].lent = { KNIFE };
	known.Forget(USED);
	CHECK(known.loans.contains(USED));  // given back as its mirror is let go of
}

TEST("used ids: a creature made under a shared one's ID is a new spawn for three games and a late joiner")
{
	Fixture f;
	Game    alice, bob, carol, dave;
	alice.us = JoinAs(f, 1, "Alice");
	bob.us = JoinAs(f, 2, "Bob");
	carol.us = JoinAs(f, 3, "Carol");
	Clear(f, { 1, 2, 3 });

	// Alice's game made a robot with saws; hers to run, and the others know its parts.
	const auto robot = alice.Scan(USED, FIRST, T0);
	REQUIRE(robot);
	CHECK(*robot == USED);
	f.fake->Deliver(1, Protocol::Encode(SpawnOf(*robot, ROBOT), MT::kReportSpawn));
	f.fake->Deliver(1, Gear(*robot, { KNIFE }, SAWS));
	alice.Hear(Received(f, 1));
	bob.Hear(Received(f, 2));
	carol.Hear(Received(f, 3));
	REQUIRE(alice.ours.IdOf(USED) == *robot);
	CHECK(bob.told.at(*robot).actorMods == SAWS);
	f.fake->Deliver(2, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { *robot, Protocol::ClaimReason::kInteract } }));  // Bob fights it

	// It is deleted and the game makes a raider with its ID before the next scan: at once a new spawn, by an id of its own.
	const auto raider = alice.Scan(USED, SECOND, T0 + 250ms);
	REQUIRE(raider);
	CHECK(*raider != *robot);
	CHECK(alice.ours.IdOf(USED) == 0);
	CHECK(!alice.ours.Holds(*robot));  // no scan names it any more: NpcSync releases it
	f.fake->Deliver(1, Protocol::EncodeRelease(std::vector<std::uint32_t>{ *robot }));
	f.fake->Deliver(1, Protocol::Encode(SpawnOf(*raider, RAIDER), MT::kReportSpawn));
	f.fake->Deliver(1, Gear(*raider, { KNIFE }, {}));
	// Bob's kill of the robot comes late: it is over, and the raider lives.
	f.fake->Deliver(2, Protocol::Encode(Protocol::ActorDeath{ *robot, 999, true, 1000.0f, 2000.0f, 100.0f }, MT::kReportDeath));
	Sync(f, 2);
	alice.Hear(Received(f, 1));
	bob.Hear(Received(f, 2));
	carol.Hear(Received(f, 3));
	dave.us = JoinAs(f, 4, "Dave");
	dave.Hear(Received(f, 4));
	CHECK(alice.ours.IdOf(USED) == *raider);
	for (auto* game : { &bob, &carol, &dave }) {
		REQUIRE(game->theirs.Find(*raider));
		CHECK(!game->theirs.Find(*raider)->dead);
		CHECK(!game->theirs.Find(*raider)->gone);
		CHECK(game->told.at(*raider).actorMods.empty());
		CHECK(!game->gear.mods.contains(*raider));
		CHECK(!game->gear.Knows(*robot));
	}
	CHECK(!dave.theirs.Knows(*robot));
}

TEST("used ids: a refusal of the creature that had the ID before is not waited out")
{
	Game game;
	game.us = 1;
	REQUIRE(game.Scan(USED, FIRST, T0));
	CHECK(game.ours.Answered(USED, 0, game.us, T0 + 1s));  // over: it died, or was let go of
	CHECK(!game.Scan(USED, FIRST, T0 + 2s));               // the same one waits
	const auto other = game.Scan(USED, SECOND, T0 + 2s);
	REQUIRE(other);
	CHECK(*other != USED);
}

TEST("used ids: the server forgets a robot spawn's parts as it is let go of or its player leaves, so the next under its id has its own")
{
	Fixture f;
	Game    alice, bob, carol, dave;
	alice.us = JoinAs(f, 1, "Alice");
	bob.us = JoinAs(f, 2, "Bob");
	carol.us = JoinAs(f, 3, "Carol");
	const auto share = [&](PeerId a_peer, std::uint32_t a_base, std::vector<Protocol::ItemMod> a_mods) {
		f.fake->Deliver(a_peer, Protocol::Encode(SpawnOf(USED, a_base), MT::kReportSpawn));
		f.fake->Deliver(a_peer, Gear(USED, { KNIFE }, std::move(a_mods)));
		Sync(f, a_peer);
	};
	share(1, ROBOT, SAWS);
	carol.Hear(Received(f, 3));
	CHECK(carol.told.at(USED).actorMods == SAWS);

	// Let go of, and then a raider of Alice's own under the same id: no saws on it, in any game.
	f.fake->Deliver(1, Protocol::EncodeRelease(std::vector<std::uint32_t>{ USED }));
	share(1, RAIDER, {});
	carol.Hear(Received(f, 3));
	CHECK(carol.told.at(USED).actorMods.empty());
	CHECK(!carol.gear.mods.contains(USED));

	// A robot again, whose player leaves; then Bob's raider has the id.
	f.fake->Deliver(1, Protocol::EncodeRelease(std::vector<std::uint32_t>{ USED }));
	share(1, ROBOT, SAWS);
	f.fake->Drop(1);
	Sync(f, 2);
	share(2, RAIDER, {});
	carol.Hear(Received(f, 3));
	CHECK(carol.told.at(USED).actorMods.empty());
	CHECK(!carol.gear.mods.contains(USED));
	dave.us = JoinAs(f, 4, "Dave");
	dave.Hear(Received(f, 4));
	CHECK(dave.told.at(USED).actorMods.empty());
}
