// What a game believes of another player's changes to its world (src/game/RemoteEdits.h), and the
// budget the server keeps per player (common/TokenBucket.h). The end-to-end cases, with a real server
// between the players, are in ServerWorldTests.cpp ("host authority").

#include "Test.h"

#include "TokenBucket.h"
#include "game/CopyHealth.h"
#include "game/DeathReports.h"
#include "game/RemoteEdits.h"

#include <chrono>
#include <limits>
#include <algorithm>
#include <map>
#include <vector>

using namespace RemoteEdits;
using FoundDead::Npc;

namespace
{
	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
	constexpr float INF = std::numeric_limits<float>::infinity();

	constexpr Npc RAIDER{};
	constexpr Npc JARED{ .unique = true };  // a boss of a story quest
	constexpr Npc PRESTON{ .unique = true, .essential = true };
	constexpr Npc PROTECTED{ .essential = true };
	constexpr Npc RADIANT_TARGET{ .questAlias = true };  // a generic raider a radiant quest sent us after
}

TEST("remote edits: a friend's game switches on a generic NPC in ours, a story character only with a shared story")
{
	CHECK(MaySwitchOn(false, RAIDER));  // the mole rats that burrow up at Red Rocket
	CHECK(!MaySwitchOn(false, PRESTON));
	CHECK(!MaySwitchOn(false, RADIANT_TARGET));
	CHECK(MaySwitchOn(true, PRESTON));
	CHECK(MaySwitchOn(true, RADIANT_TARGET));
}

TEST("remote edits: an NPC off here that a friend's game switched on and killed is switched on to die, once its cell is drawn")
{
	CHECK(SwitchOnToKill(true, false, true, false, RAIDER));  // the Red Rocket mole rat their game enabled and killed at once
	CHECK(!SwitchOnToKill(true, false, false, false, RAIDER));  // not drawn here yet: waits
	CHECK(!SwitchOnToKill(false, false, true, false, RAIDER));  // on already: the kill takes it as it is
	CHECK(!SwitchOnToKill(true, true, true, false, RAIDER));  // deleted here
	CHECK(!SwitchOnToKill(true, false, true, false, PRESTON));  // our own story's character stays off
	CHECK(SwitchOnToKill(true, false, true, true, PRESTON));  // unless the story is shared
}

TEST("remote edits: an NPC off here that a quest of ours still has to start with alive waits for that start before it is killed (GitHub #865)")
{
	constexpr std::uint32_t CARAVAN_FLAGS = 0x280;  // DLC01MQ01Caravan's Ada, Porter and Hurtz: Allow Disabled, Allow Reserved
	// Automatron's caravan never started in the joiner's game: Porter's kill waits, or the caravan (and Ada) never could
	CHECK(KillWaitsForStart({ .flags = CARAVAN_FLAGS }));
	// once it runs here (its start-up stage switched Porter on), or ran here once, the kill goes ahead
	CHECK(!KillWaitsForStart({ .flags = CARAVAN_FLAGS, .running = true }));
	CHECK(!KillWaitsForStart({ .flags = CARAVAN_FLAGS, .anyStageDone = true }));
	CHECK(!KillWaitsForStart({ .flags = CARAVAN_FLAGS, .completed = true }));
	// an alias that takes the dead, or that the quest can start without, is no reason to wait
	CHECK(!KillWaitsForStart({ .flags = CARAVAN_FLAGS | ALIAS_ALLOW_DEAD }));
	CHECK(!KillWaitsForStart({ .flags = CARAVAN_FLAGS | ALIAS_OPTIONAL }));
	CHECK(ALIAS_OPTIONAL == 0x2 && ALIAS_ALLOW_DEAD == 0x10);  // BGSBaseAlias::FLAGS kOptional, kAllowDead
}

TEST("remote edits: a friend's kill kills anyone but our own story's unique or essential characters, unless they saw it")
{
	CHECK(MayKill(false, RAIDER, false));
	CHECK(MayKill(false, RADIANT_TARGET, false));  // radiant quests alias generic enemies: still everyone's kill
	CHECK(!MayKill(false, JARED, false));
	CHECK(!MayKill(false, PROTECTED, false));
	CHECK(MayKill(false, JARED, true));   // the reporter stood beside him
	CHECK(MayKill(true, PRESTON, false)); // a shared story: the host's story is everyone's (a replay, or the host's own report)
	CHECK(!MayKill(true, PRESTON, false, true));  // a friend's game just now, nowhere near: not even with a shared story
	CHECK(MayKill(true, PRESTON, true, true));    // unless they were there
	CHECK(MayKill(true, RAIDER, false, true));     // anyone else dies as ever
	CHECK(!MayKill(false, JARED, false, true));
}

TEST("remote edits: a friend's companion is brought to us only beside its owner's stand-in")
{
	CHECK(OwnerNear(0.0f));
	CHECK(OwnerNear(1500.0f));
	CHECK(!OwnerNear(1501.0f));
	CHECK(!OwnerNear(NaN));
	CHECK(!OwnerNear(INF));

	const Spot dogmeat{ 0, 0x3C, 1000.0f, 1000.0f, 0.0f };
	CHECK(OwnerNear(Spot{ 0, 0x3C, 1300.0f, 1400.0f, 0.0f }, dogmeat));
	CHECK(!OwnerNear(Spot{ 0, 0x3C, 9000.0f, 1000.0f, 0.0f }, dogmeat));  // the owner is across the map
	CHECK(!OwnerNear(Spot{ 0x1F00, 0, 1000.0f, 1000.0f, 0.0f }, dogmeat));  // inside somewhere: the same numbers are nowhere near
	CHECK(!OwnerNear(std::nullopt, dogmeat));  // never heard from
}

TEST("remote edits: a death is witnessed from the actor's own cell or worldspace, within range of our copy")
{
	CHECK(Witnessed(true, 8192.0f));
	CHECK(!Witnessed(true, 8193.0f));
	CHECK(!Witnessed(false, 10.0f));
	CHECK(!Witnessed(true, NaN));

	const Spot boss{ 0x0001F00D, 0, 100.0f, 200.0f, 0.0f };  // inside Corvega
	CHECK(Witnessed(Spot{ 0x0001F00D, 0, 900.0f, 200.0f, 0.0f }, boss));
	CHECK(!Witnessed(Spot{ 0, 0x3C, 100.0f, 200.0f, 0.0f }, boss));  // outside the door, same numbers
	CHECK(!Witnessed(std::nullopt, boss));  // a replay from the session: nobody is known to have seen it
}

TEST("remote edits: a corpse is moved to where it fell for the reporter only from close by")
{
	CHECK(MayMoveCorpse(0.0f));
	CHECK(MayMoveCorpse(4096.0f));
	CHECK(!MayMoveCorpse(4097.0f));
	CHECK(!MayMoveCorpse(NaN));
	CHECK(!MayMoveCorpse(INF));
}

