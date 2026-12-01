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
	using DeathDropRules::Verdict;

	constexpr std::uint32_t GUARD = 0x00002F88;  // a Diamond City guard the rig killed (2026-11-30)
	constexpr std::uint32_t RAIDER = 0x0001FA04;

	// The guard's pipe gun, just dropped by the engine as it died: a runtime reference lying beside the body.
	constexpr Item DROPPED{ .there = true, .madeAtRuntime = true, .inWorld = true, .carriable = true, .distance = 90.0f };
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
