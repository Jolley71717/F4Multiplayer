// A death another player's game reports lands on our reference of that NPC (CopyKill.h, as Spawns::ApplyDeath and its
// frame ask): a protected one has its protection lifted for the console's kill (which names no killer), and the death
// waits while it can't land, is tried again while it stands (stood up first if it lies down), and is given up once its
// budget of tries, time and frames is spent.

#include "Test.h"

#include "game/CopyKill.h"

using namespace std::chrono_literals;

namespace
{
	using CopyKill::Clock;
	using CopyKill::Facts;
	using CopyKill::Verdict;

	constexpr std::uint32_t COURSER_COPY = 0xFF0010E8;  // the VM's copy of the host's RRR07 courser, held by its protected alias
	constexpr std::uint32_t RAIDER_COPY = 0xFF001104;

	constexpr Facts STANDING{ .there = true, .deadHere = false, .inWorld = true, .loaded = true };
	constexpr Facts DEAD{ .there = true, .deadHere = true, .inWorld = true, .loaded = true };
	constexpr Facts GONE{ .there = false, .deadHere = false, .inWorld = true, .loaded = false };
}

TEST("copy kill: a protected copy has its protection lifted for the kill; an essential one never (it is only knocked down)")
{
	// RRR07's CourserTarget is a protected alias: the console's bare kill left our copy standing (rig, 2026-11-12).
	CHECK(CopyKill::LiftsProtection(true, false));
	CHECK(!CopyKill::LiftsProtection(true, true));
	CHECK(!CopyKill::LiftsProtection(false, false));
	CHECK(!CopyKill::LiftsProtection(false, true));
}

TEST("copy kill: a data-file NPC's reported death lifts its protection only for the reporter's own kill")
{
	// WorldSync: our reference is our own story's. The reporter's player killed it (as the game lets a player): lifted.
	CHECK(CopyKill::ForReportedDeath(true, false, true) == CopyKill::Protection::kLift);
	// Killed by an NPC there, or a death the session replays (nobody's kill): it stands here, protected as the game keeps it.
	CHECK(CopyKill::ForReportedDeath(true, false, false) == CopyKill::Protection::kKept);
	// Not protected: killed as it is, whoever killed it there. Essential: never lifted (WorldSync holds those first).
	CHECK(CopyKill::ForReportedDeath(false, false, false) == CopyKill::Protection::kNone);
	CHECK(CopyKill::ForReportedDeath(false, false, true) == CopyKill::Protection::kNone);
	CHECK(CopyKill::ForReportedDeath(true, true, true) == CopyKill::Protection::kNone);
	CHECK(CopyKill::ForReportedDeath(true, true, false) == CopyKill::Protection::kNone);
}

TEST("copy kill: a reported death is tried at once, and done once our copy lies dead")
{
	CopyKill::Book book;
	const auto     t0 = Clock::now();
	CHECK(book.Judge(COURSER_COPY, STANDING, t0) == Verdict::kNone);  // no death reported for it
	book.Add(COURSER_COPY);
	CHECK(book.Judge(COURSER_COPY, STANDING, t0) == Verdict::kKill);
	CHECK(book.Tries(COURSER_COPY) == 1);
	CHECK(book.Judge(COURSER_COPY, DEAD, t0 + 10ms) == Verdict::kDone);
	CHECK(book.Size() == 0);
	CHECK(book.Judge(COURSER_COPY, STANDING, t0 + 1s) == Verdict::kNone);
}

TEST("copy kill: a copy the kill left standing is killed again every RETRY_AFTER, and given up once its budget is spent")
{
	// A game at about 60 frames a second: TRIES tries are made by 6 s, but the death is given up only after GIVE_UP_AFTER.
	CopyKill::Book book;
	const auto     t0 = Clock::now();
	auto           t = t0;
	book.Add(COURSER_COPY);
	std::uint32_t kills = 0;
	Verdict       last = Verdict::kNone;
	for (; t - t0 < 2min; t += 16ms) {
		last = book.Judge(COURSER_COPY, STANDING, t);
		if (last == Verdict::kKill) {
			++kills;
			CHECK(book.Tries(COURSER_COPY) == kills);
		}
		if (last == Verdict::kGiveUp) {
			break;
		}
	}
	CHECK(last == Verdict::kGiveUp);
	CHECK(t - t0 >= CopyKill::GIVE_UP_AFTER);
	CHECK(t - t0 < CopyKill::GIVE_UP_AFTER + CopyKill::RETRY_AFTER);  // the last kill had its RETRY_AFTER to land too
	CHECK(kills == 10);                                                // at 0, 2, ... 18 s
	CHECK(book.Size() == 0);
	CHECK(book.Judge(COURSER_COPY, STANDING, t + 1h) == Verdict::kNone);
}