TEST("remote edits: a friend's pickup is live only with their stand-in near the item, ours or where their game had it")
{
	constexpr std::uint32_t WORLD = 0x3C, OTHER_WORLD = 0x0001F000, VAULT = 0x0001A2B3;
	const Spot              picker{ 0, WORLD, 100.0f, 200.0f, 0.0f };
	const Spot              ourItem{ 0, WORLD, 100.0f + PICKUP_REACH, 200.0f, 0.0f };  // at the reach: near
	const Spot              farItem{ 0, WORLD, 100.0f + PICKUP_REACH + 1.0f, 200.0f, 0.0f };
	const Spot              inVault{ VAULT, 0, 100.0f, 200.0f, 0.0f };  // the same numbers in another space are nowhere near

	CHECK(PickupNear(picker, ourItem, std::nullopt));
	CHECK(!PickupNear(picker, farItem, std::nullopt));
	CHECK(!PickupNear(picker, inVault, std::nullopt));
	CHECK(!PickupNear(picker, Spot{ 0, OTHER_WORLD, 100.0f, 200.0f, 0.0f }, std::nullopt));
	CHECK(PickupNear(Spot{ VAULT, 0, 0.0f, 0.0f, 0.0f }, inVault, std::nullopt));

	// Our own copy of the item is what counts when we have it: where their game says it lay is theirs to say.
	CHECK(!PickupNear(picker, farItem, picker));
	CHECK(PickupNear(picker, ourItem, farItem));
	// With none of ours (its cell isn't loaded here), where their game had it.
	CHECK(PickupNear(picker, std::nullopt, ourItem));
	CHECK(!PickupNear(picker, std::nullopt, farItem));

	// Nothing to measure: a picker who never said where they are, or an item with no place anywhere.
	CHECK(!PickupNear(std::nullopt, ourItem, ourItem));
	CHECK(!PickupNear(picker, std::nullopt, std::nullopt));
	CHECK(!PickupNear(Spot{ 0, WORLD, NaN, 200.0f, 0.0f }, ourItem, std::nullopt));

	// A pickup says its place only when it has one.
	CHECK(!SpotOf(Protocol::RefPickedUp{ 0x0001F00D, 2 }).has_value());
	const auto said = SpotOf(Protocol::RefPickedUp{ 0x0001F00D, 2, true, VAULT, 0, { 1.0f, 2.0f, 3.0f } });
	REQUIRE(said);
	CHECK(said->cell == VAULT);
	CHECK(said->worldspace == 0u);
	CHECK(said->x == 1.0f);
	CHECK(said->y == 2.0f);
	CHECK(said->z == 3.0f);
}

TEST("remote edits: a friend's explosion goes off near us whoever stands beside it, or beside an NPC we run, if a throw could make it")
{
	const Spot us{ 0, 0x3C, 1000.0f, 1000.0f, 0.0f };
	CHECK(SetOff({ 0, 0x3C, 1050.0f, 1000.0f, 0.0f }, us, 500.0f) == Blast::kSetOff);  // at our feet: the raiders beside us die here too
	CHECK(SetOff({ 0, 0x3C, 7000.0f, 1000.0f, 0.0f }, us, 500.0f) == Blast::kSetOff);  // 6000 away
	CHECK(SetOff({ 0, 0x3C, 7001.0f, 1000.0f, 0.0f }, us, 500.0f) == Blast::kAway);
	CHECK(SetOff({ 0x1F00, 0, 1000.0f, 1000.0f, 0.0f }, us, 500.0f) == Blast::kAway);  // inside somewhere, same numbers
	CHECK(SetOff({ 0, 0x3C, NaN, 1000.0f, 0.0f }, us, 500.0f) == Blast::kAway);

	// Far from our player, beside an NPC our game runs: the reporter left that NPC's blow to us, so it goes off for it.
	CHECK(SetOff({ 0, 0x3C, 12000.0f, 1000.0f, 0.0f }, us, 500.0f, true) == Blast::kSetOff);
	CHECK(SetOff({ 0x1F00, 0, 12000.0f, 1000.0f, 0.0f }, us, 500.0f, true) == Blast::kAway);  // never in another space
	CHECK(SetOff({ 0, 0x3C, 12000.0f, 1000.0f, 0.0f }, us, 3000.0f, true) == Blast::kNotThrown);

	// Radii no throw has: refused wherever it is.
	CHECK(SetOff(us, us, 1024.0f) == Blast::kSetOff);
	CHECK(SetOff(us, us, 1025.0f) == Blast::kNotThrown);  // a nuke, an artillery strike
	CHECK(SetOff(us, us, 0.0f) == Blast::kNotThrown);
	CHECK(SetOff(us, us, -1.0f) == Blast::kNotThrown);
	CHECK(SetOff(us, us, NaN) == Blast::kNotThrown);
	CHECK(SetOff(us, us, INF) == Blast::kNotThrown);
}

TEST("remote edits: a friend's explosion set off by an NPC we have no copy of is no blast of ours; a player's or a mirrored NPC's is")
{
	CHECK(SourceHere(0, 0));                    // the friend's own throw
	CHECK(SourceHere(0x0001F00D, 0x0001F00D));  // a plugin's NPC, mirrored here
	CHECK(SourceHere(0xFF000123, 0xFF004567));  // a spawn, and our copy of it
	CHECK(!SourceHere(0xFF000123, 0));          // a spawn never placed here (a DLC's NPC we lack): a fight we can't see
}

TEST("remote edits: an explosion's blow on a copy is the owner's exactly when that explosion goes off in the owner's game")
{
	using namespace std::chrono_literals;
	const auto t = std::chrono::steady_clock::time_point{} + 100s;
	const Spot blast{ 0, 0x3C, 1000.0f, 1000.0f, 0.0f };
	// Reported (the gate passed it): the owner's game sets it off beside its NPC wherever its player is.
	CHECK(DealtThere(Seen{ blast, 500.0f, Fate::kShared, t }));
	// A world trap's, a destructible object's own: every game sets its own off.
	CHECK(DealtThere(Seen{ blast, 300.0f, Fate::kEachOwn, t }));
	// Ours alone (kept: the server might not have passed it on; or no watch, no owner of ours): dealt nowhere else.
	CHECK(!DealtThere(Seen{ blast, 500.0f, Fate::kOurs, t }));
}

