#include "Test.h"
#include "game/DeferredDelete.h"
#include "game/StandInRange.h"

#include <vector>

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


namespace
{
	// A stand-in's tree: the root, then a_count nodes from a_first on (0x200 apart, as a NiNode's size would have them).
	std::vector<std::uintptr_t> TreeOf(std::uintptr_t a_root, std::uintptr_t a_first, std::size_t a_count)
	{
		std::vector<std::uintptr_t> tree{ a_root };
		for (std::size_t i = 0; i < a_count; ++i) {
			tree.push_back(a_first + i * 0x200);
		}
		return tree;
	}

	// a_tree with its last a_replaced nodes put at new addresses (from a_at on).
	std::vector<std::uintptr_t> Rebuilt(std::vector<std::uintptr_t> a_tree, std::size_t a_replaced, std::uintptr_t a_at = 0x1A7F0000000)
	{
		for (std::size_t i = a_tree.size() - a_replaced; i < a_tree.size(); ++i) {
			a_tree[i] = a_at + i * 0x200;
		}
		return a_tree;
	}

	// Its face node: the tree's tenth node (the head, built again by a rebuild, untouched by gear: Rebuilt replaces the end).
	DeferredDelete::Tree With(const std::vector<std::uintptr_t>& a_nodes, std::uintptr_t a_face, bool a_capped = false)
	{
		return DeferredDelete::Tree{ .nodes = a_nodes, .face = a_face, .capped = a_capped };
	}

	constexpr std::size_t FACE_AT = 10;

	// a rebuild's tree: a_tree with its last a_replaced nodes new and its face node too
	std::vector<std::uintptr_t> RebuiltWithFace(const std::vector<std::uintptr_t>& a_tree, std::size_t a_replaced, std::uintptr_t a_newFace)
	{
		auto tree = Rebuilt(a_tree, a_replaced);
		tree[FACE_AT] = a_newFace;
		return tree;
	}

	constexpr std::uintptr_t NEW_FACE = 0x1A7F3000000;

	DeferredDelete::Root AskedOn(const std::vector<std::uintptr_t>& a_tree, RootClock::time_point a_at, bool a_capped = false)
	{
		DeferredDelete::Root root;
		DeferredDelete::See(root, OLD_ROOT, a_at - 10s);
		DeferredDelete::AskedRebuild(root, OLD_ROOT, a_at, With(a_tree, a_tree[FACE_AT], a_capped));
		return root;
	}
}

TEST("deferred delete: a rebuild that replaces part of the tree and the face under the same root is seen, and settles (rig batch 2)")
{
	// Live: every Reset3D kept the root and built 22-29 of 67-69 nodes anew; watching the root alone, each waited the cap.
	using DeferredDelete::Settle;
	using DeferredDelete::TreeSaw;
	const auto before = TreeOf(OLD_ROOT, 0x1A7E9F00000, 67);
	auto       root = AskedOn(before, r0 + 5s);
	CHECK(DeferredDelete::WatchTree(root, r0 + 5s));
	CHECK(DeferredDelete::SeeTree(root, With(before, before[FACE_AT]), r0 + 6s) == TreeSaw::kNothing);  // not yet
	CHECK(DeferredDelete::RebuildPending(root, r0 + 6s));
	const auto after = RebuiltWithFace(before, 25, NEW_FACE);
	CHECK(!DeferredDelete::See(root, OLD_ROOT, r0 + 7s));                                           // the root is the same
	CHECK(DeferredDelete::SeeTree(root, With(after, NEW_FACE), r0 + 7s) == TreeSaw::kRebuildIn);  // ... the tree and face are not
	CHECK(!DeferredDelete::RebuildPending(root, r0 + 7s));
	CHECK(DeferredDelete::SeeTree(root, With(after, NEW_FACE), r0 + 7s + 100ms) == TreeSaw::kNothing);  // said once
	const auto buried = r0 + 7s;
	CHECK(DeferredDelete::Settled(root, false, r0, buried, r0 + 7s + 500ms) == Settle::kWait);
	// a part still coming within the second: the settle starts again from it, not "changed again"
	auto more = after;
	more.push_back(0x1A7F1000000);
	CHECK(DeferredDelete::WatchTree(root, r0 + 7s + 800ms));
	CHECK(DeferredDelete::SeeTree(root, With(more, NEW_FACE), r0 + 7s + 800ms) == TreeSaw::kNothing);
	CHECK(DeferredDelete::Settled(root, false, r0, buried, r0 + 8s + 500ms) == Settle::kWait);
	CHECK(DeferredDelete::Settled(root, false, r0, buried, r0 + 7s + 800ms + DeferredDelete::SETTLE) == Settle::kSettled);
	// watched a while after, then not
	CHECK(!DeferredDelete::WatchTree(root, r0 + 7s + 800ms + DeferredDelete::WATCH_AFTER));
	// a face node only now (none as it was asked) counts as new
	auto headless = AskedOn(before, r0);
	headless.faceAtRebuild = 0;
	CHECK(DeferredDelete::SeeTree(headless, With(after, NEW_FACE), r0 + 2s) == TreeSaw::kRebuildIn);
}

