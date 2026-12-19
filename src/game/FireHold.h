#pragma once

#include "game/AttackKind.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>

// The hold on a puppet's own gunfire (a friend's stand-in, or our copy of an NPC another game runs): a shot replayed on it
// whose own fire is to be kept from the engine (AttackKind::ShotReplay's kHeld, or the direct launch's `always`) arms the
// hold before the graph is told, and the "WeaponFire" its firing animation sends, a moment or seconds later, is not passed
// on to the engine (WeaponFire's hook on actor animation events). A replay that lets its fire go (launched inert, or the
// engine's own: a missile with the inert launch in, a trail, a flamer's stream) forgets the hold first, so its fire leaves
// the gun. The bookkeeping, free of the game so it can be tested; WeaponFire.cpp keeps one under its own lock.
//
// The hold has no time limit: it stands until the actor's next replay decides otherwise, or the actor stops being a
// puppet. It used to be a 1.5 s window from the last replay, and a fire that came later (a lone shot of a gun with a
// wind-up: the Gatling laser's spin, the Gauss rifle's charge; the last of a burst) escaped it: a stand-in's hitscan round
// then left as the engine's own bullet, and without the inert launch a copy's missile went off in both games
// (specs/tla/README.md, WeaponFire finding 2). A puppet never fires on its own (PuppetCombat: no combat AI), so every fire
// of one is a replayed attack's, and the hold can only keep what a replay would have kept (and, for a moment in power
// armor, its AI's, which are better kept too). What ends a hold, so that no actor's own legitimate shot is ever kept:
//   - the actor's next replay, deciding its fire is let go (Forget);
//   - the actor stops being a puppet: a friend's stand-in deleted (the friend left, or it is made again), our copy of an
//     NPC no longer mirrored (its owner's game let go of it, or ours runs it now): Forget, from WeaponFire::EndReplays;
//   - a load, whose actors are others (Clear);
//   - its fire coming while our game runs the actor (a_runsHere: an NPC of ours or our companion, the ownership changed
//     before the mirror was let go of): never held, and the hold is forgotten.
// A gun change ends nothing: it plays no attack of its own, and the next fire is the next replay's, which decides again.
namespace FireHold
{
	using Clock = std::chrono::steady_clock;

	// Actors armed at once (a guard: one per puppet, taken off as each stops being one). With every slot taken, the one
	// armed longest ago gives its place.
	inline constexpr std::size_t MAX_ARMED = 64;

	// A held fire this long after its replay, or longer, would have escaped the window of before: counted (firesHeldLate=).
	inline constexpr std::chrono::milliseconds LATE{ 1500 };

	class Book
	{
	public:
		// A shot replayed on the actor now keeps its own fire from the engine. Whether another actor's hold was let go of for
		// want of room.
		bool Arm(std::uint32_t a_id, Clock::time_point a_now)
		{
			bool evicted = false;
			if (armed.size() >= MAX_ARMED && !armed.contains(a_id)) {
				const auto oldest = std::ranges::min_element(armed, {}, [](const auto& a_entry) { return a_entry.second; });
				armed.erase(oldest);
				evicted = true;
			}
			armed.insert_or_assign(a_id, a_now);
			return evicted;
		}

		// A replay that lets its fire go, or the actor is no longer a puppet: nothing of it is held.
		void Forget(std::uint32_t a_id) { armed.erase(a_id); }

		void Clear() { armed.clear(); }

		// The actor's graph sent a_event (a throw's release, a_throw, is ThrowReplays' to hold): when it is a gunshot of an
		// armed actor whose AI our game does not run (a_runsHere), it is held, and how long after the replay that armed the
		// hold it came (never negative). A fire of an actor our game runs is never held, and forgets its hold.
		std::optional<Clock::duration> Holds(std::uint32_t a_id, AttackKind::Event a_event, bool a_throw, bool a_runsHere, Clock::time_point a_now)
		{
			const auto it = armed.find(a_id);
			if (it == armed.end() || !AttackKind::HoldsOwnFire(a_event, a_throw)) {
				return std::nullopt;
			}
			if (a_runsHere) {
				armed.erase(it);
				return std::nullopt;
			}
			return std::max(a_now - it->second, Clock::duration::zero());
		}

		[[nodiscard]] bool        Armed(std::uint32_t a_id) const { return armed.contains(a_id); }
		[[nodiscard]] std::size_t Size() const { return armed.size(); }

	private:
		std::unordered_map<std::uint32_t, Clock::time_point> armed;  // actor -> when the replay that armed its hold came
	};
}