TEST("remote edits: with our hit events missing, a blast's drop on a copy is the owner's when shared, ours when ours alone, and nobody's when a friend's NPC set it off")
{
	const Spot blast{ 0, 0x3C, 1000.0f, 1000.0f, 0.0f };
	// Our grenade, reported: it goes off in the owner's game too, which deals its blow there. Booked ours as well, the NPC
	// took it twice.
	CHECK(BlastBlowWithoutEvents(Seen{ .at = blast, .radius = 300.0f, .fate = Fate::kShared, .ours = true }) == BlastBlow::kOwners);
	// A world trap's: every game sets its own off.
	CHECK(BlastBlowWithoutEvents(Seen{ .at = blast, .radius = 300.0f, .fate = Fate::kEachOwn }) == BlastBlow::kOwners);
	// Our missile, kept here alone: its splash on the raiders beside the one aimed at is ours, or it was healed back.
	CHECK(BlastBlowWithoutEvents(Seen{ .at = blast, .radius = 300.0f, .fate = Fate::kOurs, .ours = true }) == BlastBlow::kOurs);
	// A grenade set off here by an NPC a friend runs, not shared: no blow of ours, so the drop is given back (the NPC's
	// own game throws its own grenade).
	CHECK(BlastBlowWithoutEvents(Seen{ .at = blast, .radius = 300.0f, .fate = Fate::kOurs, .ours = false }) == BlastBlow::kNone);
}

TEST("remote edits: each blow of an explosion is dealt in exactly one game, whichever game runs the NPC and wherever its player stands")
{
	using namespace std::chrono_literals;
	const auto t = std::chrono::steady_clock::time_point{} + 100s;
	// Alice's grenade lands beside a raider Bob's game runs. Alice's game has a copy of it; Bob's has the raider.
	const Spot grenade{ 0, 0x3C, 1000.0f, 1000.0f, 0.0f };
	const Spot alice{ 0, 0x3C, 1500.0f, 1000.0f, 0.0f };
	for (const float bobAway : { 0.0f, 5000.0f, 6001.0f, 20000.0f }) {
		const Spot bob{ 0, 0x3C, 1000.0f + bobAway, 1000.0f, 0.0f };
		ReportGate gate;
		const bool sent = gate.Pass(Distance(grenade, alice), 500.0f, t);
		const Seen seen{ grenade, 500.0f, sent ? Fate::kShared : Fate::kOurs, t };
		const bool aliceDeals = !DealtThere(seen);  // her copy's blow, reported as her hit's damage
		const bool bobDeals = sent && SetOff(grenade, bob, 500.0f, true) == Blast::kSetOff;  // the raider beside it in his game
		CHECK(sent);
		CHECK(aliceDeals != bobDeals);
	}
	// Past her budget: not sent, so it goes off in no other game, and her game deals the copy's blow.
	ReportGate gate;
	int        kept = 0;
	for (int i = 0; i < 40; ++i) {
		const bool sent = gate.Pass(500.0f, 500.0f, t);
		const Seen seen{ grenade, 500.0f, sent ? Fate::kShared : Fate::kOurs, t };
		CHECK(!DealtThere(seen) != sent);
		kept += sent ? 0 : 1;
	}
	CHECK(kept == 40 - static_cast<int>(ReportGate::BURST));
}

TEST("remote edits: a report is sent only where the server is sure to pass it on: nearer, rarer and smaller than its own limits")
{
	using namespace std::chrono_literals;
	const auto t = std::chrono::steady_clock::time_point{} + 100s;
	static_assert(ReportGate::RANGE < Protocol::REPORTED_EXPLOSION_RANGE);
	static_assert(ReportGate::BURST < Protocol::REPORTED_EXPLOSION_BURST);
	static_assert(ReportGate::PER_SECOND < Protocol::REPORTED_EXPLOSIONS_PER_SECOND);
	{
		ReportGate gate;
		CHECK(gate.Pass(ReportGate::RANGE, 500.0f, t));
		CHECK(!gate.Pass(ReportGate::RANGE + 1.0f, 500.0f, t));  // the server measures from a state a moment old
		CHECK(!gate.Pass(NaN, 500.0f, t));
		CHECK(!gate.Pass(100.0f, 1025.0f, t));  // nobody sets off one that big
		CHECK(!gate.Pass(100.0f, 0.0f, t));
	}
	// Its burst, then its rate: a reliable run of reports arriving at the server closer together by as much as two
	// seconds still finds the server's budget (16, then 4 a second) with room.
	ReportGate  gate;
	TokenBucket server{ Protocol::REPORTED_EXPLOSION_BURST, Protocol::REPORTED_EXPLOSIONS_PER_SECOND };
	std::vector<std::chrono::steady_clock::time_point> sent;
	for (int i = 0; i < 400; ++i) {
		const auto at = t + std::chrono::milliseconds{ 25 * i };  // an explosive minigun: 40 a second for 10 s
		if (gate.Pass(100.0f, 300.0f, at)) {
			sent.push_back(at);
		}
	}
	CHECK(sent.size() < 400u);
	CHECK(sent.size() >= static_cast<std::size_t>(ReportGate::BURST));
	// The first ones held back two seconds by the network, the rest not: they all reach the server at once.
	for (const auto at : sent) {
		const auto arrives = (std::max)(at, t + 2s);
		CHECK(server.Take(arrives));
	}
}

TEST("remote edits: a blow is put down to the explosion its hit names, else the nearest seen lately that reaches it")
{
	using namespace std::chrono_literals;
	const auto t = std::chrono::steady_clock::time_point{} + 100s;
	BlastLog   log;
	CHECK(!log.At({ 0, 0x3C, 0.0f, 0.0f, 0.0f }, t));
	log.Note({ { 0, 0x3C, 0.0f, 0.0f, 0.0f }, 500.0f, Fate::kOurs, t, 0xFF000101 });
	log.Note({ { 0, 0x3C, 1400.0f, 0.0f, 0.0f }, 500.0f, Fate::kShared, t + 10ms, 0xFF000102 });
	log.Note({ { 0x1F00, 0, 100.0f, 0.0f, 0.0f }, 500.0f, Fate::kShared, t, 0xFF000103 });  // another space, same numbers

	const auto first = log.At({ 0, 0x3C, 100.0f, 0.0f, 0.0f }, t + 20ms);
	REQUIRE(first);
	CHECK(first->fate == Fate::kOurs);
	const auto second = log.At({ 0, 0x3C, 1300.0f, 0.0f, 0.0f }, t + 20ms);
	REQUIRE(second);
	CHECK(second->fate == Fate::kShared);
	// Within the radius and an actor's size of it; farther, it is no blow of that explosion's.
	CHECK(log.At({ 0, 0x3C, 1400.0f + 500.0f + BlastLog::REACH, 0.0f, 0.0f }, t + 20ms));
	CHECK(!log.At({ 0, 0x3C, 1400.0f + 500.0f + BlastLog::REACH + 1.0f, 0.0f, 0.0f }, t + 20ms));
	const auto inside = log.At({ 0x1F00, 0, 0.0f, 0.0f, 0.0f }, t);
	REQUIRE(inside);
	CHECK(inside->fate == Fate::kShared);
	// Seen too long ago: none.
	CHECK(!log.At({ 0, 0x3C, 100.0f, 0.0f, 0.0f }, t + BlastLog::KEPT + 11ms));
	log.Prune(t + BlastLog::KEPT + 11ms);
	CHECK(log.Size() == 0u);

	for (std::size_t i = 0; i < BlastLog::MAX + 10; ++i) {
		log.Note({ { 0, 0x3C, static_cast<float>(i) * 2000.0f, 0.0f, 0.0f }, 100.0f, Fate::kOurs, t });
	}
	CHECK(log.Size() == BlastLog::MAX);
	CHECK(!log.At({ 0, 0x3C, 0.0f, 0.0f, 0.0f }, t));  // the oldest went first
	CHECK(log.At({ 0, 0x3C, (BlastLog::MAX + 9) * 2000.0f, 0.0f, 0.0f }, t));
}

