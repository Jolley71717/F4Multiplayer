#pragma once

#include "Protocol.h"
#include "game/StandInSeat.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>

// An NPC in furniture, shown in the other games: a settler on a chair, a bench or in a bed. The game that runs the NPC says
// which furniture it is in, on a change only (Protocol::NpcSeat), and every other game puts its copy in the same one.
// Without it a copy followed its owner's position up onto the chair and stood there. The rules are a friend's stand-in's
// (StandInSeat.h: what a seat is, which furniture here it is, the ways in and their timing), and what is different for an NPC
// is here. Kept free of the game so it can be tested; the engine's half reads the facts and moves the copy.
namespace NpcSeatRules
{
	using Duration = StandInSeat::Duration;
	using Clock = std::chrono::steady_clock;
	using Act = StandInSeat::Act;

	// NPCs whose seat is remembered at once, as many as the server keeps (common/NpcSeats.h).
	inline constexpr std::size_t MAX_SEATS = 1024;

	// ---- the game that runs the NPC ----------------------------------------------------------------------------

	// An NPC our game runs, as it is now.
	struct Run
	{
		StandInSeat::Own own;             // as for our own player: its sit state, and the furniture the engine names
		bool             rests = false;   // furniture an NPC rests in: its base has StandInSeat::RELAXATION_CLASS, or is a bed (none of the game's beds has that class)
		bool             ambush = false;  // furniture a creature lies in wait in (AmbushShare's own)
		bool             dead = false;
	};

	// The seat to tell of it, or none. Only furniture it rests in: a chair, a couch, a stool, a bed. No copy was ever seen to get
	// into work furniture.
	inline std::optional<Protocol::Seat> Tell(const Run& a_run)
	{
		if (a_run.dead || a_run.ambush || !a_run.rests || StandInSeat::NeverSeats(a_run.own.base)) {
			return std::nullopt;
		}
		return StandInSeat::Tell(a_run.own);
	}

	// What our game told of the NPCs it runs, so only a change is sent.
	class Teller
	{
	public:
		// What to send of an NPC we run, whose seat is a_seat now (Tell); none: nothing new.
		std::optional<Protocol::NpcSeat> Look(std::uint32_t a_refId, const std::optional<Protocol::Seat>& a_seat)
		{
			const auto it = told.find(a_refId);
			if (it == told.end()) {
				if (!a_seat || told.size() >= MAX_SEATS) {
					return std::nullopt;
				}
				told.emplace(a_refId, *a_seat);
			} else if (!a_seat) {
				told.erase(it);
			} else if (it->second == *a_seat) {
				return std::nullopt;
			} else {
				it->second = *a_seat;
			}
			return Protocol::NpcSeat{ 0, a_refId, a_seat };
		}

		// We don't run it any more, or it died: the server dropped its seat with that, so nothing is sent.
		void Forget(std::uint32_t a_refId) { told.erase(a_refId); }

		// A welcome, or every NPC given back at once: the server has none of it, so everything is told anew. Not for an NPC that is only unloaded here: the server
		// keeps its seat, so what was told of it stands.
		void Clear() { told.clear(); }

	private:
		std::unordered_map<std::uint32_t, Protocol::Seat> told;
	};

	// ---- the other games ---------------------------------------------------------------------------------------

	// A copy of an NPC another game runs, as it is now.
	struct Copy
	{
		bool found = false;     // the furniture its owner's game names is here (StandInSeat::Pick)
		bool near = false;      // its owner's spot is within StandInSeat::NEAR of it (of where they said it stands while none is found)
		bool ready = true;      // it has had its 3D and its AI process StandInSeat::READY_AFTER
		bool inArmor = false;   // in power armor
		bool inTarget = false;  // in that furniture
		bool inOther = false;   // in other furniture (not a seat on an actor)
		bool inAmbush = false;  // ... which is ambush furniture: AmbushShare's own
		bool moves = false;     // its owner's copy walks or runs now, by its states
		bool busy = false;      // in a scene or a talk in this game
		bool down = false;      // dead or bleeding out
	};

	// The seats other games told of, and how far each copy is on its way into its own.
	class Copies
	{
	public:
		// The server's word (Protocol::kNpcSeat).
		void On(const Protocol::NpcSeat& a_msg)
		{
			const auto it = seats.find(a_msg.refId);
			if (!a_msg.seat) {
				if (it != seats.end()) {
					Drop(it);
				}
				return;
			}
			if (it != seats.end()) {
				if (it->second.seat != a_msg.seat) {
					// Another seat, or in one again before it was up here: the ways in start over.
					const bool put = it->second.put;
					it->second = Kept{ .seat = a_msg.seat, .put = put };
				}
				return;
			}
			if (seats.size() < MAX_SEATS) {
				seats.emplace(a_msg.refId, Kept{ .seat = a_msg.seat });
			}
		}

