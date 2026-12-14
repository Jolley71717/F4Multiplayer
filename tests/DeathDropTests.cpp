// What the engine drops out of a dying NPC's body goes back into the body, in every game of a session (DeathDropRules.h;
// GitHub #720: a Diamond City guard's weapon lay on the ground in one game and stayed in the body in the other).

#include "Test.h"

#include "game/DeathDropRules.h"

#include <algorithm>
#include <limits>

using namespace std::chrono_literals;

namespace
{
	using DeathDropRules::Clock;
	using DeathDropRules::Item;
	using DeathDropRules::Step;
	using DeathDropRules::Verdict;

	constexpr std::uint32_t GUARD = 0x00002F88;  // a Diamond City guard the rig killed (2026-11-30)
	constexpr std::uint32_t RAIDER = 0x0001FA04;

	// The guard's pipe gun, just dropped by the engine as it died: a runtime reference lying beside the body.
	constexpr Item DROPPED{ .there = true, .madeAtRuntime = true, .inWorld = true, .carriable = true, .distance = 90.0f };

	constexpr std::uint32_t BATON_BASE = 0x0008E736;

	// A body that holds a_count of a_base and nothing else the test looks at.
	DeathDropRules::Inventory Holding(std::uint32_t a_base, std::int64_t a_count)
	{
		return { { a_base, a_count } };
	}
}

TEST("death drops: the weapon the engine drops as an NPC dies goes back into the body")
{
	CHECK(DeathDropRules::Judge(DROPPED) == Verdict::kBack);
	auto far = DROPPED;
	far.distance = DeathDropRules::REACH;
	CHECK(DeathDropRules::Judge(far) == Verdict::kBack);  // a ragdoll throws a gun a long way: up to REACH is its own
}

TEST("death drops: a drop already taken, deleted, switched off or gone is nothing to do")
{
	auto item = DROPPED;
	item.inWorld = false;  // a player picked it up first: theirs now (it is in their inventory, not the world)
	CHECK(DeathDropRules::Judge(item) == Verdict::kGone);
	item = DROPPED;
	item.deleted = true;
	CHECK(DeathDropRules::Judge(item) == Verdict::kGone);
	item = DROPPED;
	item.disabled = true;
	CHECK(DeathDropRules::Judge(item) == Verdict::kGone);
	CHECK(DeathDropRules::Judge(Item{}) == Verdict::kGone);  // the handle names nothing
}

TEST("death drops: a quest's item, a plugin's placed item, a thing no inventory holds and one far off are left where they lie")
{
	auto item = DROPPED;
	item.questItem = true;  // a quest holds it in an alias: where it lies is the quest's
	CHECK(DeathDropRules::Judge(item) == Verdict::kLeave);
	item = DROPPED;
	item.madeAtRuntime = false;  // the engine's drop always makes a new reference; a plugin's item was placed, never dropped
	CHECK(DeathDropRules::Judge(item) == Verdict::kLeave);
	item = DROPPED;
	item.carriable = false;
	CHECK(DeathDropRules::Judge(item) == Verdict::kLeave);
	item = DROPPED;
	item.distance = DeathDropRules::REACH + 1.0f;  // dropped long ago, somewhere else
	CHECK(DeathDropRules::Judge(item) == Verdict::kLeave);
	item.distance = std::numeric_limits<float>::quiet_NaN();  // a position that can't be read is never near
	CHECK(DeathDropRules::Judge(item) == Verdict::kLeave);
}

TEST("death drops: a stack's count is what the drop holds; none, or one past reason, is one")
{
	CHECK(DeathDropRules::CountOf(1) == 1);
	CHECK(DeathDropRules::CountOf(12) == 12);
	CHECK(DeathDropRules::CountOf(0) == 1);
	CHECK(DeathDropRules::CountOf(-5) == 1);
	CHECK(DeathDropRules::CountOf(DeathDropRules::MAX_COUNT) == DeathDropRules::MAX_COUNT);
	CHECK(DeathDropRules::CountOf(DeathDropRules::MAX_COUNT + 1) == 1);
}

