#include "Test.h"
#include "game/DeferredDelete.h"

using namespace std::chrono_literals;

TEST("deferred delete: a stand-in with its 3D loaded can go at once")
{
	CHECK(DeferredDelete::Safe(true, 0ms));
}

TEST("deferred delete: one still loading waits, but not forever")
{
	CHECK(!DeferredDelete::Safe(false, 0ms));
	CHECK(!DeferredDelete::Safe(false, 2900ms));
	CHECK(DeferredDelete::Safe(false, DeferredDelete::MAX_WAIT));
}

TEST("deferred delete: a stand-in in the player's conversation is kept while it lasts")
{
	CHECK(DeferredDelete::Held(true, 0ms));
	CHECK(DeferredDelete::Held(true, 59s));
	CHECK(!DeferredDelete::Held(false, 0ms));
}

TEST("deferred delete: but not for ever")
{
	CHECK(!DeferredDelete::Held(true, DeferredDelete::MAX_HOLD));
	CHECK(!DeferredDelete::Held(true, 10min));
}

TEST("deferred delete: a reference is marked for deletion only a second after it was disabled")
{
	CHECK(!DeferredDelete::MayDelete(std::nullopt));
	CHECK(!DeferredDelete::MayDelete(999ms));
	CHECK(DeferredDelete::MayDelete(DeferredDelete::DELETE_AFTER_DISABLE));
	CHECK(DeferredDelete::MayDelete(5s));
}

TEST("deferred delete: not even before a save: one disabled in the save's flush waits")
{
	// The flush before a save disables what still stands and asks at once: the answer must be no, or it is
	// disabled and deleted in one frame (a physics job crashed on the freed stand-in after a save).
	CHECK(!DeferredDelete::MayDelete(0ms));
}

TEST("a reference marked for deletion is said once: first held, then quiet, and gone when its handle fails")
{
	using DeferredDelete::Outcome;
	CHECK(DeferredDelete::OutcomeOf(true, true, false) == Outcome::kHeld);
	CHECK(DeferredDelete::OutcomeOf(true, true, true) == Outcome::kQuiet);
	CHECK(DeferredDelete::OutcomeOf(false, false, true) == Outcome::kGone);
	CHECK(DeferredDelete::OutcomeOf(false, true, false) == Outcome::kGone);
}

TEST("a reference that resolves and is not marked deleted is told, once")
{
	using DeferredDelete::Outcome;
	CHECK(DeferredDelete::OutcomeOf(true, false, false) == Outcome::kNotMarked);
	CHECK(DeferredDelete::OutcomeOf(true, false, true) == Outcome::kQuiet);
}

namespace
{
	using RootClock = DeferredDelete::Root::Clock;
	const auto r0 = RootClock::time_point{} + 1h;
	constexpr std::uintptr_t OLD_ROOT = 0x1A7E9E28A00;
	constexpr std::uintptr_t NEW_ROOT = 0x1A7E9F00000;
}

TEST("deferred delete: a stand-in is disabled only once its 3D has stood a second unchanged")
{
	DeferredDelete::Root root;
	const auto spawned = r0;
	DeferredDelete::See(root, 0, r0);
	CHECK(!DeferredDelete::Settled(root, spawned, r0 + 2s));  // no 3D yet: still loading
	DeferredDelete::See(root, OLD_ROOT, r0 + 3s);              // its 3D came
	CHECK(!DeferredDelete::Settled(root, spawned, r0 + 3s));
	CHECK(!DeferredDelete::Settled(root, spawned, r0 + 3s + DeferredDelete::SETTLE - 1ms));
	CHECK(DeferredDelete::Settled(root, spawned, r0 + 3s + DeferredDelete::SETTLE));
	// one whose 3D never comes goes after MAX_WAIT, as Safe says
	DeferredDelete::Root never;
	DeferredDelete::See(never, 0, r0);
	CHECK(!DeferredDelete::Settled(never, spawned, r0 + DeferredDelete::MAX_WAIT - 1ms));
	CHECK(DeferredDelete::Settled(never, spawned, r0 + DeferredDelete::MAX_WAIT));
}

TEST("deferred delete: a stand-in asked to rebuild its 3D is not disabled until the new 3D is in and settled (0.29.10)")
{
	// Live: rebuilt for a faded-out 3D, replaced 5 s later with the old 3D still there; the crash came 3 s after.
	DeferredDelete::Root root;
	const auto spawned = r0;
	DeferredDelete::See(root, OLD_ROOT, r0);
	CHECK(DeferredDelete::Settled(root, spawned, r0 + 10s));
	DeferredDelete::AskedRebuild(root, OLD_ROOT, r0 + 10s);
	CHECK(DeferredDelete::RebuildPending(root, r0 + 10s));
	DeferredDelete::See(root, OLD_ROOT, r0 + 15s);  // 5 s on, the old 3D still there: the new one is on its way
	CHECK(!DeferredDelete::Settled(root, spawned, r0 + 15s));
	DeferredDelete::See(root, NEW_ROOT, r0 + 16s);  // the new one came
	CHECK(!DeferredDelete::RebuildPending(root, r0 + 16s));
	CHECK(!DeferredDelete::Settled(root, spawned, r0 + 16s));
	CHECK(DeferredDelete::Settled(root, spawned, r0 + 16s + DeferredDelete::SETTLE));
}

TEST("deferred delete: a rebuild whose new 3D comes at the old one's address still counts once the old one went")
{
	DeferredDelete::Root root;
	DeferredDelete::AskedRebuild(root, OLD_ROOT, r0);
	DeferredDelete::See(root, 0, r0 + 100ms);  // Reset3D took the old 3D away
	DeferredDelete::See(root, OLD_ROOT, r0 + 2s);  // the allocator gave the new root the same address
	CHECK(!DeferredDelete::RebuildPending(root, r0 + 2s));
	CHECK(DeferredDelete::Settled(root, r0 - 10s, r0 + 2s + DeferredDelete::SETTLE));
}

TEST("deferred delete: a rebuild that never shows is waited on MAX_WAIT, no longer")
{
	DeferredDelete::Root root;
	DeferredDelete::See(root, OLD_ROOT, r0);
	DeferredDelete::AskedRebuild(root, OLD_ROOT, r0 + 5s);
	CHECK(!DeferredDelete::Settled(root, r0, r0 + 5s + DeferredDelete::MAX_WAIT - 1ms));
	CHECK(DeferredDelete::Settled(root, r0, r0 + 5s + DeferredDelete::MAX_WAIT));
}