TEST("copy kill: a kill is made again no sooner than RETRY_AFTER")
{
	CopyKill::Book book;
	const auto     t0 = Clock::now();
	book.Add(COURSER_COPY);
	CHECK(book.Judge(COURSER_COPY, STANDING, t0) == Verdict::kKill);
	CHECK(book.Judge(COURSER_COPY, STANDING, t0 + CopyKill::RETRY_AFTER - 1ms) == Verdict::kWait);
	CHECK(book.Judge(COURSER_COPY, STANDING, t0 + CopyKill::RETRY_AFTER) == Verdict::kKill);
	CHECK(book.Tries(COURSER_COPY) == 2);
}

TEST("copy kill: a slow game gets the same wall time for its kill, and no fewer frames")
{
	// The VM at about 36 ms frames (rig, 2026-12-08): its courser's copy was given up after its 4 kills, 8 s, and got up
	// alive later. Now it is still tried well past that, and given up only once GIVE_UP_FRAMES frames have looked at it.
	CopyKill::Book book;
	const auto     t0 = Clock::now();
	auto           t = t0;
	book.Add(COURSER_COPY);
	std::uint32_t kills = 0;
	bool          triedLate = false;
	Verdict       last = Verdict::kNone;
	for (; t - t0 < 5min; t += 36ms) {
		last = book.Judge(COURSER_COPY, STANDING, t);
		kills += last == Verdict::kKill;
		triedLate = triedLate || (last == Verdict::kKill && t - t0 >= 15s);
		if (last == Verdict::kGiveUp) {
			break;
		}
	}
	CHECK(last == Verdict::kGiveUp);
	CHECK(triedLate);
	CHECK(kills > CopyKill::TRIES);
	CHECK(t - t0 >= CopyKill::GIVE_UP_AFTER);
	CHECK(t - t0 >= 36ms * CopyKill::GIVE_UP_FRAMES);  // 21.6 s

	// A game at 100 ms frames takes its 600 frames: a minute.
	book.Add(RAIDER_COPY);
	const auto t1 = t;
	for (; t - t1 < 5min; t += 100ms) {
		last = book.Judge(RAIDER_COPY, STANDING, t);
		if (last == Verdict::kGiveUp) {
			break;
		}
	}
	CHECK(last == Verdict::kGiveUp);
	CHECK(t - t1 >= 60s);
	CHECK(t - t1 < 61s);
}

TEST("copy kill: the budget needs its tries, its time and its frames, all three")
{
	using CopyKill::GivesUp;
	CHECK(GivesUp(CopyKill::TRIES, CopyKill::GIVE_UP_AFTER, CopyKill::GIVE_UP_FRAMES));
	CHECK(!GivesUp(CopyKill::TRIES - 1, 1h, 100000));             // tries short: a long loading screen between them
	CHECK(!GivesUp(100, CopyKill::GIVE_UP_AFTER - 1ms, 100000));  // time short
	CHECK(!GivesUp(100, 1h, CopyKill::GIVE_UP_FRAMES - 1));       // frames short: a slow game
	CHECK(!GivesUp(0, 1h, 100000));
}

