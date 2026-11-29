#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "game/StandInRide.h"
#include "game/StandInSeat.h"

// A friend riding an actor (StandInRide.h: a vertibird, or any other actor the engine seats a player on) is shown seated in
// it: their stand-in is put in a seat of OUR copy of that actor through the engine's own furniture path, so the engine
// plays the passenger pose (the bird's own furniture graph, Furniture\Vertibird\..., which it swaps in only for an actor
// in that bird's seat). Without this the stand-in rode standing at their spot with its legs still (StandInRide's ride).
//
// The way in is the game's own way for passengers: Papyrus Actor.SnapIntoInteraction on the bird, as Fallout4.esm's
// scripts put a companion (BoS303QuestScript.AllAboard, the CompanionRidesVertibird package's fragment) or a quest's
// passenger (BoSVBAliasBoardingScript.OnActivate, Danse among them) in a vertibird. No call takes a seat: the engine seats a
// rider at the bird's connect point named by a seat keyword the rider carries (SEATS, below), and a stand-in's base
// carries none, so it is given the keyword of a seat nobody aboard holds and no other stand-in was given (FreeSeat: the
// companions' passenger seat first) just before its first snap, and it is taken back once it stands up and is out of the
// bird. With no free seat it is not sent in: it rides standing beside us. Once in,
// the seat has it; a seat found not to carry it (its AI is off: Puppets) has it put at the seat's own spot in our copy
// each update, turned as the seat is (CARRY_OFF).
//
// Never our player's seat, nor one Danse, a companion or the pilot holds: every actor the engine has in a seat of our copy
// is an Occupant, by its marker and where it sits. Their spot is often our player's own (each game's quest puts its own
// player on the same door gun), so a stand-in held there would stand inside our player's first-person body, where nobody
// sees it: it is held, and rides standing, beside our player inside the cabin instead (StandSpot). A seat the engine gives
// it that is taken after all (Taken: someone's marker, or someone's spot) is left at once, and after MAX_CLASHES such seats
// it is not sent in again on that ride: it rides standing beside us.
//
// When it is never tried, or stood up at once:
// - only while our own player rides that same actor (not on the way on or off: getting on is theirs alone), and only once
//   it has flown TAKEN_OFF from where it stood as our player got on. Nobody boards a flying bird, so the seats our player,
//   our quest's passengers and our companions were put in are all taken by then: a stand-in never takes the seat our
//   player is to board or a quest is to put Danse in. A friend riding a bird we are not on rides standing (StandInRide).
// - only while the stand-in rides in our copy (StandInRide::Why::kInOurCopy: ours loaded, here, of their race, where theirs
//   flies), never during a loading screen, while they are down, or in power armor (theirs or the stand-in's: the frames'
//   own furniture path holds a stand-in in armor, and letting it out of other furniture takes the armor off).
// - their weapon drawn is never a reason to stand: a player the engine has in a seat draws only that seat's own weapon
//   (a vertibird's door gun, a turret they man), since drawing one's own gets a player up out of furniture and so ends
//   their ride. On Shadow of Steel's, Show No Mercy's and Rockets' Red Glare's flights each player rides the door gun,
//   their weapon reading drawn all flight: a draw gate there kept the stand-in standing every flight (the rig,
//   2026-11-29). Ordinary furniture (a chair, a bench: StandInSeat) has no such gate either: drawing gets the friend up
//   in their own game, and their stand-in gets up with them as their seat ends.
// - at most MAX_SEATINGS times for one stand-in on one ride, so a stand-in whose friend goes in and out of power armor or
//   down and up all flight long is not sat down and stood up each time.
// - a seated stand-in in the bird our player rides is kept seated MISS_GRACE through a moment its ride does not find that
//   bird (an alias refilled, a frame of unusable 3D, their status naming nothing for a moment), while their ride is still
//   the same one or none (Bridge): only a miss that lasts stands it up.
// - a seating is counted on the change into sitting only, and not while a stand-in it stood up is still getting out (the
//   engine reports the seat a frame or more after it is told to stand: Seatings).
// - a stand-in that is found off its seat's spot by more than SEAT_OFF for OFF_GRACE (something else moves it, its seat
//   does not carry it) is stood up, and not sent in again on that ride.
// - it gets up as its friend does (their ride ends at want-to-stand), as our player gets off, as ours goes from under it
//   (unloaded, deleted, elsewhere), before a loading screen, and before the stand-in is deleted (a save, out of range,
//   their leaving): never left seated in a bird nobody rides. After a save it comes back riding standing and is sent in
//   again by these same rules.
// Kept free of the game so it can be tested.
namespace StandInRideSeat
{
	using Duration = std::chrono::steady_clock::duration;
	using StandInRide::Vec;