TEST("death drops: a body is looked at every SWEEP from its death until WATCH after its last death event, then forgotten")
{
	DeathDropRules::Book book;
	const auto           t0 = Clock::now();
	book.Add(GUARD, t0);  // the fall begins
	CHECK(book.Watches(GUARD));
	CHECK(book.Due(t0) == std::vector<std::uint32_t>{ GUARD });
	CHECK(book.Due(t0 + DeathDropRules::SWEEP - 1ms).empty());
	CHECK(book.Due(t0 + DeathDropRules::SWEEP) == std::vector<std::uint32_t>{ GUARD });
	// The fall's end (the death event proper) comes later: the watch runs WATCH from it.
	const auto t1 = t0 + 3s;
	book.Add(GUARD, t1);
	CHECK(book.Size() == 1);
	CHECK(book.Due(t1) == std::vector<std::uint32_t>{ GUARD });
	CHECK(book.Due(t1 + DeathDropRules::WATCH) == std::vector<std::uint32_t>{ GUARD });
	CHECK(book.Due(t1 + DeathDropRules::WATCH + 1ms).empty());
	CHECK(!book.Watches(GUARD));
	book.Add(0, t1);  // no reference
	CHECK(book.Size() == 0);
}

TEST("death drops: two bodies are watched apart, and a full book makes room by the watch that ends first")
{
	DeathDropRules::Book book;
	const auto           t0 = Clock::now();
	book.Add(GUARD, t0);
	book.Add(RAIDER, t0 + 1s);
	auto due = book.Due(t0 + 1s);
	std::ranges::sort(due);
	const std::vector<std::uint32_t> both{ GUARD, RAIDER };
	CHECK(due == both);
	CHECK(book.Due(t0 + DeathDropRules::WATCH + 500ms) == std::vector<std::uint32_t>{ RAIDER });  // the guard's watch is over
	CHECK(!book.Watches(GUARD));

	DeathDropRules::Book full;
	for (std::uint32_t i = 0; i < DeathDropRules::MAX_WATCHED; ++i) {
		full.Add(0x1000 + i, t0 + std::chrono::milliseconds(i));
	}
	CHECK(full.Size() == DeathDropRules::MAX_WATCHED);
	full.Add(GUARD, t0 + 1h);
	CHECK(full.Size() == DeathDropRules::MAX_WATCHED);
	CHECK(full.Watches(GUARD));
	CHECK(!full.Watches(0x1000));  // the oldest went
	CHECK(full.Watches(0x1001));
}

TEST("death drops: a drop asked for is judged by what the body holds, asked again while it lies there, and failed only after TRIES asks")
{
	DeathDropRules::Book book;
	const auto           t0 = Clock::now();
	constexpr std::uint32_t GUN = 0x00401234;  // a handle's value: its slot and that slot's age
	constexpr std::uint32_t PIPE = 0x00024F55;
	book.Add(GUARD, t0);
	CHECK(book.Look(GUARD, GUN, true) == Step::kTry);
	book.Asked(GUARD, GUN, PIPE, 1, Holding(PIPE, 0));  // the body held none of it
	CHECK(book.Look(GUARD, GUN, true) == Step::kNothing);  // asked for: judged by Settle from now on
	const std::vector<DeathDropRules::Book::Pending> gun{ { GUN, PIPE } };
	CHECK(book.Asking(GUARD) == gun);
	CHECK(book.Settle(GUARD, GUN, true, Holding(PIPE, 0)) == Step::kTry);  // still lying, not in the body (a pickup the engine finishes late): again
	book.Asked(GUARD, GUN, PIPE, 1, Holding(PIPE, 0));
	CHECK(book.Settle(GUARD, GUN, false, Holding(PIPE, 1)) == Step::kLanded);  // in the body: put back, counted once
	CHECK(book.Settle(GUARD, GUN, false, Holding(PIPE, 1)) == Step::kNothing);
	CHECK(book.Asking(GUARD).empty());

	constexpr std::uint32_t BATON = 0x00405678;
	CHECK(book.Look(GUARD, BATON, true) == Step::kTry);
	book.Asked(GUARD, BATON, BATON_BASE, 1, Holding(BATON_BASE, 0));
	CHECK(book.Settle(GUARD, BATON, true, Holding(BATON_BASE, 0)) == Step::kTry);
	book.Asked(GUARD, BATON, BATON_BASE, 1, Holding(BATON_BASE, 0));
	CHECK(book.Settle(GUARD, BATON, true, Holding(BATON_BASE, 0)) == Step::kTry);
	book.Asked(GUARD, BATON, BATON_BASE, 1, Holding(BATON_BASE, 0));
	static_assert(DeathDropRules::TRIES == 3);
	CHECK(book.Settle(GUARD, BATON, true, Holding(BATON_BASE, 0)) == Step::kFailed);
	CHECK(book.Settle(GUARD, BATON, true, Holding(BATON_BASE, 0)) == Step::kNothing);  // failed once, and left

	constexpr std::uint32_t AMMO = 0x00409ABC;
	CHECK(book.Look(GUARD, AMMO, true) == Step::kTry);  // asked for but not asked yet (the actor wasn't ready)
	CHECK(book.Look(GUARD, AMMO, true) == Step::kTry);
	CHECK(book.Look(GUARD, AMMO, false) == Step::kNothing);  // a player took it first: not ours to count
	CHECK(book.Look(GUARD, 0x0040DEF0, false) == Step::kNothing);  // never seen lying
	CHECK(book.Look(RAIDER, GUN, true) == Step::kNothing);  // a body not watched
	CHECK(book.Settle(RAIDER, GUN, true, Holding(PIPE, 0)) == Step::kNothing);
	CHECK(book.TakeUnsettled() == 0);
}