TEST("copy kill: frames out of the world or unloaded are not counted in the budget")
{
	CopyKill::Book book;
	const auto     t0 = Clock::now();
	book.Add(RAIDER_COPY);
	CHECK(book.Judge(RAIDER_COPY, STANDING, t0) == Verdict::kKill);
	// A loading screen of a minute, looked at every frame: no try is spent and nothing given up.
	constexpr Facts LOADING{ .there = true, .deadHere = false, .inWorld = false, .loaded = true };
	auto            t = t0;
	for (int i = 0; i < 4000; ++i) {
		t += 16ms;
		CHECK(book.Judge(RAIDER_COPY, LOADING, t) == Verdict::kWait);
	}
	CHECK(book.Tries(RAIDER_COPY) == 1);
	// Back in the world, past GIVE_UP_AFTER but with no frames looked at in it: tried again, not given up.
	CHECK(book.Judge(RAIDER_COPY, STANDING, t + 16ms) == Verdict::kKill);
	CHECK(book.Tries(RAIDER_COPY) == 2);
}

TEST("copy kill: a copy lying down is stood up for its kill; an essential one is not")
{
	// The courser's copy read dead (down) at its 4th kill and got up alive later (rig, 2026-12-08).
	CHECK(CopyKill::StandsUpForKill(true, false));
	CHECK(!CopyKill::StandsUpForKill(true, true));  // essential and down: LiesDead, never killed
	CHECK(!CopyKill::StandsUpForKill(false, false));
	CHECK(!CopyKill::StandsUpForKill(false, true));
}

TEST("copy kill: a death that comes in a loading screen, or before our copy has its 3D, waits for it and counts no try")
{
	// Before, the report marked the spawn dead at once and the kill was skipped out of the world: lost for good.
	CopyKill::Book book;
	const auto     t0 = Clock::now();
	book.Add(RAIDER_COPY);
	CHECK(book.Judge(RAIDER_COPY, Facts{ .there = true, .deadHere = false, .inWorld = false, .loaded = true }, t0) == Verdict::kWait);
	CHECK(book.Judge(RAIDER_COPY, Facts{ .there = true, .deadHere = false, .inWorld = true, .loaded = false }, t0 + 1min) == Verdict::kWait);
	CHECK(book.Tries(RAIDER_COPY) == 0);
	CHECK(book.Judge(RAIDER_COPY, STANDING, t0 + 2min) == Verdict::kKill);
	CHECK(book.Tries(RAIDER_COPY) == 1);
}

TEST("copy kill: a copy that is gone (deleted, or its cell left) is forgotten; a death told again keeps its tries")
{
	CopyKill::Book book;
	const auto     t0 = Clock::now();
	book.Add(RAIDER_COPY);
	CHECK(book.Judge(RAIDER_COPY, STANDING, t0) == Verdict::kKill);
	book.Add(RAIDER_COPY);  // told again: the same death
	CHECK(book.Tries(RAIDER_COPY) == 1);
	CHECK(book.Judge(RAIDER_COPY, STANDING, t0 + 1ms) == Verdict::kWait);
	CHECK(book.Judge(RAIDER_COPY, GONE, t0 + 1s) == Verdict::kDone);
	CHECK(book.Size() == 0);
	book.Add(0);  // no copy placed: nothing to wait for
	CHECK(book.Size() == 0);
}

TEST("copy kill: the book holds MAX deaths at most")
{
	CopyKill::Book book;
	for (std::uint32_t i = 0; i < CopyKill::MAX + 10; ++i) {
		book.Add(0xFF100000 + i);
	}
	CHECK(book.Size() == CopyKill::MAX);
	book.Clear();
	CHECK(book.Size() == 0);
}

TEST("copy kill: our own spawn whose friend's copy fell dies here only as the game lets it")
{
	using CopyKill::Protection;
	using CopyKill::Whose;
	// A protected one (RRR07's courser, protected by its alias in our game alone): only a player's kill there lifts it.
	CHECK(CopyKill::ForOwnDeath(true, false, Whose::kOwnByPlayer) == Protection::kLift);
	CHECK(CopyKill::ForOwnDeath(true, false, Whose::kOwnByNobody) == Protection::kKept);
	// Essential: never, whoever killed their copy (the game only knocks it down).
	CHECK(CopyKill::ForOwnDeath(false, true, Whose::kOwnByPlayer) == Protection::kKept);
	CHECK(CopyKill::ForOwnDeath(true, true, Whose::kOwnByPlayer) == Protection::kKept);
	CHECK(CopyKill::ForOwnDeath(false, true, Whose::kOwnByNobody) == Protection::kKept);
	// Neither: killed as it is, whoever's kill it was.
	CHECK(CopyKill::ForOwnDeath(false, false, Whose::kOwnByNobody) == Protection::kNone);
	CHECK(CopyKill::ForOwnDeath(false, false, Whose::kOwnByPlayer) == Protection::kNone);
	// Our copy of a friend's spawn stands in for their NPC, which is dead there: it dies here, lifted if protected.
	CHECK(CopyKill::ForOwnDeath(true, false, Whose::kCopy) == Protection::kLift);
	CHECK(CopyKill::ForOwnDeath(false, false, Whose::kCopy) == Protection::kNone);
	CHECK(CopyKill::ForOwnDeath(true, true, Whose::kCopy) == Protection::kNone);
}