	// How far our player's bird has flown from where it stood as they got on before a stand-in is sent into it.
	constexpr float TAKEN_OFF = 256.0f;
	// A seated stand-in is left to the engine's seat until it is found this far off the seat's spot in our copy (a frame or
	// two of a fast bird's flight): the seat does not carry it then, and it is put on that spot each update (Puppets'
	// Mount::carry). Found SEAT_OFF off it for OFF_GRACE even so, it is stood up and not sent in again on that ride.
	constexpr float CARRY_OFF = 48.0f;
	constexpr float SEAT_OFF = 128.0f;
	constexpr auto  OFF_GRACE = std::chrono::seconds(1);

	inline bool Carry(float a_off) { return std::isfinite(a_off) && a_off > CARRY_OFF; }
	// Snaps tried, and how long each is given (the VM runs it a frame or more later).
	constexpr int  MAX_TRIES = 3;
	constexpr auto ENTRY_WAIT = std::chrono::seconds(2);
	// Times one stand-in is seated on one ride at most.
	constexpr int MAX_SEATINGS = 3;
	// Seats the engine gave it that somebody holds (Taken), on one ride, before it is not sent in again.
	constexpr int MAX_CLASHES = 2;

	// The marker of no seat (MiddleHighProcessData's occupied marker reads so while the engine has none, and read so for our
	// own player on the rig's door gun): only their spot tells their seat then.
	inline constexpr std::uint32_t NO_MARKER = 0xFFFFFFFF;
	// A spot this close to somebody's in the same bird is theirs (a body's width).
	constexpr float CLASH = 40.0f;
	// How far beside our player a stand-in stands when their spot is taken.
	constexpr float BESIDE = 64.0f;

	// A vertibird's seats are no furniture markers (the marker reads NO_MARKER for everybody aboard): they are the connect
	// points of its skeleton (Actors\Vertibird\CharacterAssets\skeleton.nif: p-AttachPassenger, p-AttachSlot1,
	// p-AttachSlot2, p-AttachGunner, p-AttachPilot, p-AttachCopilot, p-AttachDogmeat; the bird's base carries
	// hasPassengerMounts, "keyword to put on actors that have attach points where passengers/gunners are supposed to go"),
	// and the engine puts a rider on the one named by a keyword of the same name that the RIDER carries. Every rider in
	// Fallout4.esm carries one: the player p-AttachGunner (the door gun), the pilots p-AttachPilot, every companion
	// p-AttachPassenger, Danse, Codsworth and Strong p-AttachSlot1, Dogmeat p-AttachDogmeat, and the quests' riders get theirs
	// from their aliases (BoS201's pilot, RR303's, the random encounters' gunners). A stand-in's base (a settler) carries
	// none, so SnapIntoInteraction had no seat to put it in, and no snap ever took (the rig, 2026-11-29: three snaps on
	// every flight, `seatings=0`). It is given the keyword of a seat nobody aboard holds before it is sent in (FreeSeat).
	struct SeatKeyword
	{
		std::uint32_t    form;  // the keyword's form ID in Fallout4.esm
		std::string_view name;
	};
	// The seats a stand-in may be given come first, in the order tried: the companions' seat (the passenger pose the bird's
	// furniture graph plays for p-AttachPassenger), then Danse's two jump seats, then the copilot's. The door gun, the pilot's
	// and Dogmeat's are only ever held by others.
	inline constexpr std::array<SeatKeyword, 7> SEATS{ {
		{ 0x001F9859, "p-AttachPassenger" },
		{ 0x000FF18D, "p-AttachSlot2" },
		{ 0x000FF18C, "p-AttachSlot1" },
		{ 0x00159C68, "p-AttachCopilot" },
		{ 0x000EECC4, "p-AttachGunner" },
		{ 0x000F9B0C, "p-AttachPilot" },
		{ 0x00160493, "p-AttachDogmeat" },
	} };
	inline constexpr std::size_t GIVEN_SEATS = 4;
	// Which of SEATS an actor carries, one bit each.
	using SeatMask = std::uint8_t;
	static_assert(SEATS.size() <= 8 * sizeof(SeatMask));