TEST("remote edits: of two explosions that reach a blow and fared differently, the one the hit names is taken, never the nearer")
{
	using namespace std::chrono_literals;
	const auto t = std::chrono::steady_clock::time_point{} + 100s;
	// Two grenades a moment apart beside the same raider: the first reported, the second kept ours (past the budget).
	BlastLog   log;
	const Seen reported{ { 0, 0x3C, 0.0f, 0.0f, 0.0f }, 500.0f, Fate::kShared, t, 0xFF000201 };
	const Seen kept{ { 0, 0x3C, 300.0f, 0.0f, 0.0f }, 500.0f, Fate::kOurs, t + 100ms, 0xFF000202 };
	log.Note(reported);
	log.Note(kept);
	const Spot raider{ 0, 0x3C, 250.0f, 0.0f, 0.0f };  // nearer the kept one
	bool       ambiguous = true;
	const auto byFirst = log.At(raider, t + 200ms, reported.source, &ambiguous);
	REQUIRE(byFirst);
	CHECK(byFirst->fate == Fate::kShared);  // the owner's game deals it
	CHECK(!ambiguous);
	const auto bySecond = log.At(raider, t + 200ms, kept.source, &ambiguous);
	REQUIRE(bySecond);
	CHECK(bySecond->fate == Fate::kOurs);
	CHECK(!ambiguous);
	// Neither named (a hit whose source we can't read): not to be told apart, so it is taken as ours, whichever is nearer.
	const auto unnamed = log.At({ 0, 0x3C, 50.0f, 0.0f, 0.0f }, t + 200ms, 0, &ambiguous);
	REQUIRE(unnamed);
	CHECK(unnamed->fate == Fate::kOurs);
	CHECK(ambiguous);
	// A name we never saw: as if none.
	CHECK(log.At({ 0, 0x3C, 50.0f, 0.0f, 0.0f }, t + 200ms, 0xFF0009FF, &ambiguous)->fate == Fate::kOurs);
	// Two that fared alike: the nearest, and no doubt about it.
	log.Clear();
	log.Note(reported);
	log.Note({ { 0, 0x3C, 300.0f, 0.0f, 0.0f }, 300.0f, Fate::kEachOwn, t, 0xFF000203 });  // a mine beside it
	const auto alike = log.At(raider, t + 200ms, 0, &ambiguous);
	REQUIRE(alike);
	CHECK(alike->fate == Fate::kEachOwn);
	CHECK(!ambiguous);
}

TEST("remote edits: a destructible object's watch covers only its own blast radius, for its time")
{
	using namespace std::chrono_literals;
	const auto  t = std::chrono::steady_clock::time_point{} + 100s;
	AreaWatches watches;
	const Spot  car{ 0, 0x3C, 1000.0f, 1000.0f, 0.0f };
	CHECK(!watches.Any(t));
	watches.Arm(car, 900.0f, t + 8s);
	watches.Arm(car, 0.0f, t + 20s);  // no radius: nothing
	CHECK(watches.Any(t));
	CHECK(watches.Covers({ 0, 0x3C, 1900.0f, 1000.0f, 0.0f }, t));
	CHECK(!watches.Covers({ 0, 0x3C, 1901.0f, 1000.0f, 0.0f }, t));  // a raider's grenade across the street
	CHECK(!watches.Covers({ 0x1F00, 0, 1000.0f, 1000.0f, 0.0f }, t));
	CHECK(!watches.Covers(car, t + 8s + 1ms));
	// Armed again (it blew long after the hit): one watch, the longer.
	watches.Arm(car, 128.0f, t + 30s);
	CHECK(watches.Size() == 1u);
	CHECK(watches.Covers({ 0, 0x3C, 1900.0f, 1000.0f, 0.0f }, t + 29s));
	watches.Prune(t + 31s);
	CHECK(!watches.Any(t + 31s));
	CHECK(watches.Size() == 0u);
	for (std::size_t i = 0; i < AreaWatches::MAX + 3; ++i) {
		watches.Arm({ 0, 0x3C, static_cast<float>(i) * 5000.0f, 0.0f, 0.0f }, 300.0f, t + 8s + std::chrono::milliseconds(i));
	}
	CHECK(watches.Size() == AreaWatches::MAX);
	CHECK(!watches.Covers({ 0, 0x3C, 0.0f, 0.0f, 0.0f }, t));  // the soonest to end went first
}

TEST("remote edits: a laid mine is known while it lies, and a watch is due where it lay once it is gone")
{
	LaidExplosives<int> laid;
	const Spot          doorway{ 0x1F00, 0, 100.0f, 200.0f, 0.0f };
	const Spot          stairs{ 0x1F00, 0, 900.0f, 200.0f, 64.0f };
	laid.Note(7, { 0x1F00, 0, 80.0f, 150.0f, 40.0f }, 300.0f);  // still in the air
	laid.Note(7, doorway, 300.0f);                                // where it came to lie: the same one
	laid.Note(9, stairs, 450.0f);
	laid.Note(11, stairs, 0.0f);  // no blast: nothing to watch for
	CHECK(laid.Size() == 2u);
	// Both lie: nothing is due, however often it is asked.
	CHECK(laid.TakeGone([](int) { return true; }).empty());
	CHECK(laid.Size() == 2u);
	// The one in the doorway went off (or was picked up): a watch where it lay last, once.
	const auto gone = laid.TakeGone([](int a_handle) { return a_handle != 7; });
	REQUIRE(gone.size() == 1u);
	CHECK(gone[0].handle == 7);
	CHECK(gone[0].at.x == 100.0f);
	CHECK(gone[0].at.y == 200.0f);
	CHECK(gone[0].at.cell == 0x1F00u);
	CHECK(gone[0].radius == 300.0f);
	CHECK(laid.Size() == 1u);
	CHECK(laid.TakeGone([](int a_handle) { return a_handle != 7; }).empty());
	// A handle is the reference, not its id: one laid later under a new handle is another mine.
	laid.Note(12, doorway, 300.0f);
	CHECK(laid.Size() == 2u);
	laid.Clear();
	CHECK(laid.Size() == 0u);
	CHECK(laid.TakeGone([](int) { return false; }).empty());
}

