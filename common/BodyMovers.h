#pragma once

#include "ObjectMovers.h"
#include "Protocol.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <unordered_set>

// Who moves a corpse right now, and where each lies (kReportBodyHold, kReportBodyRest): the server's book, game-free and
// tested (tests/BodyMovesTests.cpp). The loose objects' rules (common/ObjectMovers.h), not a copy of them: the first grab
// wins, a refused grab is told who holds it, after a let-go the body's rest is the mover's while it falls and settles.
// Beside those, a body's rest after its death (BodyRestKind::kDeath): its reporter's alone, once, within
// Protocol::CORPSE_REST_WINDOW of the death, and never once a hand moved it (JudgeDeathRest). A body's place lasts as
// long as its death: the server forgets it where the session forgets the death (a cell reset, a revive) and when a
// spawn's id is granted to a new spawn.
namespace BodyMovers
{
	using Clock = ObjectMovers::Clock;
	using Book = ObjectMovers::BasicBook<Protocol::BodyHold, Protocol::BodyRest>;

	// Bodies whose pose the session keeps: one for each of a big fight's dead and more. The session's deaths have their own
	// share per player, and a body's place needs its death, so no share of its own.
	inline constexpr std::size_t MAX_PLACES = 1024;

	// Where each body lies as its last mover (or its death's reporter) said, while its death lasts. A let-go is not kept:
	// its rest follows. Moved longest ago first; past MAX_PLACES that one is forgotten.
	class Places : public ObjectMovers::BasicPlaces<Protocol::BodyRest>
	{
	public:
		explicit Places(std::size_t a_max = MAX_PLACES) :
			BasicPlaces(a_max)
		{}

		// A hand (or a knock) moved it since its death: its kept place is a kRest.
		[[nodiscard]] bool MovedByHand(std::uint32_t a_ref) const
		{
			const auto* place = Find(a_ref);
			return place && place->kind == Protocol::BodyRestKind::kRest;
		}
	};

	// Rests a player may report: a grenade into a pile of bodies, then a few a second.
	inline constexpr double REST_BURST = 24.0;
	inline constexpr double RESTS_PER_SECOND = 6.0;

	enum class DeathRest : std::uint8_t
	{
		kTake,         // relay it, keep it
		kNotReporter,  // another player's game reported the death (or the session never heard it this run)
		kLate,         // past CORPSE_REST_WINDOW, or said once already
		kMoved,        // a hand moved the body since: its rest is the mover's
	};

	// a_reporter: the sender reported the death this run, a_inWindow: within CORPSE_REST_WINDOW of it and not said yet,
	// a_moved: a player holds or moves it now, or a hand moved it since the death.
	[[nodiscard]] constexpr DeathRest JudgeDeathRest(bool a_reporter, bool a_inWindow, bool a_moved)
	{
		if (!a_reporter) {
			return DeathRest::kNotReporter;
		}
		if (!a_inWindow) {
			return DeathRest::kLate;
		}
		return a_moved ? DeathRest::kMoved : DeathRest::kTake;
	}

	[[nodiscard]] constexpr const char* Name(DeathRest a_verdict)
	{
		switch (a_verdict) {
		case DeathRest::kTake:
			return "taken";
		case DeathRest::kNotReporter:
			return "not the death's reporter";
		case DeathRest::kLate:
			return "too late";
		case DeathRest::kMoved:
			return "moved by hand since";
		}
		return "?";
	}

	// The spawns that died this run, whose corpses a body message may name: a spawn's death is not kept with the session's
	// dead (its id may name another spawn later), so the server keeps these apart. The newest MAX; one whose id is granted
	// to a new spawn is forgotten (and so is its body's place: the receivers' links follow the new spawn).
	class DeadSpawns
	{
	public:
		static constexpr std::size_t MAX = 2048;

		void Died(std::uint32_t a_id)
		{
			if (!Protocol::IsSpawnRef(a_id) || !ids.insert(a_id).second) {
				return;
			}
			order.push_back(a_id);
			while (order.size() > MAX) {
				ids.erase(order.front());
				order.pop_front();
			}
		}

		void Forget(std::uint32_t a_id)
		{
			if (ids.erase(a_id) != 0) {
				std::erase(order, a_id);
			}
		}

		[[nodiscard]] bool Contains(std::uint32_t a_id) const { return ids.contains(a_id); }
		[[nodiscard]] std::size_t Size() const { return ids.size(); }

		void Clear()
		{
			ids.clear();
			order.clear();
		}

	private:
		std::unordered_set<std::uint32_t> ids;
		std::deque<std::uint32_t>         order;  // oldest first
	};
}