	// The seat keyword's editor ID ("none" past SEATS), for the log.
	constexpr std::string_view SeatName(std::size_t a_seat) { return a_seat < SEATS.size() ? SEATS[a_seat].name : std::string_view{ "none" }; }

	constexpr SeatMask SeatBit(std::size_t a_seat) { return a_seat < SEATS.size() ? static_cast<SeatMask>(1u << a_seat) : SeatMask{ 0 }; }

	// Somebody in a seat of our copy: our player, a quest's passenger (Danse), a companion, the pilot.
	struct Occupant
	{
		std::uint32_t marker = NO_MARKER;  // the furniture marker the engine has them in
		Vec           local;               // where they are, in the bird's frame
		SeatMask      seats = 0;           // the seat keywords they carry (SEATS)
	};

	// Every seat keyword somebody aboard carries.
	template <class Range>
	SeatMask SeatsHeld(const Range& a_occupants)
	{
		SeatMask held = 0;
		for (const Occupant& occupant : a_occupants) {
			held = static_cast<SeatMask>(held | occupant.seats);
		}
		return held;
	}

	// A seat given to another friend's stand-in (its keyword on that stand-in's reference), in the bird it was given in:
	// taken whether it sits there yet or is still on its way in.
	struct Given
	{
		std::uint32_t vehicle = 0;  // our copy's form ID
		std::size_t   seat = 0;     // an index into SEATS
	};

	// Every seat given to another stand-in in a_vehicle. Two stand-ins sent in on one update are no occupants yet (nobody
	// sits until the snap runs), and without this both were given the same seat: the second never sat.
	template <class Range>
	SeatMask SeatsGiven(const Range& a_others, std::uint32_t a_vehicle)
	{
		SeatMask held = 0;
		for (const Given& given : a_others) {
			if (a_vehicle != 0 && given.vehicle == a_vehicle) {
				held = static_cast<SeatMask>(held | SeatBit(given.seat));
			}
		}
		return held;
	}

	// The seat (an index into SEATS) the stand-in is sent into: the one it was given already (its keyword is on it until it
	// stands up) while nobody else holds it, else the first of the GIVEN_SEATS nobody aboard holds or was given; none when
	// every one is held (it rides standing beside us).
	constexpr std::optional<std::size_t> FreeSeat(SeatMask a_held, std::optional<std::size_t> a_given = std::nullopt)
	{
		if (a_given) {
			return *a_given < GIVEN_SEATS && (a_held & SeatBit(*a_given)) == 0 ? a_given : std::nullopt;
		}
		for (std::size_t seat = 0; seat < GIVEN_SEATS; ++seat) {
			if ((a_held & SeatBit(seat)) == 0) {
				return seat;
			}
		}
		return std::nullopt;
	}

	// A seat keyword on a stand-in's own reference (FreeSeat chose it, given just before its first snap).
	struct Lent
	{
		std::uint32_t actor = 0;    // the stand-in carrying it
		std::size_t   seat = 0;     // an index into SEATS
		std::uint32_t vehicle = 0;  // the bird it was given in (our copy's form ID)
	};

	// Where a stand-in carrying a keyword is: in a bird's seat (any actor's: still seated, or getting out), out of every
	// one, or gone (no reference to take it from: it went, and its keyword with it).
	enum class Where
	{
		kInBird,
		kOut,
		kGone,
	};