TEST("death drops: a put-back is seen in the body even when the engine takes it out of the dropped-item list")
{
	DeathDropRules::Book book;
	const auto           t0 = Clock::now();
	constexpr std::uint32_t GUN = 0x00401234;
	constexpr std::uint32_t PIPE = 0x00024F55;
	book.Add(GUARD, t0);
	CHECK(book.Look(GUARD, GUN, true) == Step::kTry);
	book.Asked(GUARD, GUN, PIPE, 1, Holding(PIPE, 1));  // a guard that carried a second pipe gun
	// The next sweep: the list no longer names it (the reference is gone), and Asking still hands it out.
	CHECK(book.Asking(GUARD).size() == 1);
	CHECK(book.Settle(GUARD, GUN, false, Holding(PIPE, 2)) == Step::kLanded);
	CHECK(book.Due(t0 + DeathDropRules::WATCH + 1ms).empty());
	CHECK(book.TakeUnsettled() == 0);  // landed, so not counted failed at the watch's end
}

TEST("death drops: a late pickup that left the reference lying is never asked again once the body holds more")
{
	DeathDropRules::Book book;
	const auto           t0 = Clock::now();
	constexpr std::uint32_t GUN = 0x00401234;
	constexpr std::uint32_t PIPE = 0x00024F55;
	book.Add(GUARD, t0);
	CHECK(book.Look(GUARD, GUN, true) == Step::kTry);
	book.Asked(GUARD, GUN, PIPE, 1, Holding(PIPE, 0));
	CHECK(book.Settle(GUARD, GUN, true, Holding(PIPE, 0)) == Step::kTry);  // nothing landed yet: asked again
	book.Asked(GUARD, GUN, PIPE, 1, Holding(PIPE, 0));
	CHECK(book.Settle(GUARD, GUN, true, Holding(PIPE, 1)) == Step::kLanded);  // in the body though the reference still lies: no third ask
	CHECK(book.Settle(GUARD, GUN, true, Holding(PIPE, 1)) == Step::kNothing);
	// The baseline is the first ask's: a later ask's count (one already in) never moves it.
	constexpr std::uint32_t BATON = 0x00405678;
	CHECK(book.Look(GUARD, BATON, true) == Step::kTry);
	book.Asked(GUARD, BATON, BATON_BASE, 1, Holding(BATON_BASE, 0));
	book.Asked(GUARD, BATON, BATON_BASE, 1, Holding(BATON_BASE, 1));
	CHECK(book.Settle(GUARD, BATON, true, Holding(BATON_BASE, 1)) == Step::kLanded);
}