TEST("remote edits: more laid mines than are kept push out the one known longest")
{
	LaidExplosives<int> laid;
	for (int i = 0; i < static_cast<int>(LaidExplosives<int>::MAX) + 2; ++i) {
		laid.Note(i, { 0, 0x3C, static_cast<float>(i) * 100.0f, 0.0f, 0.0f }, 300.0f);
	}
	CHECK(laid.Size() == LaidExplosives<int>::MAX);
	const auto gone = laid.TakeGone([](int) { return false; });
	REQUIRE(gone.size() == LaidExplosives<int>::MAX);
	CHECK(gone.front().handle == 2);  // 0 and 1 were pushed out
	CHECK(gone.back().handle == static_cast<int>(LaidExplosives<int>::MAX) + 1);
	CHECK(laid.Size() == 0u);
}

TEST("remote edits: a friend's build is shown no smaller than a tenth and no bigger than ten times")
{
	CHECK(ClampScale(1.0f) == 1.0f);
	CHECK(ClampScale(2.5f) == 2.5f);
	CHECK(ClampScale(100.0f) == 10.0f);
	CHECK(ClampScale(0.0f) == 0.1f);
	CHECK(ClampScale(-3.0f) == 0.1f);
	CHECK(ClampScale(NaN) == 1.0f);
	CHECK(ClampScale(INF) == 10.0f);
}

TEST("remote edits: a friend's build is set to its size here only when that changes, and never past the bounds")
{
	Protocol::WorkshopItem item;
	item.scale = 1.0f;
	CHECK(!ScaleToApply(item, 1.0f));  // placed at the game's own size: left alone
	item.scale = 1.005f;
	CHECK(!ScaleToApply(item, 1.0f));
	item.scale = 1.5f;
	CHECK(ScaleToApply(item, 1.0f) == 1.5f);
	CHECK(!ScaleToApply(item, 1.5f));  // moved, the same size
	item.scale = 100.0f;
	CHECK(ScaleToApply(item, 1.0f) == MAX_SCALE);
	CHECK(!ScaleToApply(item, MAX_SCALE));
	item.scale = 0.0001f;
	CHECK(ScaleToApply(item, 1.0f) == MIN_SCALE);
}

TEST("remote edits: a friend's scrap is applied in the build area, waits while its volumes aren't loaded, and is refused outside")
{
	CHECK(ScrapReach(BuildArea::kLoaded, true, 99999.0f) == Verdict::kApply);  // the volumes decide, not the distance
	CHECK(ScrapReach(BuildArea::kLoaded, false, 10.0f) == Verdict::kRefuse);
	CHECK(ScrapReach(BuildArea::kNotLoaded, false, 10.0f) == Verdict::kWait);
	CHECK(ScrapReach(BuildArea::kNotLoaded, false, 99999.0f) == Verdict::kWait);
	// A settlement of several volumes, some not loaded yet: inside a loaded one goes, outside them all waits.
	CHECK(ScrapReach(BuildArea::kPartlyLoaded, true, 99999.0f) == Verdict::kApply);
	CHECK(ScrapReach(BuildArea::kPartlyLoaded, false, 10.0f) == Verdict::kWait);
	CHECK(ScrapReach(BuildArea::kNoVolumes, false, 5000.0f) == Verdict::kApply);
	CHECK(ScrapReach(BuildArea::kNoVolumes, false, 5001.0f) == Verdict::kRefuse);
	CHECK(ScrapReach(BuildArea::kNoVolumes, false, NaN) == Verdict::kRefuse);
}

TEST("remote edits: a friend is shown as a settler or our own default, never as any other NPC they name")
{
	constexpr std::uint32_t OUR_DEFAULT = 0x0002268A;  // the ini's iPuppetBaseForm
	CHECK(AllowedAppearance(0x0020A578, OUR_DEFAULT));
	CHECK(AllowedAppearance(0x0020A57B, OUR_DEFAULT));
	CHECK(AllowedAppearance(OUR_DEFAULT, OUR_DEFAULT));
	CHECK(!AllowedAppearance(0x0024A381, OUR_DEFAULT));  // a plain NPC with scripts of its own
	CHECK(!AllowedAppearance(0x0002268A, 0x0020A578));   // what another player's ini picked is not ours
	CHECK(LookToPlace(0, OUR_DEFAULT) == 0);  // nothing asked: our default
	CHECK(LookToPlace(0x0020A57B, OUR_DEFAULT) == 0x0020A57B);
	CHECK(LookToPlace(0x0024A381, OUR_DEFAULT) == 0);
}

TEST("death reports: a report is held against the player the server named, where they were when it came and where they are now")
{
	using namespace std::chrono_literals;
	using DeathReports::Verdict;
	std::map<std::uint32_t, Spot> heard{ { 2, { 0, 0x3C, 0.0f, 0.0f, 0.0f } } };
	DeathReports::Book book{ [&](std::uint32_t a_player) -> std::optional<Spot> {
		const auto it = heard.find(a_player);
		return it == heard.end() ? std::nullopt : std::optional{ it->second };
	} };
	const DeathReports::Clock::time_point t0{ 1h };
	const DeathReports::Copy jared{ JARED, { 0, 0x3C, 100.0f, 0.0f, 0.0f } };
	const DeathReports::Copy farJared{ JARED, { 0, 0x3C, 50000.0f, 0.0f, 0.0f } };

	const auto killed = book.Received({ .refId = 0x1F0B5, .playerId = 2, .killed = true, .x = 5.0f }, t0);
	CHECK(killed.reporter == 2);
	CHECK(killed.killer == 2);
	CHECK(killed.x == 5.0f);
	REQUIRE(killed.reporterThen.has_value());
	CHECK(book.Judge(false, killed, jared, t0) == Verdict::kKill);

	// Far from where they were then, and from where they are now: waits for their position, then is refused.
	CHECK(book.Judge(false, killed, farJared, t0) == Verdict::kWait);
	heard[2] = { 0, 0x3C, 49000.0f, 0.0f, 0.0f };  // they were on their way after all
	CHECK(book.Judge(false, killed, farJared, t0 + 1s) == Verdict::kKill);
	heard[2] = { 0, 0x3C, 0.0f, 0.0f, 0.0f };
	CHECK(book.Judge(false, killed, farJared, t0 + DeathReports::CATCH_UP) == Verdict::kKeepAlive);
	// A friend's game, nowhere near, is refused even with a shared story; the host's game speaks for the story.
	CHECK(book.Judge(true, killed, farJared, t0 + DeathReports::CATCH_UP) == Verdict::kKeepAlive);
	book.Host(2);
	CHECK(book.Judge(true, killed, farJared, t0 + DeathReports::CATCH_UP) == Verdict::kKill);
	CHECK(book.Judge(false, killed, farJared, t0 + DeathReports::CATCH_UP) == Verdict::kKeepAlive);  // our own story: ours
	book.Host(0);
	CHECK(book.Judge(false, killed, { RAIDER, farJared.at }, t0 + DeathReports::CATCH_UP) == Verdict::kKill);

	// Found dead, or died of something else: nobody's kill, and nobody's stand-in pushes it.
	CHECK(book.Received({ .refId = 0x1F0B5, .playerId = 2 }, t0).killer == 0);
	// A friend's blow in the reporter's game, which runs the NPC: the friend's kill (their stand-in pushes the corpse),
	// though where the reporter was is still what is judged.
	const auto friends = book.Received({ .refId = 0x1F0B5, .playerId = 2, .killerId = 3 }, t0);
	CHECK(friends.killer == 3);
	CHECK(friends.reporter == 2);
	// A player we never heard from, and a replay from the session: no wait, nobody saw it.
	const auto stranger = book.Received({ .refId = 0x1F0B5, .playerId = 7, .killed = true }, t0);
	CHECK(!stranger.reporterThen);
	CHECK(book.Judge(false, stranger, jared, t0) == Verdict::kWait);
	const auto replay = DeathReports::Book::Replayed(t0);
	CHECK(replay.reporter == 0);
	CHECK(book.Judge(false, replay, jared, t0) == Verdict::kKeepAlive);
	CHECK(book.Judge(true, replay, farJared, t0) == Verdict::kKill);  // a shared story's replay: the session has it dead
	CHECK(book.Judge(false, book.Received({ .refId = 0x1F0B5, .playerId = 0, .x = 5.0f }, t0), jared, t0) == Verdict::kKeepAlive);  // a placed replay
}