	// The seat keywords one friend's stand-ins carry: the one given to its stand-in now (to be seated in, or seated in), and
	// those owed back. A keyword is taken off only a stand-in out of every bird, never from under a seated rider (the
	// engine seats a rider by its keyword: taken away while it sits, the seat it is in, or is being let out of, is named by
	// none). So a given seat that becomes nobody's (it stood up, it rides standing, its ride moved to another bird or none,
	// somebody holds that seat now, a loading screen, a new stand-in) while its stand-in is still in a bird is owed, and
	// taken off once that stand-in is out (Settle), whatever its friend's ride does meanwhile. A stand-in deleted takes its
	// keyword along with its reference (Drop).
	struct SeatKeys
	{
		std::optional<Lent> given;
		std::vector<Lent>   owed;

		// The given seat is nobody's any more. Returns it when it is to be taken off now (its stand-in out of every bird);
		// still in one it is owed instead, and gone it is dropped.
		std::optional<Lent> TakeBack(Where a_where)
		{
			if (!given) {
				return std::nullopt;
			}
			const auto lent = *given;
			given.reset();
			if (a_where == Where::kOut) {
				return lent;
			}
			if (a_where == Where::kInBird) {
				owed.push_back(lent);
			}
			return std::nullopt;
		}

		// Each update: the owed keywords whose stand-in is out of every bird now, to be taken off (and no longer owed). One
		// whose stand-in is gone is dropped; one still in a bird stays owed. a_where(actor) -> Where.
		template <class WhereOf>
		std::vector<Lent> Settle(WhereOf&& a_where)
		{
			std::vector<Lent> out;
			std::vector<Lent> still;
			for (const auto& lent : owed) {
				switch (a_where(lent.actor)) {
				case Where::kOut:
					out.push_back(lent);
					break;
				case Where::kInBird:
					still.push_back(lent);
					break;
				case Where::kGone:
					break;
				}
			}
			owed = std::move(still);
			return out;
		}

		// The stand-in is deleted: its keyword goes with its reference, and nothing is taken off it (it may still be seated).
		void Drop()
		{
			given.reset();
			owed.clear();
		}

		// Every seat on one of its stand-ins now, given or owed (a stand-in getting out still sits in it): no other stand-in
		// is given it in that bird (SeatsGiven).
		void AddTo(std::vector<Given>& a_out) const
		{
			if (given) {
				a_out.push_back({ .vehicle = given->vehicle, .seat = given->seat });
			}
			for (const auto& lent : owed) {
				a_out.push_back({ .vehicle = lent.vehicle, .seat = lent.seat });
			}
		}
	};

	// The seat given is no longer its seat while it is not sitting in it (not in our copy's seat): the bird its ride is in
	// now (a_vehicle, 0 none) is another than the one it was given in, or somebody holds that seat now (a_held). It is then
	// taken back (SeatKeys::TakeBack: owed while it is still in a bird) and a seat chosen afresh.
	constexpr bool Moved(const Lent& a_given, std::uint32_t a_vehicle, SeatMask a_held, bool a_inTarget)
	{
		return !a_inTarget && (a_given.vehicle != a_vehicle || (a_held & SeatBit(a_given.seat)) != 0);
	}

	// Whether a_spot (in the bird's frame) is somebody's.
	template <class Range>
	bool Clashes(const Vec& a_spot, const Range& a_occupants)
	{
		for (const Occupant& occupant : a_occupants) {
			if (!(StandInRide::Distance(a_spot, occupant.local) > CLASH)) {
				return true;
			}
		}
		return false;
	}

	// Whether the seat the engine put the stand-in in (a_marker, where it sits: a_spot) is somebody's: their marker, or
	// their spot.
	template <class Range>
	bool Taken(std::uint32_t a_marker, const Vec& a_spot, const Range& a_occupants)
	{
		for (const Occupant& occupant : a_occupants) {
			if (a_marker != NO_MARKER && occupant.marker == a_marker) {
				return true;
			}
		}
		return Clashes(a_spot, a_occupants);
	}