TEST("death drops: a drop's state is its body's, keyed by handle: a reused form ID or handle value on the next body is asked for again")
{
	DeathDropRules::Book book;
	const auto           t0 = Clock::now();
	constexpr std::uint32_t GUN = 0x00401234;
	book.Add(GUARD, t0);
	CHECK(book.Look(GUARD, GUN, true) == Step::kTry);
	book.Asked(GUARD, GUN, 0x00024F55, 1, Holding(0x00024F55, 0));
	CHECK(book.Settle(GUARD, GUN, false, Holding(0x00024F55, 1)) == Step::kLanded);
	// The same value for another body's drop, at once or after the guard's watch ended: its own, asked for.
	book.Add(RAIDER, t0 + 1s);
	CHECK(book.Look(RAIDER, GUN, true) == Step::kTry);
	CHECK(book.Due(t0 + DeathDropRules::WATCH + 500ms) == std::vector<std::uint32_t>{ RAIDER });  // the guard's watch is over
	book.Add(GUARD, t0 + 20s);  // the same body watched again (a body raised and killed again): nothing of the last watch is kept
	CHECK(book.Look(GUARD, GUN, true) == Step::kTry);
	book.Clear();
	CHECK(book.Size() == 0);
}

TEST("death drops: a pickup asked and never seen land before the watch ends is counted once as failed")
{
	DeathDropRules::Book book;
	const auto           t0 = Clock::now();
	book.Add(GUARD, t0);
	CHECK(book.Look(GUARD, 0x00401234, true) == Step::kTry);
	book.Asked(GUARD, 0x00401234, 0x00024F55, 1, Holding(0x00024F55, 0));
	CHECK(book.Look(GUARD, 0x00405678, true) == Step::kTry);  // never asked: not counted
	CHECK(book.Due(t0 + DeathDropRules::WATCH + 1ms).empty());
	CHECK(book.TakeUnsettled() == 1);
	CHECK(book.TakeUnsettled() == 0);
}

TEST("death drops: a body being looted is held, its watch running on until WATCH after the menu closes")
{
	DeathDropRules::Book book;
	const auto           t0 = Clock::now();
	book.Add(GUARD, t0);
	book.Hold(GUARD, t0 + 6s);  // our player still has its loot menu open at 6 s
	CHECK(!book.Due(t0 + DeathDropRules::WATCH + 1s).empty());
	CHECK(book.Watches(GUARD));
	CHECK(book.Due(t0 + 6s + DeathDropRules::WATCH + 1ms).empty());
	CHECK(!book.Watches(GUARD));
	book.Hold(RAIDER, t0);  // not watched: nothing
	CHECK(!book.Watches(RAIDER));
}

TEST("death drops: a word about a body is said once a watch, each kind apart")
{
	DeathDropRules::Book book;
	const auto           t0 = Clock::now();
	CHECK(!book.First(GUARD, DeathDropRules::TOLD_HELD));  // not watched
	book.Add(GUARD, t0);
	CHECK(book.First(GUARD, DeathDropRules::TOLD_HELD));
	CHECK(!book.First(GUARD, DeathDropRules::TOLD_HELD));
	CHECK(book.First(GUARD, DeathDropRules::TOLD_ASH));
	CHECK(!book.First(GUARD, DeathDropRules::TOLD_ASH));
}

