#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Protocol.h"

// A friend in furniture: a chair, a couch, a bench, a stool, a bed or a sleeping bag. Not a terminal, a workbench or a
// station: a stand-in snapped into a terminal that our own player then used crashed the game after our next cell change
// (the engine ran the stand-in's furniture package once it had no AI process), so a friend there is followed, standing.
// Their status names the furniture (Protocol::Seat), and their stand-in is put in the same one here (RemotePlayers'
// UpdateSeat, Puppets::Enter). Without it the stand-in followed their position into the furniture and stood on the couch
// they sat on. Nor work furniture (a water pump, a vault door's console: FurnitureClassWork and no
// FurnitureClassRelaxation): the engine took no stand-in into either. Both ways in were asked 6 times over and nothing
// happened (sit state 0 each time; rig, 2026-11-14), and every base that ever took a stand-in is relaxation furniture.
// A friend at work furniture is followed, standing where they stand, with no try made and nothing warned of. Power
// armor frames are furniture too, but never this: their own path (ArmorFrames.h) switches the stand-in in. Kept free of
// the game so it can be tested.
namespace StandInSeat
{
	using Clock = std::chrono::steady_clock;
	using Duration = Clock::duration;

	// The engine's sit and sleep states (RE::SIT_SLEEP_STATE in 1.11.240).
	enum class SitState : std::int32_t
	{
		kNormal = 0,
		kWantToSit = 1,
		kWaitingForSitAnim = 2,
		kIsSitting = 3,
		kWantToStand = 4,
		kWantToSleep = 5,
		kWaitingForSleepAnim = 6,
		kIsSleeping = 7,
		kWantToWake = 8,
	};

	// In furniture, or on the way into it. Getting up (kWantToStand, kWantToWake) is out of it already: the stand-in gets up
	// as they start to, not once they are done.
	constexpr bool InFurniture(std::int32_t a_state)
	{
		using enum SitState;
		switch (static_cast<SitState>(a_state)) {
		case kWantToSit:
		case kWaitingForSitAnim:
		case kIsSitting:
		case kWantToSleep:
		case kWaitingForSleepAnim:
		case kIsSleeping:
			return true;
		default:
			return false;
		}
	}

	// The classes a furniture's base carries, by its keywords' editor ids.
	constexpr std::string_view WORK_CLASS = "FurnitureClassWork";
	constexpr std::string_view RELAXATION_CLASS = "FurnitureClassRelaxation";
	// Work furniture and nothing a stand-in was ever seen to get into: one that is relaxation furniture as well is tried.
	constexpr bool WorkOnly(bool a_work, bool a_relaxation) { return a_work && !a_relaxation; }

	// Furniture no stand-in is ever put in, by its base (Fallout4.esm's, the same form ID in every game): the memory
	// lounger (0016BD68, the Memory Den's, Kellogg's memory's and Irma's). A memory's lounger is the way into it, and a
	// player's own press on it runs the memory's way in whoever is in it: Dangerous Minds' alias PlayerMemoryLounger sets
	// MQ202 160 on a press even with the lounger's activation blocked (155), and 160's fragment takes the controls and
	// then seats the player itself. With a friend's stand-in in that lounger the seat fails, MQ202PlayerScript.OnSit
	// never sets 170, and the player is left with no controls (MemoryLounger.h gets them out). The friend in it is
	// on the way into a memory that is theirs alone: their stand-in is held where it stood as they sat down, and one in
	// it is stood up at once. RemotePlayers' UpdateSeat refuses it whatever a friend's game tells.
	constexpr std::array<std::uint32_t, 1> NEVER_SEATS{ 0x0016BD68 };
	constexpr bool                         NeverSeats(std::uint32_t a_base) { return std::ranges::find(NEVER_SEATS, a_base) != NEVER_SEATS.end(); }

