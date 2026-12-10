#include "Test.h"
#include "game/DeferredDelete.h"
#include "game/StandInRange.h"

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
	using DeferredDelete::Settle;
	DeferredDelete::Root root;
	const auto spawned = r0;
	const auto buried = r0 + 2s;
	DeferredDelete::See(root, 0, r0);
	CHECK(DeferredDelete::Settled(root, false, spawned, buried, r0 + 2s) == Settle::kWait);  // no 3D yet: still loading
	DeferredDelete::See(root, OLD_ROOT, r0 + 3s);                                      // its 3D came
	CHECK(DeferredDelete::Settled(root, false, spawned, buried, r0 + 3s) == Settle::kWait);
	CHECK(DeferredDelete::Settled(root, false, spawned, buried, r0 + 3s + DeferredDelete::SETTLE - 1ms) == Settle::kWait);
	CHECK(DeferredDelete::Settled(root, false, spawned, buried, r0 + 3s + DeferredDelete::SETTLE) == Settle::kSettled);
	// one whose 3D never came goes MAX_WAIT after it was placed, as Safe says
	DeferredDelete::Root never;
	DeferredDelete::See(never, 0, r0);
	CHECK(DeferredDelete::Settled(never, false, spawned, r0, r0 + DeferredDelete::MAX_WAIT - 1ms) == Settle::kWait);
	CHECK(DeferredDelete::Settled(never, false, spawned, r0, r0 + DeferredDelete::MAX_WAIT) == Settle::kSettled);
}

TEST("deferred delete: a stand-in asked to rebuild its 3D is not disabled until the new 3D is in and settled (0.29.10)")
{
	// Live: rebuilt for a faded-out 3D, replaced 5 s later with the old 3D still there; the crash came 3 s after.
	using DeferredDelete::Settle;
	DeferredDelete::Root root;
	const auto spawned = r0;
	DeferredDelete::See(root, OLD_ROOT, r0);
	CHECK(DeferredDelete::Settled(root, false, spawned, r0 + 10s, r0 + 10s) == Settle::kSettled);
	DeferredDelete::AskedRebuild(root, OLD_ROOT, r0 + 10s);
	CHECK(DeferredDelete::RebuildPending(root, r0 + 10s));
	const auto buried = r0 + 15s;
	CHECK(!DeferredDelete::See(root, OLD_ROOT, r0 + 15s));  // 5 s on, the old 3D still there: the new one is on its way
	CHECK(DeferredDelete::Settled(root, false, spawned, buried, r0 + 15s) == Settle::kWait);
	CHECK(DeferredDelete::See(root, NEW_ROOT, r0 + 16s));  // the new one came: said, once
	CHECK(!DeferredDelete::See(root, NEW_ROOT, r0 + 16s + 100ms));
	CHECK(!DeferredDelete::RebuildPending(root, r0 + 16s));
	CHECK(DeferredDelete::Settled(root, false, spawned, buried, r0 + 16s) == Settle::kWait);
	CHECK(DeferredDelete::Settled(root, false, spawned, buried, r0 + 16s + DeferredDelete::SETTLE) == Settle::kSettled);
}

TEST("deferred delete: a rebuild whose new 3D comes at the old one's address still counts once the old one went")
{
	DeferredDelete::Root root;
	DeferredDelete::AskedRebuild(root, OLD_ROOT, r0);
	CHECK(!DeferredDelete::See(root, 0, r0 + 100ms));  // Reset3D took the old 3D away
	CHECK(DeferredDelete::See(root, OLD_ROOT, r0 + 2s));  // the allocator gave the new root the same address
	CHECK(!DeferredDelete::RebuildPending(root, r0 + 2s));
	CHECK(DeferredDelete::Settled(root, false, r0 - 10s, r0 + 1s, r0 + 2s + DeferredDelete::SETTLE) == DeferredDelete::Settle::kSettled);
}

TEST("deferred delete: a 3D dropped to nothing is waited for, not taken for one that never came")
{
	using DeferredDelete::Settle;
	DeferredDelete::Root root;
	DeferredDelete::See(root, OLD_ROOT, r0);
	DeferredDelete::See(root, 0, r0 + 60s);  // the engine dropped it, to load another (no rebuild of ours)
	const auto buried = r0 + 60s;
	CHECK(DeferredDelete::Settled(root, false, r0, buried, r0 + 61s) == Settle::kWait);  // placed long ago: once, that let it go at once
	DeferredDelete::See(root, NEW_ROOT, r0 + 63s);
	CHECK(DeferredDelete::Settled(root, false, r0, buried, r0 + 63s + DeferredDelete::SETTLE) == Settle::kSettled);
}

