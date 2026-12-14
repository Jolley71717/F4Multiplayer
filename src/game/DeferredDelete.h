#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// When a stand-in may be deleted. Deleting a reference whose 3D is still being loaded crashes the
// game when the loader thread finishes (it builds the animation graph of a freed actor), so a
// stand-in is only deleted once its 3D is in, or once the load has had ample time to finish.
namespace DeferredDelete
{
	constexpr auto MAX_WAIT = std::chrono::seconds(15);  // long enough for a load stall; a reference whose 3D never came is deleted after this

	constexpr bool Safe(bool a_has3D, std::chrono::steady_clock::duration a_sinceSpawn)
	{
		return a_has3D || a_sinceSpawn >= MAX_WAIT;
	}

	// A stand-in's 3D as our frames see it, so that it is disabled only once the engine is done with it (Settled). Having a 3D
	// is not enough: a rebuild we asked for (Actor::Reset3D, queued) loads its new 3D in the background while the old one is
	// still there, and a 3D that has only just come is still being finished (its head built, its graph set up). The stand-in
	// asked to rebuild a faded-out 3D and replaced five seconds later (StandInDraw.h) was disabled with that load possibly
	// still on its way, six times in the minute before a crash on a job thread that walked a freed node of an actor's 3D
	// (0.29.10, Fallout4.exe+0x4E5EBA). Addresses only: nothing here is ever dereferenced.
	constexpr auto SETTLE = std::chrono::seconds(1);  // a root this long unchanged is settled

	struct Root
	{
		using Clock = std::chrono::steady_clock;

		std::uintptr_t                   root = 0;  // its root as last seen (0: none)
		Clock::time_point                since{};   // ... since when
		std::optional<Clock::time_point> rebuildAt;      // when we last asked the engine to build its 3D again
		std::uintptr_t                   rootAtRebuild = 0;  // ... and the root it had then
		bool                             rebuildIn = false;  // a new root came since that rebuild was asked, or its tree was rebuilt under it
		bool                             had3D = false;      // it has had a 3D: none now is one dropped, not one still to come
		// The tree watch (SeeTree), while a rebuild of ours is on its way: the tree and face node it is set against, taken as
		// the rebuild was asked and again after any gear work of ours (GearChanged).
		std::vector<std::uintptr_t>      treeAtRebuild;      // sorted
		std::uintptr_t                   faceAtRebuild = 0;  // its face node then (0: none)
		bool                             treeCapped = false;  // the walk then stopped at its limit: not set against, the cap waited for
		bool                             countOnly = false;   // a change past REPLACED was seen with the face node kept (not taken as the rebuild)
		std::optional<Clock::time_point> gearAt;              // when gear work of ours on it was last done
		std::uint64_t                    tree = 0;            // its nodes as last watched (TreeSign), while WatchTree
	};

	// The rebuild under the same root. On the rig (rig batch 2) every Reset3D we asked for kept the root and rebuilt part of the
	// tree under it, 22-29 of 67-69 nodes new, so a watch on the root never saw it come and each stand-in waited the full cap.
	// Its tree is watched instead while a rebuild is on its way, and a little after. Counts alone cannot tell a rebuild from
	// gear: on 67 nodes REPLACED is 7 gone and 7 new, which an outfit swap can reach, and a rebuild taken as come too soon
	// disables a buried stand-in a second later with the real one maybe still queued (0.29.10's pattern). So a rebuild came
	// only once its face node is new too (Face::Rebuild's Reset3D builds the head again; no gear of ours does), REPLACED of the
	// nodes it had are gone and REPLACED of those it has are new; and what our own gear work changes is taken into what it is
	// set against (GearChanged). Anything short of that (a new face at the old address, a tree past the walk's limit) is not
	// taken: the stand-in waits Settled's cap, as before. Settled once the tree has stood SETTLE unchanged.
	constexpr double REPLACED = 0.1;
	constexpr auto   WATCH_AFTER = 5 * SETTLE;  // the tree is watched this long after its last change once the rebuild came
	constexpr auto   GEAR_QUIET = std::chrono::seconds(5);  // gear work of ours is taken in for this long (its pieces load in the background)
	// A rebuild not seen this long after it was asked is taken as one that will not come (four caps; the rig's loads took
	// 1-6.6 s): no longer waited for nor watched, so a stand-in rebuilt long before it goes is not held to the cap and said so.
	constexpr auto STALE = 4 * MAX_WAIT;
	// The most nodes the tree watch walks (RemotePlayers' WalkedTree). It once walked the crash journal's 160
	// (Drop3DJournal::NODES), and a plain stand-in's tree passed that on the rig. Its rebuild was then never seen to come, and a
	// stand-in buried after such a rebuild waits Settled's full cap, hidden. A stand-in has about 100 to 200 nodes, so this
	// leaves room for gear and mods. It sits on the main thread's stack, 8 bytes a node.
	constexpr std::size_t TREE_NODES = 512;

