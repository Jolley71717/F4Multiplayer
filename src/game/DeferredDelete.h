#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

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
		bool                             rebuildIn = false;  // a new root came since that rebuild was asked
		bool                             had3D = false;      // it has had a 3D: none now is one dropped, not one still to come
	};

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

	// We asked the engine to build its 3D again (a_now3D: the root it has as we ask).
	constexpr void AskedRebuild(Root& a_root, std::uintptr_t a_now3D, Root::Clock::time_point a_now)
	{
		See(a_root, a_now3D, a_now);
		a_root.rebuildAt = a_now;
		a_root.rootAtRebuild = a_now3D;
		a_root.rebuildIn = false;
	}

	// Whether a rebuild we asked for is still on its way: no new root since. Not bounded here (once, MAX_WAIT after it was
	// asked, and a stand-in buried then went at once, unsaid): Settled's cap, from the burial, bounds the wait and says so.
	constexpr bool RebuildPending(const Root& a_root, [[maybe_unused]] Root::Clock::time_point a_now)
	{
		return a_root.rebuildAt && !a_root.rebuildIn;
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