TEST("death reports: where a corpse came to rest, said after its death, moves a report still held for our copy, and nothing else")
{
	using namespace std::chrono_literals;
	DeathReports::Book                    book{ [](std::uint32_t) -> std::optional<Spot> { return std::nullopt; } };
	const DeathReports::Clock::time_point t0{ 1h };
	CHECK(!book.Rests(0x1F0B5, 900.0f, 10.0f, -40.0f));  // nothing held
	CHECK(book.Empty());
	book.Hold(0x1F0B5, book.Received({ .refId = 0x1F0B5, .playerId = 2, .killed = true, .x = 5.0f }, t0));
	CHECK(book.Rests(0x1F0B5, 900.0f, 10.0f, -40.0f));
	book.Retry([](std::uint32_t, const DeathReports::Report& a_report) {
		CHECK(a_report.x == 900.0f);
		CHECK(a_report.y == 10.0f);
		CHECK(a_report.z == -40.0f);
		CHECK(a_report.killer == 2);  // still the kill it was
		return true;
	});
	CHECK(book.Empty());
}

TEST("token bucket: a burst, then one per refill, never more than the burst after a long quiet")
{
	using namespace std::chrono_literals;
	const TokenBucket::Clock::time_point start{ 1h };
	TokenBucket bucket{ 3.0, 2.0 };  // three at once, two a second
	CHECK(bucket.Take(start));
	CHECK(bucket.Take(start));
	CHECK(bucket.Take(start));
	CHECK(!bucket.Take(start));
	CHECK(!bucket.Take(start + 400ms));  // 0.8 back
	CHECK(bucket.Take(start + 500ms));   // 1.0 back
	CHECK(!bucket.Take(start + 500ms));
	CHECK(bucket.Take(start + 1500ms));
	CHECK(bucket.Take(start + 1500ms));
	CHECK(!bucket.Take(start + 1500ms));

	// An hour of quiet gives back the burst, not 7200.
	const auto later = start + 1h;
	int taken = 0;
	while (bucket.Take(later)) {
		++taken;
	}
	CHECK(taken == 3);

	// A refused try costs nothing, and a clock that seems to go back gives nothing back.
	CHECK(!bucket.Take(later - 10s));
	CHECK(bucket.Take(later + 500ms));
}

TEST("remote edits: each thrower's watch is its own; a settler's grenade never marks our player's kept Molotov as shared")
{
	using RemoteEdits::ThrowWatches;
	using namespace std::chrono_literals;
	const auto       t0 = ThrowWatches::Clock::now();
	constexpr std::uint32_t PLAYER = 0x14, SETTLER = 0x0001A2B3, COMPANION = 0xFF000F10;
	ThrowWatches     watches;
	CHECK(!watches.Shared(PLAYER, t0));
	CHECK(!watches.Shared(0, t0));
	// Our player's Molotov, kept ours (past the budget): its fire burns here alone.
	watches.Arm(PLAYER, t0 + 8s);
	CHECK(watches.Shared(PLAYER, t0));
	watches.Unshare(PLAYER, t0 + 1s);
	CHECK(!watches.Shared(PLAYER, t0 + 1s));
	// A settler we run throws a grenade: its watch, not hers.
	watches.Arm(SETTLER, t0 + 2s + 8s);
	CHECK(watches.Shared(SETTLER, t0 + 2s));
	CHECK(!watches.Shared(PLAYER, t0 + 2s));
	CHECK(!watches.Shared(PLAYER, t0 + 20s, 20s));
	// A hit that names nobody: the last to throw's.
	CHECK(watches.Shared(0, t0 + 2s));
	// After the watch, for a while (a Molotov's fire burns on), then no more.
	CHECK(!watches.Shared(SETTLER, t0 + 11s));
	CHECK(watches.Shared(SETTLER, t0 + 11s, 20s));
	CHECK(!watches.Shared(SETTLER, t0 + 31s, 20s));
	// An explosion that named none, kept: every watch on then is unshared, one already over is not.
	watches.Arm(COMPANION, t0 + 12s + 8s);
	watches.Unshare(0, t0 + 12s);
	CHECK(!watches.Shared(COMPANION, t0 + 12s));
	CHECK(watches.Shared(SETTLER, t0 + 12s, 20s));
	// Armed again: shared again.
	watches.Arm(PLAYER, t0 + 13s + 8s);
	CHECK(watches.Shared(PLAYER, t0 + 13s));
	// Bounded: the one ending first goes.
	for (std::uint32_t i = 0; i < ThrowWatches::MAX; ++i) {
		watches.Arm(0x00100000 + i, t0 + 14s + 8s + std::chrono::seconds{ i });
	}
	CHECK(watches.Shared(0x00100000 + ThrowWatches::MAX - 1, t0 + 14s));
	CHECK(!watches.Shared(SETTLER, t0 + 14s, 20s));  // ended first, gone
}