	// Our own player, as Party::SampleStatus reads it.
	struct Own
	{
		std::int32_t  sitState = 0;        // DoGetSitSleepState
		bool          powerArmor = false;  // in power armor: the frame's path tells that
		bool          found = false;       // the engine names furniture our player occupies
		bool          actor = false;       // that is an actor (a vertibird's seat): nothing a stand-in can sit in here
		bool          furniture = false;   // its base is furniture (FURN; a terminal, TERM, is furniture too)
		bool          frame = false;       // a power armor frame
		bool          station = false;     // a power armor station (its workbench type): used in power armor, the frames' business
		bool          workplace = false;   // a terminal, or a workbench or crafting station (any workbench type): not a seat
		bool          work = false;       // work furniture (WorkOnly of its base's classes): no stand-in was ever seen to get into it
		std::uint32_t ref = 0;
		std::uint32_t base = 0;
		float         x = 0, y = 0, z = 0;  // where the furniture stands
	};

	// The seat our status tells, or none.
	inline std::optional<Protocol::Seat> Tell(const Own& a_own)
	{
		if (!InFurniture(a_own.sitState) || a_own.powerArmor || !a_own.found || a_own.actor || !a_own.furniture || a_own.frame || a_own.station || a_own.workplace || a_own.work) {
			return std::nullopt;
		}
		// Furniture made in our game (built in a settlement) is another reference, or none, elsewhere: it goes by base and place.
		Protocol::Seat seat{ .ref = Protocol::IsShareableRef(a_own.ref) ? a_own.ref : 0, .base = a_own.base, .x = std::round(a_own.x), .y = std::round(a_own.y), .z = std::round(a_own.z) };
		return seat.Valid() ? std::optional{ seat } : std::nullopt;
	}

	// Furniture made in their game is found here by its base within this of where they said it stands: a settlement's
	// furniture is copied to the very spot (WorkshopSync), and the place is sent to the unit.
	constexpr float MATCH_RADIUS = 32.0f;

	// A reference in the hearer's world that may be the seat.
	struct Candidate
	{
		std::uint32_t id = 0;
		std::uint32_t base = 0;
		float         x = 0, y = 0, z = 0;
		bool          usable = false;  // furniture, enabled, its 3D in, in the stand-in's cell or worldspace
	};

	// Which candidate is the seat: the reference they named when every game has it (and it is still of that base), else the
	// nearest of that base within MATCH_RADIUS of where they said it stands.
	inline std::optional<std::uint32_t> Pick(const Protocol::Seat& a_seat, std::span<const Candidate> a_candidates)
	{
		if (a_seat.ref != 0) {
			for (const auto& candidate : a_candidates) {
				if (candidate.id == a_seat.ref && candidate.base == a_seat.base && candidate.usable) {
					return candidate.id;
				}
			}
		}
		std::optional<std::uint32_t> best;
		float                        bestDistance = MATCH_RADIUS;
		for (const auto& candidate : a_candidates) {
			if (candidate.base != a_seat.base || !candidate.usable) {
				continue;
			}
			const float distance = std::hypot(candidate.x - a_seat.x, candidate.y - a_seat.y, candidate.z - a_seat.z);
			if (distance <= bestDistance) {
				best = candidate.id;
				bestDistance = distance;
			}
		}
		return best;
	}