	// Where in our bird the stand-in is held on its way into a seat, and rides standing while it has none: their spot, unless
	// somebody is there (our player, on the same door gun in their game's bird as ours). Then beside our player, on our
	// floor: a step in toward the bird's middle (its frame's upright axis), else a step along the cabin either way, else two
	// steps in; the first nobody stands at, else the two steps in (never our player's own spot). a_ours: our player's spot.
	template <class Range>
	Vec StandSpot(const Vec& a_their, const Vec& a_ours, const Range& a_occupants)
	{
		if (!Clashes(a_their, a_occupants)) {
			return a_their;
		}
		const float out = std::hypot(a_ours.x, a_ours.y);
		const float inX = std::isfinite(out) && out >= 1.0f ? -a_ours.x / out : 1.0f;
		const float inY = std::isfinite(out) && out >= 1.0f ? -a_ours.y / out : 0.0f;
		const auto  at = [&](float a_in, float a_along) {
			return Vec{ a_ours.x + (inX * a_in - inY * a_along) * BESIDE, a_ours.y + (inY * a_in + inX * a_along) * BESIDE, a_ours.z };
		};
		const std::array<Vec, 6> spots{ at(1, 0), at(0, 1), at(0, -1), at(1, 1), at(1, -1), at(2, 0) };
		for (const auto& spot : spots) {
			if (!Clashes(spot, a_occupants)) {
				return spot;
			}
		}
		return spots.back();
	}

	// The beside-us spot's log line is said again only when it moves, or anybody aboard does, this far (or comes or goes):
	// in flight it moves a unit or two every frame.
	constexpr float LOG_MOVE = 16.0f;

	// Whether a_spot with a_occupants aboard is worth saying again after a_was with a_wereAboard: somebody came or went, sits
	// at another marker, or moved LOG_MOVE, or the spot did.
	template <class Range, class Range2>
	bool LogMoved(const Vec& a_spot, const Range& a_occupants, const Vec& a_was, const Range2& a_wereAboard)
	{
		const auto apart = [](const Vec& a_a, const Vec& a_b) { return !(StandInRide::Distance(a_a, a_b) <= LOG_MOVE); };
		if (apart(a_spot, a_was)) {
			return true;
		}
		auto were = std::begin(a_wereAboard);
		for (const Occupant& occupant : a_occupants) {
			if (were == std::end(a_wereAboard)) {
				return true;
			}
			const Occupant& was = *were++;
			if (occupant.marker != was.marker || apart(occupant.local, was.local)) {
				return true;
			}
		}
		return were != std::end(a_wereAboard);
	}

	// A seated stand-in's ride did not find the bird it sits in this update, our player riding that bird still: how long
	// that is kept seated through.
	constexpr auto MISS_GRACE = std::chrono::seconds(1);

	// Whether a stand-in is kept seated in the bird it sits in though its ride did not find that bird this update, as if it
	// had: it was seated there, our player still rides that bird, their ride is the one it sat down on or names nothing for
	// a moment, and the miss is younger than MISS_GRACE. Every other rule still stands it up (a loading screen, power armor,
	// down; never a drawn weapon, which on a ride is the seat's).
	struct Miss
	{
		bool     seated = false;    // it was sitting in that bird (Seatings::sitting)
		bool     ourRide = false;   // our player rides that bird now
		bool     sameRide = false;  // their ride is the one it sat down on (StandInRide::SameRide), or names nothing
		Duration missedFor{};       // since the update its ride first did not find it
	};

	constexpr bool Bridge(const Miss& a_miss) { return a_miss.seated && a_miss.ourRide && a_miss.sameRide && a_miss.missedFor < MISS_GRACE; }

	// Seatings on one ride, counted on the change into sitting. Stood up, it is getting out until the engine has it in no
	// seat: the seat the engine still reports a frame or more after StandUp is no new seating (nor a new clash).
	struct Seatings
	{
		int  count = 0;
		bool sitting = false;  // counted, and sitting in our copy's seat now
		bool leaving = false;  // told to stand; the engine may still report it in a seat

		// Each update. a_inSeat: the engine has it in any actor's seat; a_sitting: sitting in our copy's (its seat's spot
		// readable). True on a new seating.
		bool Update(bool a_inSeat, bool a_sitting)
		{
			if (!a_inSeat) {
				sitting = false;
				leaving = false;
				return false;
			}
			if (leaving || sitting || !a_sitting) {
				return false;
			}
			sitting = true;
			++count;
			return true;
		}

		void Stood()
		{
			sitting = false;
			leaving = true;
		}
	};