	// A tree's nodes in one number: any change of them changes it (as near as matters).
	constexpr std::uint64_t TreeSign(std::span<const std::uintptr_t> a_nodes)
	{
		std::uint64_t sign = 0xCBF29CE484222325ull ^ a_nodes.size();
		for (const auto node : a_nodes) {
			sign = (sign ^ node) * 0x100000001B3ull;
		}
		return sign;
	}

	// A stand-in's 3D as one frame walks it (Drop3D::Nodes): its nodes, its face node (0: none), whether the walk stopped at
	// its limit.
	struct Tree
	{
		std::span<const std::uintptr_t> nodes;
		std::uintptr_t                  face = 0;
		bool                            capped = false;
	};

	// Whether a_now replaced a_then (sorted): REPLACED of a_then's nodes gone and REPLACED of a_now's new.
	inline bool Replaced(const std::vector<std::uintptr_t>& a_then, std::span<const std::uintptr_t> a_now)
	{
		if (a_then.empty() || a_now.empty()) {
			return false;
		}
		std::vector<std::uintptr_t> now(a_now.begin(), a_now.end());
		std::ranges::sort(now);
		std::size_t common = 0;
		for (std::size_t i = 0, j = 0; i < a_then.size() && j < now.size();) {
			if (a_then[i] == now[j]) {
				++common;
				++i;
				++j;
			} else if (a_then[i] < now[j]) {
				++i;
			} else {
				++j;
			}
		}
		const auto gone = a_then.size() - common;
		const auto added = now.size() - common;
		return static_cast<double>(gone) >= REPLACED * static_cast<double>(a_then.size()) && static_cast<double>(added) >= REPLACED * static_cast<double>(now.size()) &&
		       gone > 0 && added > 0;
	}

	// Whether its face node is new: one now, not the one it had (none then, or another, that one gone from the tree).
	inline bool FaceNew(std::uintptr_t a_then, const Tree& a_now)
	{
		if (a_now.face == 0 || a_now.face == a_then) {
			return false;
		}
		return a_then == 0 || std::ranges::find(a_now.nodes, a_then) == a_now.nodes.end();
	}

	// Its root this frame (0: none). True when this is the frame a rebuild we asked for came in (its new root seen first).
	constexpr bool See(Root& a_root, std::uintptr_t a_now3D, Root::Clock::time_point a_now)
	{
		if (a_now3D == a_root.root) {
			return false;
		}
		a_root.root = a_now3D;
		a_root.since = a_now;
		a_root.had3D = a_root.had3D || a_now3D != 0;
		if (!a_root.rebuildAt || a_root.rebuildIn) {
			return false;
		}
		if (a_now3D == 0) {
			a_root.rootAtRebuild = 0;  // the old 3D went: whatever comes next is the rebuild's, even at the old address
			return false;
		}
		if (a_now3D != a_root.rootAtRebuild) {
			a_root.rebuildIn = true;
			return true;
		}
		return false;
	}

	// What the tree watch sets against: the tree as it is now.
	inline void TakeTree(Root& a_root, const Tree& a_tree)
	{
		a_root.treeAtRebuild.assign(a_tree.nodes.begin(), a_tree.nodes.end());
		std::ranges::sort(a_root.treeAtRebuild);
		a_root.faceAtRebuild = a_tree.face;
		a_root.treeCapped = a_root.treeCapped || a_tree.capped;
		a_root.tree = TreeSign(a_tree.nodes);
	}

	// We asked the engine to build its 3D again (a_now3D: the root it has as we ask; a_tree: its tree then).
	inline void AskedRebuild(Root& a_root, std::uintptr_t a_now3D, Root::Clock::time_point a_now, const Tree& a_tree = {})
	{
		See(a_root, a_now3D, a_now);
		a_root.rebuildAt = a_now;
		a_root.rootAtRebuild = a_now3D;
		a_root.rebuildIn = false;
		a_root.treeCapped = false;
		a_root.countOnly = false;
		TakeTree(a_root, a_tree);
	}

	// Gear work of ours on it (put on, taken off, a weapon drawn again): for GEAR_QUIET, what its tree becomes is taken into
	// what the tree watch sets against, not seen as the rebuild. A rebuild that comes meanwhile is missed: the cap waits for it.
	constexpr void GearChanged(Root& a_root, Root::Clock::time_point a_now)
	{
		a_root.gearAt = a_now;
	}