TEST("copy kill: a copy knocked down is not dead yet; an essential one down is as dead as it gets")
{
	CHECK(!CopyKill::LiesDead(true, true, false));  // protected, knocked down by our NPCs: killed for the report all the same
	CHECK(CopyKill::LiesDead(true, false, false));  // dead
	CHECK(CopyKill::LiesDead(true, true, true));    // essential and down: the kill can do no more
	CHECK(!CopyKill::LiesDead(false, false, false));
	CHECK(!CopyKill::LiesDead(false, true, true));  // essential, standing
}

TEST("copy kill: the book keeps whose death waits, and forgets one that is not to land")
{
	using CopyKill::Whose;
	CopyKill::Book book;
	const auto     t0 = Clock::now();
	book.Add(COURSER_COPY, Whose::kOwnByNobody);
	book.Add(RAIDER_COPY);
	CHECK(book.WhoseOf(COURSER_COPY) == Whose::kOwnByNobody);
	CHECK(book.WhoseOf(RAIDER_COPY) == Whose::kCopy);
	CHECK(book.WhoseOf(0xFF00FFFF) == Whose::kCopy);  // none waits
	book.Add(COURSER_COPY, Whose::kOwnByPlayer);       // told again: the first word stands
	CHECK(book.WhoseOf(COURSER_COPY) == Whose::kOwnByNobody);
	CHECK(book.Judge(COURSER_COPY, STANDING, t0) == Verdict::kKill);
	book.Forget(COURSER_COPY);
	CHECK(book.Judge(COURSER_COPY, STANDING, t0 + 5s) == Verdict::kNone);
	CHECK(book.Size() == 1);
}

TEST("copy kill: a plugin NPC's reported death waits while our copy is a ghost of ours, CopyKill::GHOST_WAIT at most")
{
	// Drumlin Diner (rig, 2026-12-03): the owner's grenade killed Wolfgang (00106A07, protected by the scene's alias) in their
	// game, which reported him dead as he began to fall, 84 ms later. Our copy was still the ghost the grenade's replay made it
	// (BlastShield), the kill only knocked it down, and it got up alive while the session had him dead.
	CHECK(CopyKill::WaitsForGhost(true, 84ms));
	CHECK(CopyKill::WaitsForGhost(true, CopyKill::GHOST_WAIT - 1ms));
	// A ghost the console never takes off holds no death for good: past the wait the kill goes, and is tried again.
	CHECK(!CopyKill::WaitsForGhost(true, CopyKill::GHOST_WAIT));
	CHECK(!CopyKill::WaitsForGhost(false, 0ms));  // no ghost of ours (a story's own ghost is not ours to wait for)
}

TEST("copy kill: a plugin NPC's kill that only knocked our copy down is made again once it stands, until it lies dead")
{
	// WorldSync::LandKill: Wolfgang's copy, knocked down by the first kill (it read dead to the engine's IsDead, down), got up
	// 1.5 s later. Down is not dead (LiesDead), so the book holds the death; once RETRY_AFTER has passed it is killed again.
	constexpr std::uint32_t WOLFGANG = 0x00106A07;
	constexpr Facts         KNOCKED_DOWN{ .there = true, .deadHere = CopyKill::LiesDead(true, true, false), .inWorld = true, .loaded = true };
	CopyKill::Book          book;
	const auto              t0 = Clock::now();
	book.Add(WOLFGANG);
	CHECK(book.Judge(WOLFGANG, STANDING, t0) == Verdict::kKill);  // TryKill's own try
	CHECK(book.Judge(WOLFGANG, KNOCKED_DOWN, t0 + 100ms) == Verdict::kWait);
	CHECK(book.Judge(WOLFGANG, STANDING, t0 + 1500ms) == Verdict::kWait);  // up again, within RETRY_AFTER
	CHECK(book.Judge(WOLFGANG, STANDING, t0 + CopyKill::RETRY_AFTER) == Verdict::kKill);
	CHECK(book.Tries(WOLFGANG) == 2);
	CHECK(book.Judge(WOLFGANG, DEAD, t0 + CopyKill::RETRY_AFTER + 50ms) == Verdict::kDone);
	CHECK(book.Size() == 0);
}