TEST("death drops: what a put-back brought past its drop is every base the body holds more of, less the drop itself")
{
	using DeathDropRules::Inventory;
	using DeathDropRules::Surplus;
	constexpr std::uint32_t PIPE = 0x00024F55, ROUNDS = 0x0004CE87, CAPS = 0x0000000F, ARMOR = 0x000AF0E4;
	// The rig, 2026-12-01 (GitHub #731): the guard's pipe gun put back brought 24 .38 rounds along, the body 12 -> 36.
	const Inventory died{ { CAPS, 2 }, { ROUNDS, 12 }, { ARMOR, 1 } };
	const Inventory landed{ { CAPS, 2 }, { PIPE, 1 }, { ROUNDS, 36 }, { ARMOR, 1 } };
	CHECK((Surplus(died, landed, PIPE, 1) == Inventory{ { ROUNDS, 24 } }));
	// Nothing past the drop: nothing (a baton, or a gun whose pickup brought no rounds).
	CHECK((Surplus(died, { { CAPS, 2 }, { PIPE, 1 }, { ROUNDS, 12 }, { ARMOR, 1 } }, PIPE, 1).empty()));
	// The drop's own base past its count (a second gun) and a base the body never held at all are brought in too.
	CHECK((Surplus(died, { { CAPS, 2 }, { PIPE, 2 }, { ROUNDS, 12 }, { ARMOR, 1 }, { 0x00012345, 3 } }, PIPE, 1) ==
	      Inventory{ { PIPE, 1 }, { 0x00012345, 3 } }));
	// A stack of the drop's base (ammo it dropped) counts whole; a base held in several stacks is added up.
	CHECK((Surplus({ { ROUNDS, 5 }, { ROUNDS, 7 } }, { { ROUNDS, 30 }, { ROUNDS, 7 } }, ROUNDS, 25).empty()));
	CHECK((Surplus({ { ROUNDS, 5 }, { ROUNDS, 7 } }, { { ROUNDS, 30 }, { ROUNDS, 8 } }, ROUNDS, 25) == Inventory{ { ROUNDS, 1 } }));
	// Never what the body holds fewer of (a player took some since), never a base it holds as many of.
	CHECK((Surplus(died, { { CAPS, 0 }, { PIPE, 1 }, { ROUNDS, 3 } }, PIPE, 1).empty()));
}

TEST("death drops: a put-back that brought more than its drop owes it back, once, and a watch that ends owing counts failed")
{
	DeathDropRules::Book    book;
	const auto              t0 = Clock::now();
	constexpr std::uint32_t GUN = 0x00401234, PIPE = 0x00024F55, ROUNDS = 0x0004CE87;
	using DeathDropRules::Inventory;
	book.Add(GUARD, t0);
	CHECK(book.Look(GUARD, GUN, true) == Step::kTry);
	book.Asked(GUARD, GUN, PIPE, 1, { { ROUNDS, 12 } });
	CHECK(book.Owed(GUARD).empty());
	CHECK((book.Settle(GUARD, GUN, true, { { ROUNDS, 12 } }) == Step::kTry));  // not landed yet: nothing owed
	CHECK(book.Owed(GUARD).empty());
	book.Asked(GUARD, GUN, PIPE, 1, { { ROUNDS, 12 } });
	CHECK((book.Settle(GUARD, GUN, false, { { PIPE, 1 }, { ROUNDS, 36 } }) == Step::kLanded));
	CHECK((book.Owed(GUARD) == Inventory{ { ROUNDS, 24 } }));
	CHECK((book.Owed(GUARD) == Inventory{ { ROUNDS, 24 } }));  // asked again (not taken out yet): the same, never more
	CHECK((book.Settle(GUARD, GUN, false, { { PIPE, 1 }, { ROUNDS, 36 } }) == Step::kNothing));  // landed once: owes once
	CHECK((book.Owed(GUARD) == Inventory{ { ROUNDS, 24 } }));
	book.GaveBack(GUARD);
	CHECK(book.Owed(GUARD).empty());
	CHECK(book.Owed(RAIDER).empty());  // not watched
	CHECK(book.Due(t0 + DeathDropRules::WATCH + 1ms).empty());
	CHECK(book.TakeUnsettled() == 0);  // landed and given back: nothing failed

	// Owing still when the watch ends (the body never got ready for item work): counted failed, once.
	book.Add(RAIDER, t0);
	CHECK(book.Look(RAIDER, GUN, true) == Step::kTry);
	book.Asked(RAIDER, GUN, PIPE, 1, {});
	CHECK((book.Settle(RAIDER, GUN, false, { { PIPE, 1 }, { ROUNDS, 6 } }) == Step::kLanded));
	CHECK((book.Owed(RAIDER) == Inventory{ { ROUNDS, 6 } }));
	CHECK(book.Due(t0 + DeathDropRules::WATCH + 1ms).empty());
	CHECK(book.TakeUnsettled() == 1);
	CHECK(book.Owed(RAIDER).empty());
}