	// Whether its tree is to be watched this frame (SeeTree): a rebuild of ours on its way, or come and not yet WATCH_AFTER
	// unchanged.
	constexpr bool WatchTree(const Root& a_root, Root::Clock::time_point a_now)
	{
		if (!a_root.rebuildAt || a_root.root == 0) {
			return false;
		}
		return a_root.rebuildIn ? a_now - a_root.since < WATCH_AFTER : a_now - *a_root.rebuildAt < STALE;
	}

	enum class TreeSaw
	{
		kNothing,
		kRebuildIn,     // the rebuild we asked for came in under the same root (this frame)
		kChangedAgain,  // its tree changed after it had stood SETTLE since the rebuild came: a rebuild in stages (said, to measure)
	};

	// Its tree this frame (under the root See was given), while WatchTree. A change of the tree is a change of the 3D: SETTLE
	// starts again.
	inline TreeSaw SeeTree(Root& a_root, const Tree& a_tree, Root::Clock::time_point a_now)
	{
		const bool gear = a_root.gearAt && a_now - *a_root.gearAt < GEAR_QUIET;
		const auto sign = TreeSign(a_tree.nodes);
		if (sign != a_root.tree) {
			const bool again = a_root.rebuildIn && !gear && a_now - a_root.since >= SETTLE;
			a_root.tree = sign;
			a_root.since = a_now;
			if (again) {
				return TreeSaw::kChangedAgain;
			}
		}
		if (!a_root.rebuildAt || a_root.rebuildIn) {
			return TreeSaw::kNothing;
		}
		if (gear) {
			TakeTree(a_root, a_tree);
			return TreeSaw::kNothing;
		}
		if (a_root.treeCapped || a_tree.capped || !Replaced(a_root.treeAtRebuild, a_tree.nodes)) {
			return TreeSaw::kNothing;
		}
		if (!FaceNew(a_root.faceAtRebuild, a_tree)) {
			a_root.countOnly = true;
			return TreeSaw::kNothing;
		}
		a_root.rebuildIn = true;
		a_root.treeAtRebuild.clear();
		return TreeSaw::kRebuildIn;
	}

	// Whether a rebuild we asked for is still on its way: no new root or replaced tree since, and asked less than STALE ago.
	// Settled's cap, from the burial, bounds the wait on one and says so.
	constexpr bool RebuildPending(const Root& a_root, Root::Clock::time_point a_now)
	{
		return a_root.rebuildAt && !a_root.rebuildIn && a_now - *a_root.rebuildAt < STALE;
	}

	enum class Settle
	{
		kWait,     // not yet
		kSettled,  // the engine is done with its 3D
		kCapped,   // not done, but it has waited MAX_WAIT since it was buried: it goes all the same (said, and counted)
	};

	// Whether a stand-in placed at a_spawnedAt and buried at a_buriedAt may be disabled now: no rebuild of ours on its way, and
	// its 3D in and unchanged for SETTLE. One that never had a 3D goes MAX_WAIT after it was placed, as Safe says; a 3D that
	// went to nothing (the engine dropped it to load another) is waited for like a rebuild. The whole wait is capped at
	// MAX_WAIT from the burial, the only bound: a rebuild that never comes, or a 3D that keeps changing, does not keep it for ever.
	// A 3D gone with its cell (a_cellLetGo: no parent cell, or one the engine is letting go of or has let go of, as after a door,
	// a coc or a fast travel; StandInRange::LetGo) is not waited for: nothing loads into such a cell, and the wait would only end
	// at the cap and be said as one. Not while a rebuild of ours is on its way: nothing shows a detach cancels a queued load, and
	// a 3D gone to nothing during one is the new one still coming. A cell on its way in keeps the wait: its 3D may be queued.
	constexpr Settle Settled(const Root& a_root, bool a_cellLetGo, Root::Clock::time_point a_spawnedAt, Root::Clock::time_point a_buriedAt, Root::Clock::time_point a_now)
	{
		bool settled = false;
		if (RebuildPending(a_root, a_now)) {
			settled = false;
		} else if (a_root.root == 0) {
			settled = a_root.had3D ? a_cellLetGo : a_now - a_spawnedAt >= MAX_WAIT;
		} else {
			settled = a_now - a_root.since >= SETTLE;
		}
		if (settled) {
			return Settle::kSettled;
		}
		return a_now - a_buriedAt >= MAX_WAIT ? Settle::kCapped : Settle::kWait;
	}