	// Our own player on an actor: they ride it (StandInRide::Rides: the engine has them in it, not getting off).
	constexpr bool OurAboard(bool a_occupiesIt, std::int32_t a_sitState)
	{
		using enum StandInSeat::SitState;
		const auto state = static_cast<StandInSeat::SitState>(a_sitState);
		return a_occupiesIt && state != kWantToStand && state != kWantToWake;
	}

	// The actor our player rides, and how far it has gone from where it stood as they got on (the farthest yet, so a bird
	// circling back over its pad has still taken off).
	struct Board
	{
		std::uint32_t vehicle = 0;
		Vec           from;
		float         farthest = 0.0f;

		// a_vehicle: the actor our player rides now (0 none); a_at: where it is.
		void Update(std::uint32_t a_vehicle, const Vec& a_at)
		{
			if (a_vehicle != vehicle) {
				vehicle = a_vehicle;
				from = a_at;
				farthest = 0.0f;
			}
			if (vehicle != 0) {
				const float gone = StandInRide::Distance(from, a_at);
				if (std::isfinite(gone)) {
					farthest = (std::max)(farthest, gone);
				}
			}
		}

		[[nodiscard]] bool TakenOff(std::uint32_t a_vehicle) const { return a_vehicle != 0 && vehicle == a_vehicle && farthest >= TAKEN_OFF; }
	};

	struct Facts
	{
		bool     riding = false;     // their status names a ride
		bool     inOurCopy = false;  // the stand-in rides in our copy of it (StandInRide::Why::kInOurCopy)
		bool     ourAboard = false;  // our player rides that same actor (OurAboard)
		bool     takenOff = false;   // ... and it has flown TAKEN_OFF since they got on (Board::TakenOff)
		bool     loading = false;    // a loading screen is up
		bool     ready = false;      // the stand-in has had its 3D and AI process StandInSeat::READY_AFTER
		bool     armor = false;      // they, or their stand-in, are in power armor
		bool     down = false;       // they are down
		// Their weapon is drawn: on a ride always their seat's own (a door gun, a turret they man), so never a bar. Kept as a
		// fact so a check fails should a draw gate come back.
		bool     drawn = false;
		bool     inTarget = false;   // the stand-in is in a seat of our copy
		bool     inOther = false;    // the stand-in is in a seat on another actor
		Duration offFor{};           // in it, off its seat's spot by more than SEAT_OFF this long
		int      tries = 0;          // snaps tried since it was last seated (or the ride began)
		Duration sinceTried{};       // since the last
		int      seatings = 0;       // times this stand-in was seated on this ride
		bool     gaveUp = false;     // its seat did not carry it on this ride
		bool     taken = false;      // in our copy's seat, and that seat is somebody's (Taken)
		int      clashes = 0;        // seats the engine gave it on this ride that were somebody's
		bool     seatFree = true;    // a seat nobody aboard holds is there to give it (FreeSeat)
	};

	enum class Act
	{
		kRide,    // it rides standing (StandInRide), not held
		kEnter,   // the next snap is sent, and it is held (kept at their spot in our copy until it is in)
		kWait,    // held while the last snap has its ENTRY_WAIT
		kSeated,  // in our copy's seat: held there, kept at its seat's spot
		kStand,   // taken out of the seat at once; it rides standing again
	};

	// Why it is not seated, for the log (kSeated when it may be, or is).
	enum class Why
	{
		kSeated,
		kNotRiding,     // they ride nothing
		kLoading,       // a loading screen
		kNotInOurCopy,  // it does not ride in our copy (StandInRide::Why says why)
		kNotAboard,     // our player does not ride that actor
		kNotTakenOff,   // ours has not flown from where our player got on yet
		kArmor,         // power armor
		kDown,          // they are down
		kNotReady,      // the stand-in is not ready for furniture yet
		kGaveUp,        // its seat did not carry it on this ride
		kNotCarried,    // ... found so now
		kOtherSeat,     // it sits on another actor
		kSeatings,      // seated MAX_SEATINGS times on this ride
		kSpent,         // MAX_TRIES snaps, none took
		kTaken,         // the seat it was given is somebody's (our player's, Danse's, a companion's)
		kTakenOften,    // MAX_CLASHES such seats on this ride
		kNoFreeSeat,    // every seat it may be given is somebody's (FreeSeat)
	};