TEST("copy kill: a retry waits while our copy is a ghost (counted as out of the world), and spends no try")
{
	// LandKill reads a ghost of ours as not in the world: a try made on it would not land.
	constexpr std::uint32_t WOLFGANG = 0x00106A07;
	constexpr Facts         GHOSTED{ .there = true, .deadHere = false, .inWorld = false, .loaded = true };
	CopyKill::Book          book;
	const auto              t0 = Clock::now();
	book.Add(WOLFGANG);
	CHECK(book.Judge(WOLFGANG, GHOSTED, t0) == Verdict::kWait);
	CHECK(book.Tries(WOLFGANG) == 0);
	CHECK(book.Judge(WOLFGANG, STANDING, t0 + 300ms) == Verdict::kKill);
	CHECK(book.Tries(WOLFGANG) == 1);
}

TEST("copy kill: a script's deferred kill is ended for a death its owner's game made; the engine's own never is")
{
	constexpr std::uint8_t SCRIPT = 1;  // Papyrus's StartDeferredKill
	CHECK(CopyKill::EndsDeferredKill(1, SCRIPT, true));
	CHECK(CopyKill::EndsDeferredKill(4, SCRIPT, true));  // earlier tries raised the count
	CHECK(!CopyKill::EndsDeferredKill(1, SCRIPT, false));  // ours to run: its script ends it
	CHECK(!CopyKill::EndsDeferredKill(0, SCRIPT, true));   // none
	// A vertibird in flight is always under the engine's: ended, it would die in the air with no crash.
	CHECK(!CopyKill::EndsDeferredKill(1, CopyKill::ENGINES_DEFERRAL, true));
	CHECK(!CopyKill::EndsDeferredKill(2, CopyKill::ENGINES_DEFERRAL, true));
	// The engine's end (+D3C440) kills naming the player only from a count above 1: set to 1 first, it kills nobody.
	static_assert(CopyKill::DEFERRED_COUNT_BEFORE_END == 1);
}

TEST("copy kill: a vertibird shot down gets one kill and is waited for however long it falls")
{
	const auto dying = [](std::uint32_t a_count) { return CopyKill::DiesOnItsOwn(a_count, CopyKill::ENGINES_DEFERRAL, true); };
	CHECK(!dying(0));
	CHECK(!dying(1));  // in flight, not hit yet: the kill is still to be made
	CHECK(dying(2));
	CHECK(!CopyKill::DiesOnItsOwn(2, 1, true));  // a script's is ended and killed again
	CHECK(CopyKill::DiesOnItsOwn(2, 1, false));  // our own: its script's end lands the kill

	constexpr std::uint32_t BIRD = 0xFF001234;
	CopyKill::Book          book;
	const auto              t0 = Clock::now();
	book.Add(BIRD);
	auto facts = STANDING;
	CHECK(book.Judge(BIRD, facts, t0) == Verdict::kKill);  // it begins to fall
	facts.dying = true;
	auto now = t0;
	for (int frame = 0; frame < 60 * 60; ++frame) {  // a minute, three times the budget
		now += 16667us;
		CHECK(book.Judge(BIRD, facts, now) == Verdict::kWait);
	}
	CHECK(book.Tries(BIRD) == 1);
	facts.dying = false;
	facts.deadHere = true;  // landed
	CHECK(book.Judge(BIRD, facts, now) == Verdict::kDone);

	// Down in one piece, the deferral over and no death: killed again, not given up on.
	book.Add(BIRD);
	facts = STANDING;
	CHECK(book.Judge(BIRD, facts, now) == Verdict::kKill);
	facts.dying = true;
	CHECK(book.Judge(BIRD, facts, now + 60s) == Verdict::kWait);
	facts.dying = false;
	CHECK(book.Judge(BIRD, facts, now + 61s) == Verdict::kKill);
}