TEST("remote edits: a death blast is told by its explosion's base alone; every game sets its own off")
{
	CHECK(IsDeathBlast("Fallout4.esm", 0x001A673A, false));  // a Sentry Bot's self-destruct, seen on the rig in both games
	CHECK(IsDeathBlast("Fallout4.esm", 0x001AF075, true));  // a Mr. Gutsy's
	CHECK(IsDeathBlast("Fallout4.esm", 0x0023E912, true));  // a Sentry Bot's leg, in its cascade
	CHECK(IsDeathBlast("DLCCoast.esm", 0x00053DFE, true));  // a Fog Crawler's
	CHECK(!IsDeathBlast("DLCRobot.esm", 0x001A673A, true));  // the plugin counts
	CHECK(!IsDeathBlast("Fallout4.esm", 0x001A7FF2, true));  // FatManExplosion naming its shooter: a Fat Man's, the normal way
	CHECK(IsDeathBlast("Fallout4.esm", 0x001A7FF2, false));  // ... naming no owner: a suicider's nuke, set off in both games on the rig
	CHECK(IsDeathBlast("Fallout4.esm", 0x001A673A, true));   // a self-destruct, owned or not
	CHECK(!IsDeathBlast("Fallout4.esm", 0x000E19EF, true));  // RobotModExplosion: a turret's shot's impact too
	CHECK(!IsDeathBlast("Fallout4.esm", 0x000FD3AA, true));  // a missile
	CHECK(!IsDeathBlast("Fallout4.esm", 0x00216359, true));  // a Sentry Bot's own missile, fired alive
	for (std::size_t i = 0; i < DEATH_BLASTS.size(); ++i) {
		CHECK((DEATH_BLASTS[i].id >> 24) == 0);  // no load-order byte
		for (std::size_t j = i + 1; j < DEATH_BLASTS.size(); ++j) {
			CHECK(DEATH_BLASTS[i].id != DEATH_BLASTS[j].id || DEATH_BLASTS[i].file != DEATH_BLASTS[j].file);
		}
	}
	CHECK(DealtThere(Seen{ {}, 300.0f, Fate::kEachOwn, {} }));  // its blow on a copy is the NPC's own game's
}

TEST("remote edits: a hit on a friend's stand-in is passed on only when their game doesn't deal it too")
{
	using CopyHealth::Blow;
	using CopyHealth::PassedToStandIn;
	const Seen reported{ {}, 300.0f, Fate::kShared, {} };  // an NPC's grenade at them: it goes off beside them there
	const Seen trap{ {}, 300.0f, Fate::kEachOwn, {} };
	const Seen ours{ {}, 300.0f, Fate::kOurs, {} };  // kept: too big, or past the budget
	const auto blast = [](const Seen* a_seen) { return Blow{ .explosion = true, .blastThere = a_seen && DealtThere(*a_seen) }; };
	CHECK(!PassedToStandIn(blast(&reported)));
	CHECK(!PassedToStandIn(blast(&trap)));
	CHECK(PassedToStandIn(blast(&ours)));
	CHECK(PassedToStandIn(blast(nullptr)));  // one we never saw: passed on, as before
	CHECK(PassedToStandIn(Blow{ .inHand = true }));  // a bullet's
	CHECK(PassedToStandIn(Blow{ .inHand = true, .explosionsShared = true }));  // ... while our throw's watch is on
	CHECK(PassedToStandIn(Blow{}));  // nothing read of it: a creature's bite
	// The fire a shared throw left burns in their game too, from the report (with friendly fire on: our Molotov's beside
	// their stand-in here, theirs beside ours there): passed on as well, it burned them twice.
	CHECK(!PassedToStandIn(Blow{ .spellAlone = true, .explosionsShared = true }));
	CHECK(!PassedToStandIn(Blow{ .spellAlone = true, .threwLately = true }));
	CHECK(PassedToStandIn(Blow{ .spellAlone = true, .enchantment = true, .threwLately = true }));  // a legendary's burn rides on a shot
	CHECK(PassedToStandIn(Blow{ .spellAlone = true }));  // a spell with no throw of the hitter's behind it
}

TEST("remote edits: an NPC's explosion goes off only near our copy of that NPC")
{
	constexpr std::uint32_t COMMONWEALTH = 0x0000003C;
	constexpr std::uint32_t NPC = 0x0001F00D;
	const Spot at{ 0, COMMONWEALTH, 10000.0f, 10000.0f, 0.0f };
	CHECK(SourceNear(0, std::nullopt, at));  // a player's own: judged by where they stand, not here
	CHECK(SourceNear(NPC, Spot{ 0, COMMONWEALTH, 11500.0f, 10000.0f, 0.0f }, at));  // a grenade's throw
	CHECK(SourceNear(NPC, Spot{ 0, COMMONWEALTH, 10000.0f + SOURCE_REACH, 10000.0f, 0.0f }, at));  // a missile's flight
	CHECK(!SourceNear(NPC, Spot{ 0, COMMONWEALTH, 10000.0f + SOURCE_REACH + 100.0f, 10000.0f, 0.0f }, at));  // across the map from it
	CHECK(!SourceNear(NPC, Spot{ 0x0001F8A6, 0, 10000.0f, 10000.0f, 0.0f }, at));  // our copy is in an interior
	CHECK(!SourceNear(NPC, std::nullopt, at));  // our copy is in no cell
	CHECK(!SourceNear(NPC, Spot{ 0, COMMONWEALTH, NaN, 10000.0f, 0.0f }, at));
}

TEST("remote edits: a settlement's own pieces are arranged here by the host's game, anyone where it isn't ours, and a friend who is there")
{
	constexpr auto kLiveAt = WorldEdit::kLiveAt;
	constexpr auto kLiveAway = WorldEdit::kLiveAway;
	constexpr auto kCatchUp = WorldEdit::kCatchUp;
	// The host's game: always (its world is the session's), ours or not, however judged.
	CHECK(WorldPieceEditApplies(true, true, kLiveAway, true));
	CHECK(WorldPieceEditApplies(true, false, kCatchUp, false));
	// Another player's, at a settlement our player doesn't own here: followed, as before, from anywhere.
	CHECK(WorldPieceEditApplies(false, false, kLiveAway, false));
	CHECK(WorldPieceEditApplies(false, false, kCatchUp, true));
	// At one we own: a friend's live edit from the settlement itself, on a dedicated server (no host) as in a hosted
	// session, with the shared workshop on or off.
	CHECK(WorldPieceEditApplies(false, true, kLiveAt, false));
	CHECK(WorldPieceEditApplies(false, true, kLiveAt, true));  // there now: an earlier refusal of it is no reason
	// ...not one from far away.
	CHECK(!WorldPieceEditApplies(false, true, kLiveAway, false));
	// The session's catch-up (a join, a load): made, unless this game refused that very edit live this session.
	CHECK(WorldPieceEditApplies(false, true, kCatchUp, false));
	CHECK(!WorldPieceEditApplies(false, true, kCatchUp, true));
}