	// What keeps it from a seat whether or not it is in one now, else nothing.
	constexpr std::optional<Why> Bar(const Facts& a_facts)
	{
		if (!a_facts.riding) {
			return Why::kNotRiding;
		}
		if (a_facts.loading) {
			return Why::kLoading;
		}
		if (!a_facts.inOurCopy) {
			return Why::kNotInOurCopy;
		}
		if (!a_facts.ourAboard) {
			return Why::kNotAboard;
		}
		if (a_facts.armor) {
			return Why::kArmor;
		}
		if (a_facts.down) {
			return Why::kDown;
		}
		if (a_facts.gaveUp) {
			return Why::kGaveUp;
		}
		return std::nullopt;
	}

	// Why it is (or is to be) as Choose leaves it.
	constexpr Why Reason(const Facts& a_facts)
	{
		if (a_facts.inOther) {
			return Why::kOtherSeat;
		}
		if (const auto bar = Bar(a_facts)) {
			return *bar;
		}
		if (a_facts.inTarget) {
			if (a_facts.taken) {
				return Why::kTaken;
			}
			return a_facts.offFor >= OFF_GRACE ? Why::kNotCarried : Why::kSeated;
		}
		if (a_facts.clashes >= MAX_CLASHES) {
			return Why::kTakenOften;
		}
		if (!a_facts.takenOff) {
			return Why::kNotTakenOff;
		}
		if (!a_facts.ready) {
			return Why::kNotReady;
		}
		if (!a_facts.seatFree) {
			return Why::kNoFreeSeat;
		}
		if (a_facts.seatings >= MAX_SEATINGS) {
			return Why::kSeatings;
		}
		if (a_facts.tries >= MAX_TRIES && a_facts.sinceTried >= ENTRY_WAIT) {
			return Why::kSpent;
		}
		return Why::kSeated;
	}

	// One step each update.
	constexpr Act Choose(const Facts& a_facts)
	{
		if (a_facts.inTarget || a_facts.inOther) {
			return Reason(a_facts) == Why::kSeated ? Act::kSeated : Act::kStand;
		}
		if (Reason(a_facts) != Why::kSeated) {
			return Act::kRide;
		}
		if (a_facts.tries == 0 || (a_facts.tries < MAX_TRIES && a_facts.sinceTried >= ENTRY_WAIT)) {
			return Act::kEnter;
		}
		return Act::kWait;
	}

	constexpr const char* WhyText(Why a_why)
	{
		switch (a_why) {
		case Why::kSeated:
			return "seated in our copy";
		case Why::kNotRiding:
			return "they ride nothing";
		case Why::kLoading:
			return "a loading screen is up";
		case Why::kNotInOurCopy:
			return "it does not ride in our copy";
		case Why::kNotAboard:
			return "our player does not ride it";
		case Why::kNotTakenOff:
			return "ours has not taken off since our player got on";
		case Why::kArmor:
			return "power armor";
		case Why::kDown:
			return "they are down";
		case Why::kNotReady:
			return "the stand-in is not ready for furniture";
		case Why::kGaveUp:
			return "its seat did not carry it on this ride";
		case Why::kNotCarried:
			return "its seat does not carry it";
		case Why::kOtherSeat:
			return "it sits on another actor";
		case Why::kSeatings:
			return "seated too often on this ride";
		case Why::kSpent:
			return "no snap took";
		case Why::kTaken:
			return "the seat it was given is somebody's";
		case Why::kTakenOften:
			return "the seats it was given were somebody's";
		case Why::kNoFreeSeat:
			return "every seat of it is somebody's";
		}
		return "?";
	}

	// The seat's own spot and turn in our copy, read once the engine has the stand-in sitting in it (its sit state says so),
	// so it is kept there however the bird flies; until then none (it is kept at their spot).
	struct SeatSpot
	{
		Vec   local;
		float yaw = 0.0f;  // its heading less the bird's
	};

	constexpr bool Sitting(std::int32_t a_sitState) { return a_sitState == static_cast<std::int32_t>(StandInSeat::SitState::kIsSitting); }
}