TEST("copy kill: a lift is put back only while the override still holds our lifted value")
{
	static_assert(CopyKill::LIFTED_OVERRIDE == 2);  // OverrideProtected(false): (0 ^ 1) + 1
	CHECK(CopyKill::PutsBackLift(2));
	CHECK(!CopyKill::PutsBackLift(1));  // a quest's SetProtected(true) since: it stands
	CHECK(!CopyKill::PutsBackLift(0));
}

TEST("copy kill: a lifted protection waits while the kill has not landed, and is put back as it was once the copy is dying or dead")
{
	// Supervisor White's copy (rig, 2026-12-13): put back as the console's walk ended, before the task queue ran the kill, it
	// went down protected four times. Held now until the copy lies dying or dead.
	constexpr std::uint32_t WHITE = 0x00020A4A;
	CopyKill::Lifts         lifts;
	const Clock::time_point t0{};
	lifts.Lift(WHITE, 0, t0);  // no override before (none)
	auto standing = [](std::uint32_t) { return CopyKill::Landing::kStanding; };
	auto landed = [](std::uint32_t) { return CopyKill::Landing::kLanded; };
	CHECK(lifts.Take(t0, standing).empty());  // the frame of the lift: the kill is still queued
	CHECK(lifts.Take(t0 + 100ms, standing).empty());
	CHECK(lifts.Waiting(WHITE));
	const auto due = lifts.Take(t0 + 200ms, landed);
	CHECK(due.size() == 1);
	CHECK(due[0].id == WHITE);
	CHECK(due[0].before == 0);
	CHECK(due[0].why == CopyKill::PutBack::kLanded);
	CHECK(!lifts.Waiting(WHITE));
	CHECK(lifts.Take(t0 + 300ms, landed).empty());
}

TEST("copy kill: a kill tried again while its lift waits keeps the override read before the first lift, and holds it longer")
{
	CopyKill::Lifts         lifts;
	const Clock::time_point t0{};
	auto standing = [](std::uint32_t) { return CopyKill::Landing::kStanding; };
	lifts.Lift(COURSER_COPY, 1, t0);                     // a script's SetProtected: 1 (protected)
	lifts.Lift(COURSER_COPY, 2, t0 + CopyKill::RETRY_AFTER);  // the try again reads our own lift: 2 (not)
	CHECK(lifts.Size() == 1);
	CHECK(lifts.Take(t0 + CopyKill::LIFT_HOLD, standing).empty());  // the hold starts again at the last lift
	const auto due = lifts.Take(t0 + CopyKill::RETRY_AFTER + CopyKill::LIFT_HOLD, standing);
	CHECK(due.size() == 1);
	CHECK(due[0].before == 1);
	CHECK(due[0].why == CopyKill::PutBack::kTimedOut);  // never landed: put back all the same
}

TEST("copy kill: a lifted reference that is gone is forgotten; a save, a load or the session's end puts back every lift at once")
{
	CopyKill::Lifts         lifts;
	const Clock::time_point t0{};
	lifts.Lift(COURSER_COPY, 0, t0);
	lifts.Lift(RAIDER_COPY, 1, t0);
	const auto due = lifts.Take(t0, [](std::uint32_t a_id) { return a_id == RAIDER_COPY ? CopyKill::Landing::kGone : CopyKill::Landing::kStanding; });
	CHECK(due.empty());
	CHECK(!lifts.Waiting(RAIDER_COPY));
	CHECK(lifts.Waiting(COURSER_COPY));
	const auto now = lifts.TakeAll();
	CHECK(now.size() == 1);
	CHECK(now[0].id == COURSER_COPY);
	CHECK(now[0].why == CopyKill::PutBack::kNow);
	CHECK(lifts.Size() == 0);
}

TEST("copy kill: a lift is held past the Book's last try")
{
	CHECK(CopyKill::LIFT_HOLD > CopyKill::RETRY_AFTER * CopyKill::TRIES);
}