TEST("deferred delete: an outfit swap as big as a rebuild is not one: the face node is kept, and the cap waits (review)")
{
	// 7 gone and 7 new of 68 passes REPLACED: counts alone took a swap for the rebuild, and a buried stand-in went a second
	// after, the real Reset3D maybe still queued (0.29.10's pattern).
	using DeferredDelete::Settle;
	using DeferredDelete::TreeSaw;
	const auto before = TreeOf(OLD_ROOT, 0x1A7E9F00000, 67);
	auto       root = AskedOn(before, r0);
	const auto swapped = Rebuilt(before, 20);  // its face node kept
	CHECK(DeferredDelete::SeeTree(root, With(swapped, before[FACE_AT]), r0 + 1s) == TreeSaw::kNothing);
	CHECK(root.countOnly);  // said at the cap
	CHECK(DeferredDelete::RebuildPending(root, r0 + 1s));
	CHECK(DeferredDelete::Settled(root, false, r0 - 1min, r0 + 1s, r0 + 3s) == Settle::kWait);
	CHECK(DeferredDelete::Settled(root, false, r0 - 1min, r0 + 1s, r0 + 1s + DeferredDelete::MAX_WAIT) == Settle::kCapped);
	// a new face node at the old address, or the old one still in the tree, is not new either
	auto same = AskedOn(before, r0);
	CHECK(DeferredDelete::SeeTree(same, With(RebuiltWithFace(before, 25, before[FACE_AT]), before[FACE_AT]), r0 + 1s) == TreeSaw::kNothing);
	auto both = AskedOn(before, r0);
	auto withOld = Rebuilt(before, 25);
	withOld.push_back(NEW_FACE);
	CHECK(DeferredDelete::SeeTree(both, With(withOld, NEW_FACE), r0 + 1s) == TreeSaw::kNothing);
	// a piece put on (new nodes, none gone) and a small swap are not either
	auto small = AskedOn(before, r0);
	auto worn = before;
	worn.push_back(0x1A7F2000000);
	worn.push_back(0x1A7F2000200);
	CHECK(DeferredDelete::SeeTree(small, With(worn, before[FACE_AT]), r0 + 1s) == TreeSaw::kNothing);
	CHECK(DeferredDelete::SeeTree(small, With(RebuiltWithFace(before, 4, NEW_FACE), NEW_FACE), r0 + 2s) == TreeSaw::kNothing);  // 4 of 68: under REPLACED
	CHECK(!small.countOnly);
}

TEST("deferred delete: our gear work while a rebuild is on its way is taken into what the tree is set against (review)")
{
	using DeferredDelete::TreeSaw;
	const auto before = TreeOf(OLD_ROOT, 0x1A7E9F00000, 67);
	auto       root = AskedOn(before, r0);
	DeferredDelete::GearChanged(root, r0 + 1s);
	// the outfit's pieces load over the next seconds: taken in, even with a new face (a rebuild then is missed: the cap)
	const auto dressed = Rebuilt(before, 20, 0x1A7F5000000);
	CHECK(DeferredDelete::SeeTree(root, With(dressed, before[FACE_AT]), r0 + 2s) == TreeSaw::kNothing);
	CHECK(DeferredDelete::SeeTree(root, With(RebuiltWithFace(dressed, 3, NEW_FACE), NEW_FACE), r0 + 3s) == TreeSaw::kNothing);
	CHECK(DeferredDelete::RebuildPending(root, r0 + 3s));
	CHECK(root.faceAtRebuild == NEW_FACE);  // taken in
	// after GEAR_QUIET, the rebuild against the dressed tree is seen
	const auto at = r0 + 1s + DeferredDelete::GEAR_QUIET;
	auto       rebuilt = RebuiltWithFace(dressed, 25, 0x1A7F6000000);
	CHECK(DeferredDelete::SeeTree(root, With(rebuilt, 0x1A7F6000000), at) == TreeSaw::kRebuildIn);
	// gear work after the rebuild came does not read as "changed again"
	DeferredDelete::GearChanged(root, at + 2s);
	CHECK(DeferredDelete::SeeTree(root, With(Rebuilt(rebuilt, 5, 0x1A7F7000000), 0x1A7F6000000), at + 2s + 100ms) == TreeSaw::kNothing);
}