TEST("deferred delete: the whole wait is capped MAX_WAIT from the burial, said as capped")
{
	using DeferredDelete::Settle;
	// a rebuild that never shows
	DeferredDelete::Root never;
	DeferredDelete::See(never, OLD_ROOT, r0);
	DeferredDelete::AskedRebuild(never, OLD_ROOT, r0 + 5s);
	const auto buried = r0 + 6s;
	CHECK(DeferredDelete::Settled(never, false, r0, buried, buried + DeferredDelete::MAX_WAIT - 1ms) == Settle::kWait);
	CHECK(DeferredDelete::Settled(never, false, r0, buried, buried + DeferredDelete::MAX_WAIT) == Settle::kCapped);
	// a 3D gone and never back
	DeferredDelete::Root gone;
	DeferredDelete::See(gone, OLD_ROOT, r0);
	DeferredDelete::See(gone, 0, r0 + 1s);
	CHECK(DeferredDelete::Settled(gone, false, r0, r0 + 2s, r0 + 2s + DeferredDelete::MAX_WAIT - 1ms) == Settle::kWait);
	CHECK(DeferredDelete::Settled(gone, false, r0, r0 + 2s, r0 + 2s + DeferredDelete::MAX_WAIT) == Settle::kCapped);
	// a 3D that keeps changing, every half second
	DeferredDelete::Root changing;
	auto t = r0;
	for (; t < r0 + DeferredDelete::MAX_WAIT; t += 500ms) {
		DeferredDelete::See(changing, (t - r0) / 500ms % 2 ? OLD_ROOT : NEW_ROOT, t);
		CHECK(DeferredDelete::Settled(changing, false, r0 - 1min, r0, t) == Settle::kWait);
	}
	DeferredDelete::See(changing, 0x1A7EA000000, t);
	CHECK(DeferredDelete::Settled(changing, false, r0 - 1min, r0, t) == Settle::kCapped);
}

TEST("deferred delete: a 3D gone with its cell (a door, a coc, a fast travel) is not waited for, nor said as capped")
{
	using DeferredDelete::Settle;
	DeferredDelete::Root root;
	DeferredDelete::See(root, OLD_ROOT, r0);
	DeferredDelete::See(root, 0, r0 + 6s);  // its cell detached: the 3D went with it
	CHECK(DeferredDelete::Settled(root, true, r0, r0 + 6s, r0 + 6s) == Settle::kSettled);
	CHECK(DeferredDelete::Settled(root, false, r0, r0 + 6s, r0 + 6s) == Settle::kWait);  // in a cell not let go of, it is waited for
	// one that never had a 3D keeps Safe's wait, cell or none (it may still be loading into a cell as it attaches)
	DeferredDelete::Root never;
	CHECK(DeferredDelete::Settled(never, true, r0, r0, r0 + 1s) == Settle::kWait);
	// and a 3D still there is judged as ever
	DeferredDelete::Root there;
	DeferredDelete::See(there, OLD_ROOT, r0);
	CHECK(DeferredDelete::Settled(there, true, r0, r0, r0 + 500ms) == Settle::kWait);
	CHECK(DeferredDelete::Settled(there, true, r0, r0, r0 + DeferredDelete::SETTLE) == Settle::kSettled);
}

TEST("deferred delete: a rebuild of ours on its way is waited for even with its cell let go of (a detach may not cancel the load)")
{
	using DeferredDelete::Settle;
	DeferredDelete::Root root;
	DeferredDelete::See(root, OLD_ROOT, r0);
	DeferredDelete::AskedRebuild(root, OLD_ROOT, r0 + 5s);
	DeferredDelete::See(root, 0, r0 + 6s);  // the cell detached as the rebuild was queued: the 3D went to nothing
	CHECK(DeferredDelete::RebuildPending(root, r0 + 6s));
	CHECK(DeferredDelete::Settled(root, true, r0, r0 + 6s, r0 + 6s) == Settle::kWait);
	CHECK(DeferredDelete::Settled(root, true, r0, r0 + 6s, r0 + 6s + DeferredDelete::MAX_WAIT - 1ms) == Settle::kWait);
	CHECK(DeferredDelete::Settled(root, true, r0, r0 + 6s, r0 + 6s + DeferredDelete::MAX_WAIT) == Settle::kCapped);
	// the rebuild's 3D came after all: settled the usual way
	DeferredDelete::See(root, NEW_ROOT, r0 + 8s);
	CHECK(DeferredDelete::Settled(root, true, r0, r0 + 6s, r0 + 8s) == Settle::kWait);
	CHECK(DeferredDelete::Settled(root, true, r0, r0 + 6s, r0 + 8s + DeferredDelete::SETTLE) == Settle::kSettled);
}

TEST("deferred delete: only a cell gone or going is let go of; one on its way in keeps the wait")
{
	using StandInRange::CellState;
	CHECK(StandInRange::LetGo(CellState::kNotLoaded));
	CHECK(StandInRange::LetGo(CellState::kUnloading));
	CHECK(StandInRange::LetGo(CellState::kLoaded));
	CHECK(StandInRange::LetGo(CellState::kDetaching));
	CHECK(!StandInRange::LetGo(CellState::kLoadingData));
	CHECK(!StandInRange::LetGo(CellState::kLoading));
	CHECK(!StandInRange::LetGo(CellState::kAttachQueued));
	CHECK(!StandInRange::LetGo(CellState::kAttaching));
	CHECK(!StandInRange::LetGo(CellState::kAttached));
	// a 3D gone to nothing while its cell is attaching is waited for, up to the cap
	using DeferredDelete::Settle;
	DeferredDelete::Root root;
	DeferredDelete::See(root, OLD_ROOT, r0);
	DeferredDelete::See(root, 0, r0 + 6s);
	const bool attaching = StandInRange::LetGo(CellState::kAttaching);
	CHECK(DeferredDelete::Settled(root, attaching, r0, r0 + 6s, r0 + 7s) == Settle::kWait);
	CHECK(DeferredDelete::Settled(root, attaching, r0, r0 + 6s, r0 + 6s + DeferredDelete::MAX_WAIT) == Settle::kCapped);
}