TEST("remote edits: a friend is at a settlement near its workbench, in its own cell or worldspace")
{
	const Spot bench{ 0, 0x3C, 1000.0f, 2000.0f, 0.0f };
	CHECK(EditorNear({ 0, 0x3C, 1000.0f, 2000.0f + EDITOR_REACH - 1.0f, 0.0f }, bench));
	CHECK(!EditorNear({ 0, 0x3C, 1000.0f, 2000.0f + EDITOR_REACH + 1.0f, 0.0f }, bench));
	CHECK(!EditorNear({ 0, 0x3D, 1000.0f, 2000.0f, 0.0f }, bench));        // another worldspace, the same numbers
	CHECK(!EditorNear({ 0x1234, 0, 1000.0f, 2000.0f, 0.0f }, bench));      // an interior
	CHECK(!EditorNear({ 0, 0x3C, std::numeric_limits<float>::quiet_NaN(), 2000.0f, 0.0f }, bench));
	const Spot interiorBench{ 0x1234, 0, 0.0f, 0.0f, 0.0f };
	CHECK(EditorNear({ 0x1234, 0, 500.0f, 0.0f, 0.0f }, interiorBench));
	CHECK(!EditorNear({ 0x1235, 0, 500.0f, 0.0f, 0.0f }, interiorBench));
}

TEST("remote edits: where a friend has been is kept for the grace, a sample a second, for a bounded number of players")
{
	using namespace std::chrono_literals;
	const auto t = std::chrono::steady_clock::time_point{} + 1000s;
	const Spot sanctuary{ 0, 0x3C, 0.0f, 0.0f, 0.0f };
	const Spot faraway{ 0, 0x3C, 90000.0f, 0.0f, 0.0f };
	const auto atSanctuary = [&](const Spot& a_spot) { return EditorNear(a_spot, sanctuary); };

	Trail trail;
	CHECK(!trail.AnyAt(7, t, atSanctuary));  // never seen
	trail.Note(7, t, sanctuary);
	trail.Note(7, t + 10s, faraway);  // fast-travelled off
	CHECK(trail.AnyAt(7, t + 10s, atSanctuary));
	CHECK(trail.AnyAt(7, t + EDITOR_GRACE, atSanctuary));       // still within the grace
	CHECK(!trail.AnyAt(7, t + EDITOR_GRACE + 1s, atSanctuary));  // past it
	CHECK(!trail.AnyAt(8, t + 10s, atSanctuary));  // only their own trail

	// Samples closer than a second in one space are one; a change of space is noted at once.
	Trail quick;
	quick.Note(1, t, faraway);
	quick.Note(1, t + 100ms, sanctuary);  // the same worldspace, too soon: not noted
	CHECK(!quick.AnyAt(1, t + 200ms, atSanctuary));
	const Spot vault{ 0x1234, 0, 0.0f, 0.0f, 0.0f };
	quick.Note(1, t + 300ms, vault);
	CHECK(quick.AnyAt(1, t + 400ms, [&](const Spot& a_spot) { return SameSpace(a_spot, vault); }));

	// Old samples are let go as new ones come.
	Trail old;
	old.Note(1, t - 1s, sanctuary);
	for (int i = 0; i < 200; ++i) {
		old.Note(1, t + std::chrono::seconds(i), faraway);
	}
	CHECK(!old.AnyAt(1, t + 199s, atSanctuary));

	// At most EDITOR_PLAYERS players; one forgotten makes room.
	Trail many;
	for (std::uint32_t id = 1; id <= EDITOR_PLAYERS + 5; ++id) {
		many.Note(id, t, sanctuary);
	}
	CHECK(many.Players() == EDITOR_PLAYERS);
	CHECK(!many.AnyAt(EDITOR_PLAYERS + 1, t, atSanctuary));
	many.Forget(1);
	CHECK(!many.AnyAt(1, t, atSanctuary));
	many.Note(EDITOR_PLAYERS + 1, t, sanctuary);
	CHECK(many.AnyAt(EDITOR_PLAYERS + 1, t, atSanctuary));
	many.Clear();
	CHECK(many.Players() == 0);
}

// The receiving player is away from the settlement, so its workbench's cell isn't loaded and its place reads as none: a
// friend's scrap made right at the workbench can't be judged then. It is made, never refused, and judged later by where the
// friend was when it came, once the workbench's place can be read.
TEST("remote edits: a friend's edit at a settlement whose workbench isn't loaded here is not refused for it")
{
	const Spot bench{ 0, 0x3C, 1000.0f, 2000.0f, 0.0f };
	const Spot unread{ 0, 0, 1000.0f, 2000.0f, 0.0f };  // no cell, no worldspace: its cell isn't loaded here
	const std::vector<Spot> atBench{ { 0, 0x3C, 1100.0f, 2000.0f, 0.0f } };
	const std::vector<Spot> faraway{ { 0, 0x3C, 90000.0f, 2000.0f, 0.0f } };
	const auto noArea = [](const Spot&) { return false; };

	CHECK(!JudgeEditor(std::nullopt, atBench, noArea));
	CHECK(!JudgeEditor(unread, atBench, noArea));
	CHECK(!JudgeEditor(unread, faraway, noArea));  // not even from far: this game can't tell
	CHECK(!JudgeEditor(unread, {}, noArea));
	// Unjudged, it is made, whatever was refused before (no check ran to refuse it).
	CHECK(WorldPieceEditApplies(false, true, WorldEdit::kUnjudged, false));
	CHECK(WorldPieceEditApplies(false, true, WorldEdit::kUnjudged, true));

	// Once the workbench's place is read, the places the friend was in when it came decide.
	CHECK(JudgeEditor(bench, atBench, noArea) == WorldEdit::kLiveAt);
	CHECK(JudgeEditor(bench, faraway, noArea) == WorldEdit::kLiveAway);
	CHECK(JudgeEditor(bench, {}, noArea) == WorldEdit::kLiveAway);  // never said where they were
	// The build area counts only in the workbench's own space.
	const auto everywhere = [](const Spot&) { return true; };
	CHECK(JudgeEditor(bench, faraway, everywhere) == WorldEdit::kLiveAt);
	CHECK(JudgeEditor(bench, { { 0x1234, 0, 1000.0f, 2000.0f, 0.0f } }, everywhere) == WorldEdit::kLiveAway);

	// What a Trail gives for an edit to be judged later: the grace's places, newest first, at most so many.
	using namespace std::chrono_literals;
	const auto t = std::chrono::steady_clock::time_point{} + 1000s;
	Trail trail;
	trail.Note(1, t, bench);
	trail.Note(1, t + 5s, faraway[0]);
	const auto recent = trail.Recent(1, t + 6s, EDITOR_SEEN);
	REQUIRE(recent.size() == 2);
	CHECK(recent[0].x == faraway[0].x);
	CHECK(recent[1].x == bench.x);
	CHECK(trail.Recent(1, t + 6s, 1).size() == 1);
	CHECK(trail.Recent(1, t + EDITOR_GRACE + 1s, EDITOR_SEEN).size() == 1);  // the first is past the grace
	CHECK(trail.Recent(2, t, EDITOR_SEEN).empty());
}