TEST("deferred delete: a walk stopped at its limit is never taken as the rebuild; the cap waits (review)")
{
	// Over 160 nodes the walk stops: a piece added early in it pushes nodes off the end, which reads as nodes gone.
	using DeferredDelete::TreeSaw;
	const auto big = TreeOf(OLD_ROOT, 0x1A7E9F00000, 159);
	auto       atAsk = AskedOn(big, r0, true);
	CHECK(atAsk.treeCapped);
	CHECK(DeferredDelete::SeeTree(atAsk, With(RebuiltWithFace(big, 40, NEW_FACE), NEW_FACE), r0 + 1s) == TreeSaw::kNothing);
	CHECK(DeferredDelete::RebuildPending(atAsk, r0 + 1s));
	auto now = AskedOn(big, r0);
	CHECK(DeferredDelete::SeeTree(now, With(RebuiltWithFace(big, 40, NEW_FACE), NEW_FACE, true), r0 + 1s) == TreeSaw::kNothing);
	// not capped either time: seen
	auto neither = AskedOn(big, r0);
	CHECK(DeferredDelete::SeeTree(neither, With(RebuiltWithFace(big, 24, NEW_FACE), NEW_FACE), r0 + 1s) == TreeSaw::kRebuildIn);
	// a new ask starts the walk's flag afresh
	DeferredDelete::AskedRebuild(atAsk, OLD_ROOT, r0 + 2s, With(big, big[FACE_AT]));
	CHECK(!atAsk.treeCapped);
}

TEST("deferred delete: a plain stand-in's tree past the crash journal's 160 nodes is within the tree watch's walk, and its rebuild is seen (rig)")
{
	// The rig's plain stand-in had more than 160 nodes: the walk stopped there and its rebuild was never seen. The watch walks
	// TREE_NODES now, room for that tree and gear on it.
	using DeferredDelete::TreeSaw;
	CHECK(DeferredDelete::TREE_NODES >= 3 * 160);
	const auto plain = TreeOf(OLD_ROOT, 0x1A7E9F00000, 240);
	CHECK(plain.size() < DeferredDelete::TREE_NODES);
	auto root = AskedOn(plain, r0);
	CHECK(!root.treeCapped);
	CHECK(DeferredDelete::SeeTree(root, With(RebuiltWithFace(plain, 60, NEW_FACE), NEW_FACE), r0 + 2s) == TreeSaw::kRebuildIn);
	CHECK(!DeferredDelete::RebuildPending(root, r0 + 2s));
}

TEST("deferred delete: a rebuilt tree that changes again after standing a second is said, to measure staged rebuilds (review)")
{
	using DeferredDelete::TreeSaw;
	const auto before = TreeOf(OLD_ROOT, 0x1A7E9F00000, 67);
	auto       root = AskedOn(before, r0);
	const auto after = RebuiltWithFace(before, 25, NEW_FACE);
	CHECK(DeferredDelete::SeeTree(root, With(after, NEW_FACE), r0 + 2s) == TreeSaw::kRebuildIn);
	CHECK(DeferredDelete::SeeTree(root, With(after, NEW_FACE), r0 + 3s) == TreeSaw::kNothing);  // unchanged
	auto second = after;
	second.push_back(0x1A7F8000000);
	CHECK(DeferredDelete::SeeTree(root, With(second, NEW_FACE), r0 + 3s + 500ms) == TreeSaw::kChangedAgain);  // stood 1.5 s
	CHECK(DeferredDelete::SeeTree(root, With(second, NEW_FACE), r0 + 4s) == TreeSaw::kNothing);  // said once a change
	second.push_back(0x1A7F8000200);
	CHECK(DeferredDelete::SeeTree(root, With(second, NEW_FACE), r0 + 4s + 200ms) == TreeSaw::kNothing);  // within a second of the last
	CHECK(DeferredDelete::WatchTree(root, r0 + 4s + 200ms + DeferredDelete::WATCH_AFTER - 1ms));
}

TEST("deferred delete: a rebuild not seen STALE after it was asked is no longer waited for, nor its tree watched")
{
	using DeferredDelete::Settle;
	const auto before = TreeOf(OLD_ROOT, 0x1A7E9F00000, 67);
	auto       root = AskedOn(before, r0);
	CHECK(DeferredDelete::WatchTree(root, r0 + DeferredDelete::STALE - 1s));
	CHECK(!DeferredDelete::WatchTree(root, r0 + DeferredDelete::STALE));
	CHECK(!DeferredDelete::RebuildPending(root, r0 + DeferredDelete::STALE));
	// buried long after: settled as any 3D standing unchanged, no cap
	CHECK(DeferredDelete::Settled(root, false, r0, r0 + 2min, r0 + 2min) == Settle::kSettled);
	// and none is watched without a rebuild of ours, or without a 3D
	DeferredDelete::Root plain;
	DeferredDelete::See(plain, OLD_ROOT, r0);
	CHECK(!DeferredDelete::WatchTree(plain, r0));
	DeferredDelete::Root gone;
	DeferredDelete::AskedRebuild(gone, 0, r0);
	CHECK(!DeferredDelete::WatchTree(gone, r0));
}