	// The friend's spot (where their states put the stand-in) is within this of the furniture, or the status and the states
	// disagree (a status from before a door or a teleport): the stand-in follows the states then. A long couch's or a
	// bed's far end is some way off its reference.
	constexpr float NEAR = 256.0f;
	// How long one way into the furniture is given to take (Puppets::Enter; the engine's own, run a frame or more later)
	// before the next is tried.
	constexpr auto ENTRY_WAIT = std::chrono::seconds(2);
	// A stand-in is sent in only once it has had its 3D and its AI process this long. A stand-in made while its friend
	// already sat (they sat as it came into view, after a load or a join) was sent in the frame it was spawned, before it
	// had any 3D, and both ways were spent before its head was built 2.4 s later (rig, 2026-11-04): it never got in. In
	// a 5-player game's logs a quarter of the misses were such fresh stand-ins.
	constexpr auto READY_AFTER = std::chrono::seconds(1);
	// The ways in go in rounds (the snap, then activation); a round that did not take is followed by another after this
	// wait, so a stand-in whose way in failed for a moment (the furniture just loaded, the stand-in still settling, or out
	// of it again a moment after it got in) sits down when it can.
	constexpr auto ROUND_WAIT = std::chrono::seconds(5);
	constexpr int  WAYS = 2;
	constexpr int  ROUNDS = 3;
	// Ways tried before the stand-in is left standing beside the furniture (Puppets::Entry: the snap, then activation).
	constexpr int MAX_TRIES = WAYS * ROUNDS;

	// The way the next try takes, counted from 0: the snap first in each round, activation second.
	constexpr bool SnapNext(int a_tries) { return a_tries % WAYS == 0; }

	// How long after a try the next one waits: ENTRY_WAIT within a round, ROUND_WAIT before the next.
	constexpr Duration WaitAfter(int a_tries)
	{
		return a_tries % WAYS == 0 ? Duration{ ROUND_WAIT } : Duration{ ENTRY_WAIT };
	}

	// Furniture that travels with its player: a mod's car, bike or boat is furniture the mod moves with the player sitting in
	// it. The place told moves with them then, so their spot is always near it, and a stand-in held beside furniture that
	// isn't here stood where they got in for the whole drive. So a seat whose told place went TRAVEL from where it was first
	// told, across the ground, has travelled, until they use other furniture or none. By what it does, never by whose
	// furniture it is, so it holds for any mod's. Across the ground: a chair on an elevator goes up and down, and is a
	// seat all the way.
	constexpr float TRAVEL = 64.0f;
	// The place told has not changed for this long: it stands.
	constexpr auto REST = std::chrono::seconds(2);

	class Travel
	{
	public:
		// The seat their status names now, or none.
		void Hear(const std::optional<Protocol::Seat>& a_seat, Clock::time_point a_now)
		{
			if (!a_seat || !last || a_seat->ref != last->ref || a_seat->base != last->base) {
				first = a_seat;
				travelled = false;
				movedAt = a_now;
			} else if (*a_seat != *last) {
				movedAt = a_now;
				travelled = travelled || std::hypot(a_seat->x - first->x, a_seat->y - first->y) >= TRAVEL;
			}
			last = a_seat;
		}

		[[nodiscard]] bool Travelled() const { return travelled; }
		[[nodiscard]] bool Resting(Clock::time_point a_now) const { return a_now - movedAt >= REST; }

	private:
		std::optional<Protocol::Seat> first;  // as it was first told
		std::optional<Protocol::Seat> last;
		Clock::time_point             movedAt{};
		bool                          travelled = false;
	};

	struct Facts
	{
		bool     wanted = false;    // their status names a seat
		bool     refused = false;   // ... one no stand-in is put in (NeverSeats): it is not looked for
		bool     found = false;     // ... and it is here (Pick)
		bool     near = false;      // their spot is within NEAR of it (of where they said it stands while none is found)
		bool     travelled = false;  // it travelled with them (Travel)
		bool     resting = true;     // ... and stands now
		bool     ready = true;      // the stand-in has had its 3D and its AI process READY_AFTER: it can be sent in
		bool     inArmor = false;   // the stand-in is in power armor: the frames' own
		bool     vehicle = false;   // that seat is the mod's vehicle of theirs shown here (VehicleModels), which has the stand-in
		bool     inTarget = false;  // the stand-in is in that furniture
		bool     inOther = false;   // the stand-in is in other furniture (not a seat on an actor)
		int      tries = 0;         // ways into it tried for this seat on this stand-in
		Duration sinceTried{};      // since the last
	};