	// A reference of ours goes in two steps: disabled, so the engine takes its 3D and collision out at its own safe
	// point, and marked for deletion only this long after. Both in one frame crashed a physics job still handling a
	// collision with the freed actor (CharacterCollisionHandler -> Actor::GetDesiredProcessLevel -> Get3D): in play,
	// and after a save, whose flush (RemotePlayers::DespawnAll) once did both at once.
	constexpr auto DELETE_AFTER_DISABLE = std::chrono::seconds(1);

	// Whether a reference disabled a_sinceDisabled ago (nothing: not disabled yet) may be marked for deletion now.
	constexpr bool MayDelete(std::optional<std::chrono::steady_clock::duration> a_sinceDisabled)
	{
		return a_sinceDisabled && *a_sinceDisabled >= DELETE_AFTER_DISABLE;
	}

	// A graveyard entry whose handle stopped resolving. The engine unloading its cell (a door, a coc, a fast travel) takes the
	// form with it: gone, nothing left to do. But a handle can fail with the form still there (SaveStrays::LostOnWayOut): one
	// never disabled would come back shown, its AI on, when its cell loads again. So the form under its id is looked at, and
	// taken for the one buried only when it is at the address it had then and ours: created ids are given out again (the
	// friend's next stand-in, a light of ours on the same base), and one of those is never touched.
	struct LostLook
	{
		bool formThere = false;    // a reference under its id
		bool sameAddress = false;  // ... at the address it had when it was buried
		bool ours = false;         // ... and one the session placed (SaveGuard::Placed)
		bool deleted = false;
		bool disabled = false;
		// ... and is a friend's current stand-in, light or frame copy: the next one placed may get the freed id at the freed
		// address, on the same base, and would pass for the one buried. Never so taken, whatever the order of the frame's work.
		bool current = false;
	};

	enum class Lost
	{
		kGone,     // no reference under its id: the engine took it, its 3D with it. Let go of
		kOther,    // another reference under its id now: left alone, and the entry let go of without touching its id's record
		kDeleted,  // the one buried, already marked for deletion: let go of
		kWait,     // the one buried, not yet safe to disable (a rebuild of ours on its way, its 3D settling) or delete: kept, by id
		kDisable,  // the one buried, safe to disable now: disabled (the settle, as in the graveyard), kept, by id
		kDelete,   // the one buried, disabled DELETE_AFTER_DISABLE ago: marked for deletion, let go of
	};

	// What becomes of it this frame. a_safeToDisable: what the graveyard asks of any entry (Settled, a conversation, a wearer);
	// a_sinceDisabled: since we disabled it, or first saw it disabled (none: neither).
	constexpr Lost WhenLost(const LostLook& a_look, bool a_safeToDisable, std::optional<std::chrono::steady_clock::duration> a_sinceDisabled)
	{
		if (!a_look.formThere) {
			return Lost::kGone;
		}
		if (!a_look.sameAddress || !a_look.ours || a_look.current) {
			return Lost::kOther;
		}
		if (a_look.deleted) {
			return Lost::kDeleted;
		}
		if (a_look.disabled) {
			return MayDelete(a_sinceDisabled) ? Lost::kDelete : Lost::kWait;
		}
		return a_safeToDisable ? Lost::kDisable : Lost::kWait;
	}

	// What a save finds of a reference of ours marked for deletion at an earlier save, to be said once. The engine frees
	// one only when its cell unloads or a load lets go of it: until then its handle still resolves (kHeld), which is no
	// fault of ours, and the list of ours drops it only once the handle fails (kGone).
	enum class Outcome
	{
		kGone,       // the handle no longer resolves: the engine let go of it
		kNotMarked,  // it resolves and is not marked deleted: the mark did not take
		kHeld,       // marked and held by the engine, first found so
		kQuiet,      // as at an earlier save, already said
	};

	constexpr Outcome OutcomeOf(bool a_resolves, bool a_deleted, bool a_told)
	{
		if (!a_resolves) {
			return Outcome::kGone;
		}
		if (a_told) {
			return Outcome::kQuiet;
		}
		return a_deleted ? Outcome::kHeld : Outcome::kNotMarked;
	}

	// A stand-in in the player's conversation (the one speaking to them, or in the scene they are in)
	// is kept until the conversation ends: with its speaker deleted the engine never ends it (see
	// StrandedDialogue). Not for ever, though: a stand-in may not outlive its player for long.
	constexpr auto MAX_HOLD = std::chrono::seconds(60);

	constexpr bool Held(bool a_inConversation, std::chrono::steady_clock::duration a_sinceBuried)
	{
		return a_inConversation && a_sinceBuried < MAX_HOLD;
	}
}