namespace
{
	// The one buried, still there under its id at its address, shown.
	DeferredDelete::LostLook BuriedOne()
	{
		return { .formThere = true, .sameAddress = true, .ours = true, .deleted = false, .disabled = false };
	}
}

TEST("deferred delete: a graveyard handle that fails: the engine took it with its cell, nothing to do")
{
	using DeferredDelete::Lost;
	CHECK(DeferredDelete::WhenLost({}, true, std::nullopt) == Lost::kGone);
	CHECK(DeferredDelete::WhenLost({}, false, 10s) == Lost::kGone);
}

TEST("deferred delete: a lost handle's id given to another reference is never touched (review: a reused id, a light on the same base)")
{
	using DeferredDelete::Lost;
	// the friend's next stand-in under the id: ours, the same base, another address
	auto next = BuriedOne();
	next.sameAddress = false;
	CHECK(DeferredDelete::WhenLost(next, true, std::nullopt) == Lost::kOther);
	CHECK(DeferredDelete::WhenLost(next, true, 5s) == Lost::kOther);
	// a light of ours (lights share a base), shown, safe to disable: still not ours to touch
	auto light = BuriedOne();
	light.sameAddress = false;
	CHECK(DeferredDelete::WhenLost(light, true, std::nullopt) == Lost::kOther);
	// the game's own reference at the old address under the id (not placed by us)
	auto theirs = BuriedOne();
	theirs.ours = false;
	CHECK(DeferredDelete::WhenLost(theirs, true, std::nullopt) == Lost::kOther);
	// ABA: the friend's next stand-in given the freed id at the freed address, on the same base: everything matches but that
	// it is a friend's current one. Never taken for the buried one, whichever runs first in the frame
	auto aba = BuriedOne();
	aba.current = true;
	CHECK(DeferredDelete::WhenLost(aba, true, std::nullopt) == Lost::kOther);
	CHECK(DeferredDelete::WhenLost(aba, false, std::nullopt) == Lost::kOther);
	aba.disabled = true;  // (one the engine disabled under it: still not ours to delete)
	CHECK(DeferredDelete::WhenLost(aba, true, 5s) == Lost::kOther);
	// even disabled or deleted, another's is left alone
	next.disabled = true;
	next.deleted = true;
	CHECK(DeferredDelete::WhenLost(next, true, 5s) == Lost::kOther);
}

TEST("deferred delete: the one buried, its handle lost, goes the graveyard's way: never disabled with our rebuild on its way (review)")
{
	using DeferredDelete::Lost;
	using DeferredDelete::Settle;
	// a rebuild of ours on its way: SafeToDisable is Settled's answer, which waits (the cap from burial still bounds it)
	DeferredDelete::Root root;
	DeferredDelete::See(root, OLD_ROOT, r0);
	DeferredDelete::AskedRebuild(root, OLD_ROOT, r0 + 1s);
	const auto buried = r0 + 2s;
	const bool safeNow = DeferredDelete::Settled(root, true, r0, buried, r0 + 3s) == Settle::kSettled;
	CHECK(!safeNow);
	CHECK(DeferredDelete::WhenLost(BuriedOne(), safeNow, std::nullopt) == Lost::kWait);
	// once safe: disabled; a moment later, marked for deletion; never both in one frame
	CHECK(DeferredDelete::WhenLost(BuriedOne(), true, std::nullopt) == Lost::kDisable);
	auto disabled = BuriedOne();
	disabled.disabled = true;
	CHECK(DeferredDelete::WhenLost(disabled, true, 0s) == Lost::kWait);
	CHECK(DeferredDelete::WhenLost(disabled, true, DeferredDelete::DELETE_AFTER_DISABLE - 1ms) == Lost::kWait);
	CHECK(DeferredDelete::WhenLost(disabled, true, DeferredDelete::DELETE_AFTER_DISABLE) == Lost::kDelete);
	// disabled not by us (no time of ours): waits, the caller counting from when it saw it
	CHECK(DeferredDelete::WhenLost(disabled, true, std::nullopt) == Lost::kWait);
	// already marked for deletion: let go of
	auto deleted = disabled;
	deleted.deleted = true;
	CHECK(DeferredDelete::WhenLost(deleted, false, std::nullopt) == Lost::kDeleted);
}