	// Every way in was tried, and the last had its time: the stand-in is left beside the furniture.
	constexpr bool Spent(const Facts& a_facts)
	{
		return a_facts.tries >= MAX_TRIES && a_facts.sinceTried >= ENTRY_WAIT;
	}

	// Whether the last try's progress is logged now (RemotePlayers::UpdateSeat): it had its ENTRY_WAIT, the stand-in is not
	// in the furniture, and it was not logged yet (a_loggedTry: the last try logged, 0 none). Read before the next try is
	// sent (that waits ENTRY_WAIT at least), so each try is logged once, the last one too. Where the engine's entry stopped
	// says why work furniture (a water pump, a vault console) never took a stand-in.
	constexpr bool ProgressDue(const Facts& a_facts, int a_loggedTry)
	{
		return a_facts.found && a_facts.tries > a_loggedTry && a_facts.sinceTried >= ENTRY_WAIT && !a_facts.inTarget;
	}

	// What a sit state says of a try that did not get the stand-in in, for the log.
	constexpr const char* EntryStopped(std::int32_t a_state)
	{
		using enum SitState;
		switch (static_cast<SitState>(a_state)) {
		case kNormal:
			return "nothing happened";
		case kWantToSit:
		case kWantToSleep:
			return "wanted in but stuck";
		case kWaitingForSitAnim:
		case kWaitingForSleepAnim:
			return "its entry animation never played";
		case kIsSitting:
		case kIsSleeping:
			return "in furniture, not that one";
		default:
			return "getting up";
		}
	}

	enum class Act
	{
		kFollow,  // it follows their states as ever
		kEnter,   // the next way into the furniture is tried (and it is held meanwhile)
		kHold,    // neither placed nor driven by their states: in the furniture, on its way in, or left beside it
		kStand,   // taken out of the furniture at once, standing; it follows their states again
	};

	// One step each update. Held beside it (kHold without being in it) is where it stood as they sat down: while it is not
	// ready yet, between tries, once the ways in are spent, or while no such furniture is found here, rather than
	// following them up onto the couch. One that got in and is out of it again while they still sit goes on with the tries
	// left.
	constexpr Act Choose(const Facts& a_facts)
	{
		if (a_facts.inArmor) {
			return Act::kFollow;
		}
		if (!a_facts.wanted) {
			return a_facts.inTarget || a_facts.inOther ? Act::kStand : Act::kFollow;
		}
		if (a_facts.vehicle) {
			// Not looked for as furniture, moving or not: held for it, the stand-in stood until the car first moved.
			return a_facts.inTarget || a_facts.inOther ? Act::kStand : Act::kFollow;
		}
		if (a_facts.refused) {
			// Never in it: out of any furniture (that one too, if it got in somehow), else held where it stood beside it.
			if (a_facts.inTarget || a_facts.inOther) {
				return Act::kStand;
			}
			return a_facts.near ? Act::kHold : Act::kFollow;
		}
		if (a_facts.travelled) {
			// Ours of it goes along (a ship that sails in every game) or it was left behind.
			if (a_facts.inTarget) {
				return a_facts.near ? Act::kHold : Act::kStand;
			}
			// Not here, elsewhere, or on its way: they are followed. It may be sent into ours once that stands with them.
			if (!a_facts.inOther && (!a_facts.found || !a_facts.near || !a_facts.resting)) {
				return Act::kFollow;
			}
		}
		if (a_facts.inTarget) {
			return Act::kHold;
		}
		if (a_facts.inOther) {
			return Act::kStand;  // out of that first; into theirs on a later step
		}
		if (!a_facts.near) {
			return Act::kFollow;
		}
		if (!a_facts.found || !a_facts.ready) {
			return Act::kHold;
		}
		if (a_facts.tries == 0 || (a_facts.tries < MAX_TRIES && a_facts.sinceTried >= WaitAfter(a_facts.tries))) {
			return Act::kEnter;
		}
		return Act::kHold;
	}
}