		// Another game runs it now, or none does (kActorOwners): its seat was the old owner's word. The server says nothing
		// more of it. A copy we put in a seat gets up at the next Step, unless the new owner's word comes first. That word comes
		// after the change, at their next look, so a Step right away stands up a copy that is to stay: the caller gives the word a
		// moment before it steps the copy again (the game's half: up to 1 s).
		void AnothersNow(std::uint32_t a_refId)
		{
			if (const auto it = seats.find(a_refId); it != seats.end()) {
				Drop(it);
			}
		}

		// Our game runs it now (kActorOwners). It isn't stood up: its own AI has it from here on, and gets it up if its package
		// wants that.
		void OursNow(std::uint32_t a_refId) { seats.erase(a_refId); }

		// It died or is gone for good: nothing here is left to stand up. Not as it is unloaded here: the server doesn't tell its
		// seat again, and its copy belongs in it as it loads.
		void Forget(std::uint32_t a_refId) { seats.erase(a_refId); }

		// A welcome (the server tells every seat after it), or the link gone. Not a load: the server tells none again for it.
		void Clear() { seats.clear(); }

		// The seat a copy belongs in, for StandInSeat::Pick; none: it is in none.
		[[nodiscard]] std::optional<Protocol::Seat> SeatOf(std::uint32_t a_refId) const
		{
			const auto it = seats.find(a_refId);
			return it != seats.end() ? it->second.seat : std::nullopt;
		}

		// The way the try Step just asked for takes: the snap, else activation.
		[[nodiscard]] bool Snap(std::uint32_t a_refId) const
		{
			const auto it = seats.find(a_refId);
			return it == seats.end() || StandInSeat::SnapNext((std::max)(it->second.tries, 1) - 1);
		}

		// One step of a copy, each update. kEnter counts as a try of the next way in, kStand as done.
		Act Step(std::uint32_t a_refId, const Copy& a_copy, Clock::time_point a_now)
		{
			const auto it = seats.find(a_refId);
			if (it == seats.end()) {
				return Act::kFollow;  // whatever it is in is not our doing
			}
			auto& kept = it->second;
			// In a scene or a talk here it is this game's business where it sits, dead or down it lies, and one that lies in
			// wait gets out by its own way (AmbushShare).
			if (a_copy.down || a_copy.busy || a_copy.inAmbush) {
				return Act::kFollow;
			}
			if (!kept.seat) {
				const bool up = kept.put && (a_copy.inTarget || a_copy.inOther);
				seats.erase(it);
				return up ? Act::kStand : Act::kFollow;
			}
			if (a_copy.moves) {
				// Its owner's copy walks: on its way to the seat still, or out of it with the word of that to come.
				if (kept.put && (a_copy.inTarget || a_copy.inOther)) {
					kept.put = false;
					return Act::kStand;
				}
				return Act::kFollow;
			}
			const StandInSeat::Facts facts{
				.wanted = true,
				.refused = StandInSeat::NeverSeats(kept.seat->base),
				.found = a_copy.found,
				.near = a_copy.near,
				.ready = a_copy.ready,
				.inArmor = a_copy.inArmor,
				.inTarget = a_copy.inTarget,
				.inOther = a_copy.inOther,
				.tries = kept.tries,
				.sinceTried = a_now - kept.triedAt,
			};
			const auto act = StandInSeat::Choose(facts);
			if (act == Act::kEnter) {
				++kept.tries;
				kept.triedAt = a_now;
				kept.put = true;
			} else if (act == Act::kStand) {
				kept.put = false;
			} else if (a_copy.inTarget) {
				kept.put = true;  // in it already (its own game had it there): ours to get up with its owner's
			}
			return act;
		}

		[[nodiscard]] std::size_t Size() const { return seats.size(); }

	private:
		struct Kept
		{
			std::optional<Protocol::Seat> seat;  // none: its owner's got up, and our copy has yet to
			int                           tries = 0;
			Clock::time_point             triedAt{};
			bool                          put = false;  // we put it in a seat, or on its way into one
		};
		using Map = std::unordered_map<std::uint32_t, Kept>;

		void Drop(Map::iterator a_it)
		{
			if (a_it->second.put) {
				a_it->second.seat.reset();
			} else {
				seats.erase(a_it);
			}
		}

		Map seats;
	};
}
