// A friend riding a vertibird is shown seated in our copy of it (StandInRideSeat.h): when their stand-in is sent into a
// seat of our copy (only while our own player rides it and it has taken off), when it is held there, and every way it
// gets up again (their getting off, ours, a loading screen, a draw, power armor, a seat that does not carry it), as
// RemotePlayers' UpdateRideSeat runs StandInRideSeat::Choose each update.

#include "Test.h"
#include "game/StandInRide.h"
#include "game/StandInRideSeat.h"

#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <string_view>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	using StandInRideSeat::Act;
	using StandInRideSeat::Facts;
	using StandInRideSeat::Why;
	using StandInSeat::SitState;

	constexpr std::uint32_t OUR_BIRD = 0xFF0012A0;    // our game's own Shadow of Steel bird (its quest alias made it)
	constexpr std::uint32_t OTHER_BIRD = 0xFF0012B7;  // another one

	constexpr std::int32_t State(SitState a_state) { return static_cast<std::int32_t>(a_state); }

	// Everything a seat asks for: they ride, it rides in our copy, our player rides it too and it has flown, the stand-in
	// is ready, and no snap was tried yet.
	Facts Ready()
	{
		Facts facts;
		facts.riding = true;
		facts.inOurCopy = true;
		facts.ourAboard = true;
		facts.takenOff = true;
		facts.ready = true;
		facts.sinceTried = 1h;
		return facts;
	}

	Facts Seated()
	{
		auto facts = Ready();
		facts.inTarget = true;
		facts.seatings = 1;
		return facts;
	}
}

TEST("ride seats: our player rides an actor while the engine has them in it and they are not getting off")
{
	CHECK(StandInRideSeat::OurAboard(true, State(SitState::kIsSitting)));
	CHECK(StandInRideSeat::OurAboard(true, State(SitState::kWantToSit)));          // getting on counts: the bird has not flown yet then
	CHECK(StandInRideSeat::OurAboard(true, State(SitState::kWaitingForSitAnim)));
	CHECK(StandInRideSeat::OurAboard(true, State(SitState::kNormal)));             // whatever state the engine keeps while it flies
	CHECK(!StandInRideSeat::OurAboard(true, State(SitState::kWantToStand)));
	CHECK(!StandInRideSeat::OurAboard(true, State(SitState::kWantToWake)));
	CHECK(!StandInRideSeat::OurAboard(false, State(SitState::kIsSitting)));
	CHECK(StandInRideSeat::Sitting(State(SitState::kIsSitting)));
	CHECK(!StandInRideSeat::Sitting(State(SitState::kWaitingForSitAnim)));
	CHECK(!StandInRideSeat::Sitting(State(SitState::kWantToStand)));
}

TEST("ride seats: our player's bird has taken off once it flew 256 units from where it stood as they got on, and stays so")
{
	StandInRideSeat::Board board;
	CHECK(!board.TakenOff(OUR_BIRD));
	board.Update(OUR_BIRD, { 1000, 2000, 300 });
	CHECK(!board.TakenOff(OUR_BIRD));
	board.Update(OUR_BIRD, { 1000, 2000, 500 });  // lifting off its pad
	CHECK(!board.TakenOff(OUR_BIRD));
	board.Update(OUR_BIRD, { 1000, 2000, 556 });
	CHECK(board.TakenOff(OUR_BIRD));
	CHECK(!board.TakenOff(OTHER_BIRD));
	CHECK(!board.TakenOff(0));
	board.Update(OUR_BIRD, { 1000, 2000, 310 });  // circling back over the pad: it flew all the same
	CHECK(board.TakenOff(OUR_BIRD));
	// Off it, and on another (or the same one again): from where that one stands now.
	board.Update(0, {});
	CHECK(!board.TakenOff(OUR_BIRD));
	board.Update(OUR_BIRD, { 1000, 2000, 310 });
	CHECK(!board.TakenOff(OUR_BIRD));
	board.Update(OTHER_BIRD, { -5000, 0, 0 });
	CHECK(!board.TakenOff(OTHER_BIRD));
	// A place gone bad (a physics blow-up) moves nothing.
	board.Update(OTHER_BIRD, { std::numeric_limits<float>::quiet_NaN(), 0, 0 });
	CHECK(!board.TakenOff(OTHER_BIRD));
	CHECK(board.farthest == 0.0f);
}

TEST("ride seats: a stand-in that may sit is snapped in, given each snap its two seconds, three snaps in all")
{
	auto facts = Ready();
	CHECK(StandInRideSeat::Reason(facts) == Why::kSeated);
	CHECK(StandInRideSeat::Choose(facts) == Act::kEnter);
	facts.tries = 1;
	facts.sinceTried = 1s;
	CHECK(StandInRideSeat::Choose(facts) == Act::kWait);
	facts.sinceTried = StandInRideSeat::ENTRY_WAIT;
	CHECK(StandInRideSeat::Choose(facts) == Act::kEnter);
	facts.tries = StandInRideSeat::MAX_TRIES;
	facts.sinceTried = 1s;
	CHECK(StandInRideSeat::Choose(facts) == Act::kWait);  // the last snap has its time
	facts.sinceTried = StandInRideSeat::ENTRY_WAIT;
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);  // none took: it rides standing for the rest of the ride
	CHECK(StandInRideSeat::Reason(facts) == Why::kSpent);
	// The engine took it in after all, late: it stays.
	facts.inTarget = true;
	CHECK(StandInRideSeat::Choose(facts) == Act::kSeated);
}

TEST("ride seats: never on a bird our player has not got on, nor one still on the ground: our player's own boarding is never blocked")
{
	// The friend got on first: our player still walks up to our bird, which has not moved. Their stand-in rides standing
	// at their spot in it and takes no seat, so every seat our player (or Danse, whom the quest snaps in as our player
	// boards) may be put in is free.
	auto facts = Ready();
	facts.ourAboard = false;
	facts.takenOff = false;
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
	CHECK(StandInRideSeat::Reason(facts) == Why::kNotAboard);
	// Our player got on: still on the pad, the quest's passengers may still be on their way in.
	facts.ourAboard = true;
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
	CHECK(StandInRideSeat::Reason(facts) == Why::kNotTakenOff);
	// It flew: nobody boards it now.
	facts.takenOff = true;
	CHECK(StandInRideSeat::Choose(facts) == Act::kEnter);
	// A friend riding a bird we are not on (we watch it from the ground) rides standing in it.
	facts.ourAboard = false;
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
}

TEST("ride seats: a seated stand-in gets up the moment anything bars the seat, and is never sent in while it does")
{
	struct Case
	{
		const char* what;
		void (*set)(Facts&);
		Why why;
	};
	const std::vector<Case> cases{
		{ "they got off (their ride ended)", [](Facts& a_facts) { a_facts.riding = false; }, Why::kNotRiding },
		{ "a loading screen", [](Facts& a_facts) { a_facts.loading = true; }, Why::kLoading },
		{ "ours is gone, unloaded, elsewhere or too far from theirs", [](Facts& a_facts) { a_facts.inOurCopy = false; }, Why::kNotInOurCopy },
		{ "our player got off", [](Facts& a_facts) { a_facts.ourAboard = false; }, Why::kNotAboard },
		{ "power armor", [](Facts& a_facts) { a_facts.armor = true; }, Why::kArmor },
		{ "they are down", [](Facts& a_facts) { a_facts.down = true; }, Why::kDown },
		{ "its seat did not carry it before on this ride", [](Facts& a_facts) { a_facts.gaveUp = true; }, Why::kGaveUp },
	};
	for (const auto& c : cases) {
		auto seated = Seated();
		c.set(seated);
		CHECK(StandInRideSeat::Choose(seated) == Act::kStand);
		CHECK(StandInRideSeat::Reason(seated) == c.why);
		auto standing = Ready();
		c.set(standing);
		CHECK(StandInRideSeat::Choose(standing) == Act::kRide);
		CHECK(StandInRideSeat::Reason(standing) == c.why);
		// On its way in (the last snap not yet taken): let go of, it rides standing again.
		standing.tries = 1;
		standing.sinceTried = 1s;
		CHECK(StandInRideSeat::Choose(standing) == Act::kRide);
	}
	// Seated with nothing against it: held there.
	CHECK(StandInRideSeat::Choose(Seated()) == Act::kSeated);
	CHECK(StandInRideSeat::Reason(Seated()) == Why::kSeated);
}

TEST("ride seats: a seated stand-in stays put whatever is only asked of a way in (taken off, ready, the tries and seatings)")
{
	auto seated = Seated();
	seated.takenOff = false;  // a bird that lands with them aboard keeps them sitting until somebody gets off
	seated.ready = false;
	seated.tries = StandInRideSeat::MAX_TRIES;
	seated.sinceTried = 1h;
	seated.seatings = StandInRideSeat::MAX_SEATINGS;
	CHECK(StandInRideSeat::Choose(seated) == Act::kSeated);
}

TEST("ride seats: a friend on the door gun, their weapon drawn all flight, has their stand-in sent in and kept seated")
{
	// The rig (2026-11-29): on Shadow of Steel's flight each player rides the vertibird's door gun, which reads as their
	// weapon drawn the whole flight. A weapon drawn in a seat is that seat's (a door gun, a turret they man: drawing one's
	// own gets a player out of furniture), so it never keeps the stand-in standing.
	auto gunner = Ready();
	gunner.drawn = true;
	CHECK(StandInRideSeat::Choose(gunner) == Act::kEnter);
	CHECK(StandInRideSeat::Reason(gunner) == Why::kSeated);
	gunner.tries = 1;
	gunner.sinceTried = 500ms;
	CHECK(StandInRideSeat::Choose(gunner) == Act::kWait);
	auto seated = Seated();
	seated.drawn = true;
	CHECK(StandInRideSeat::Choose(seated) == Act::kSeated);
	CHECK(StandInRideSeat::Reason(seated) == Why::kSeated);
	// Firing on and off all flight (drawn, then not, then drawn): it stays seated, no seating spent.
	for (int i = 0; i < 20; ++i) {
		seated.drawn = (i % 2) == 0;
		CHECK(StandInRideSeat::Choose(seated) == Act::kSeated);
	}
}

TEST("ride seats: seated three times at most on one ride, and only once ready for furniture")
{
	auto facts = Ready();
	CHECK(StandInRideSeat::Choose(facts) == Act::kEnter);
	facts.seatings = StandInRideSeat::MAX_SEATINGS;
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
	CHECK(StandInRideSeat::Reason(facts) == Why::kSeatings);
	facts.seatings = StandInRideSeat::MAX_SEATINGS - 1;
	CHECK(StandInRideSeat::Choose(facts) == Act::kEnter);
	// Not ready for furniture yet (a stand-in placed again after a save): it waits, riding standing.
	facts.ready = false;
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
	CHECK(StandInRideSeat::Reason(facts) == Why::kNotReady);
}

TEST("ride seats: a seat that does not carry its stand-in has it put there, and one it stays off a second is left for the ride")
{
	CHECK(!StandInRideSeat::Carry(0.0f));
	CHECK(!StandInRideSeat::Carry(StandInRideSeat::CARRY_OFF));
	CHECK(StandInRideSeat::Carry(StandInRideSeat::CARRY_OFF + 1.0f));
	CHECK(!StandInRideSeat::Carry(std::numeric_limits<float>::quiet_NaN()));
	CHECK(!StandInRideSeat::Carry(std::numeric_limits<float>::infinity()));
	CHECK(StandInRideSeat::CARRY_OFF < StandInRideSeat::SEAT_OFF);
	auto seated = Seated();
	seated.offFor = 500ms;
	CHECK(StandInRideSeat::Choose(seated) == Act::kSeated);
	seated.offFor = StandInRideSeat::OFF_GRACE;
	CHECK(StandInRideSeat::Choose(seated) == Act::kStand);
	CHECK(StandInRideSeat::Reason(seated) == Why::kNotCarried);
}

TEST("ride seats: a stand-in on another actor's seat is stood up, riding or not")
{
	auto facts = Ready();
	facts.inOther = true;
	CHECK(StandInRideSeat::Choose(facts) == Act::kStand);
	CHECK(StandInRideSeat::Reason(facts) == Why::kOtherSeat);
	facts.riding = false;
	facts.inOurCopy = false;
	CHECK(StandInRideSeat::Choose(facts) == Act::kStand);
	// Not riding and in no seat: nothing to do but ride standing (it walks: RemotePlayers drives it then).
	facts.inOther = false;
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
}

namespace
{
	// What each update should do, written out apart from Choose and Reason (which Choose is built from): a check that does
	// not just compare the two with each other.
	Act Expected(const Facts& a_facts)
	{
		// Never their drawn weapon: on a ride it is the seat's (a door gun).
		const bool barred = !a_facts.riding || a_facts.loading || !a_facts.inOurCopy || !a_facts.ourAboard || a_facts.armor || a_facts.down || a_facts.gaveUp;
		if (a_facts.inOther) {
			return Act::kStand;
		}
		if (a_facts.inTarget) {
			return barred || a_facts.taken || a_facts.offFor >= StandInRideSeat::OFF_GRACE ? Act::kStand : Act::kSeated;
		}
		const bool waited = a_facts.sinceTried >= StandInRideSeat::ENTRY_WAIT;
		// No seat keyword free to give it: the engine would have no seat for it, so it is never sent in.
		if (barred || a_facts.clashes >= StandInRideSeat::MAX_CLASHES || !a_facts.takenOff || !a_facts.ready || !a_facts.seatFree || a_facts.seatings >= StandInRideSeat::MAX_SEATINGS ||
			(a_facts.tries >= StandInRideSeat::MAX_TRIES && waited)) {
			return Act::kRide;
		}
		return a_facts.tries == 0 || waited ? Act::kEnter : Act::kWait;
	}
}

TEST("ride seats: Choose and Reason agree on every combination of the facts, and do what each fact asks")
{
	int combos = 0;
	for (int bits = 0; bits < (1 << 21); ++bits) {
		Facts facts;
		facts.riding = (bits & 1) != 0;
		facts.inOurCopy = (bits & 2) != 0;
		facts.ourAboard = (bits & 4) != 0;
		facts.takenOff = (bits & 8) != 0;
		facts.loading = (bits & 16) != 0;
		facts.ready = (bits & 32) != 0;
		facts.armor = (bits & 64) != 0;
		facts.down = (bits & 128) != 0;
		facts.drawn = (bits & 256) != 0;
		facts.inTarget = (bits & 1024) != 0;
		facts.inOther = (bits & 2048) != 0 && !facts.inTarget;
		facts.gaveUp = (bits & 4096) != 0;
		facts.tries = (bits & 8192) != 0 ? StandInRideSeat::MAX_TRIES : (bits & (1 << 19)) != 0 ? 1 : 0;
		facts.taken = (bits & 16384) != 0 && facts.inTarget;
		facts.clashes = (bits & 32768) != 0 ? StandInRideSeat::MAX_CLASHES : 0;
		facts.seatings = (bits & (1 << 16)) != 0 ? StandInRideSeat::MAX_SEATINGS : (bits & 512) != 0 ? 0 : 1;
		facts.offFor = (bits & (1 << 17)) != 0 ? StandInRideSeat::OFF_GRACE : 500ms;
		facts.sinceTried = (bits & (1 << 18)) != 0 ? StandInRideSeat::ENTRY_WAIT : 500ms;
		facts.seatFree = (bits & (1 << 20)) != 0;
		const auto act = StandInRideSeat::Choose(facts);
		const auto why = StandInRideSeat::Reason(facts);
		const bool in = facts.inTarget || facts.inOther;
		CHECK((act == Act::kSeated) == (in && why == Why::kSeated));
		CHECK((act == Act::kStand) == (in && why != Why::kSeated));
		CHECK((act == Act::kEnter || act == Act::kWait) == (!in && why == Why::kSeated));
		CHECK((act == Act::kRide) == (!in && why != Why::kSeated));
		// Never sent in, nor kept, without both riding the very bird in our copy, outside a loading screen, out of armor.
		if (act == Act::kEnter || act == Act::kSeated) {
			CHECK(facts.riding && facts.inOurCopy && facts.ourAboard && !facts.loading && !facts.armor && !facts.down && !facts.inOther);
		}
		// Sent in only once the bird flew, and not after MAX_CLASHES seats that were somebody's.
		if (act == Act::kEnter) {
			CHECK(facts.takenOff && facts.ready && facts.clashes < StandInRideSeat::MAX_CLASHES && facts.seatFree);
		}
		// Never kept in somebody's seat.
		if (facts.taken) {
			CHECK(act == Act::kStand);
		}
		// Every fact as written out on its own: the seatings, the time off the seat and since the last snap among them.
		CHECK(act == Expected(facts));
		// Their weapon drawn (on a ride, the door gun's) changes nothing.
		auto other = facts;
		other.drawn = !facts.drawn;
		CHECK(StandInRideSeat::Choose(other) == act);
		if (act == Act::kEnter) {
			CHECK(facts.seatings < StandInRideSeat::MAX_SEATINGS);
			CHECK(facts.tries < StandInRideSeat::MAX_TRIES);
			CHECK((facts.tries == 0 || facts.sinceTried >= StandInRideSeat::ENTRY_WAIT));
		}
		if (act == Act::kWait) {
			CHECK((facts.tries > 0 && facts.sinceTried < StandInRideSeat::ENTRY_WAIT));
		}
		if (act == Act::kSeated) {
			CHECK((facts.inTarget && facts.offFor < StandInRideSeat::OFF_GRACE && !facts.taken && !facts.gaveUp));
		}
		CHECK(StandInRideSeat::WhyText(why)[0] != '?');
		++combos;
	}
	CHECK(combos == 1 << 21);
}

// A vertibird's seats are its skeleton's connect points, and the engine seats a rider at the one named by a seat keyword the
// rider carries. The form IDs and names as read from Fallout4.esm's KYWD records (2026-11-29), written out by hand.
TEST("ride seats: the seat keywords are Fallout4.esm's, and only the four passenger seats are ever given")
{
	CHECK(StandInRideSeat::SEATS.size() == 7);
	CHECK(StandInRideSeat::GIVEN_SEATS == 4);
	CHECK(StandInRideSeat::SEATS[0].form == 0x001F9859 && StandInRideSeat::SEATS[0].name == "p-AttachPassenger");
	CHECK(StandInRideSeat::SEATS[1].form == 0x000FF18D && StandInRideSeat::SEATS[1].name == "p-AttachSlot2");
	CHECK(StandInRideSeat::SEATS[2].form == 0x000FF18C && StandInRideSeat::SEATS[2].name == "p-AttachSlot1");
	CHECK(StandInRideSeat::SEATS[3].form == 0x00159C68 && StandInRideSeat::SEATS[3].name == "p-AttachCopilot");
	CHECK(StandInRideSeat::SEATS[4].form == 0x000EECC4 && StandInRideSeat::SEATS[4].name == "p-AttachGunner");
	CHECK(StandInRideSeat::SEATS[5].form == 0x000F9B0C && StandInRideSeat::SEATS[5].name == "p-AttachPilot");
	CHECK(StandInRideSeat::SEATS[6].form == 0x00160493 && StandInRideSeat::SEATS[6].name == "p-AttachDogmeat");
	CHECK(StandInRideSeat::SeatBit(0) == 1 && StandInRideSeat::SeatBit(6) == 64 && StandInRideSeat::SeatBit(7) == 0);
	CHECK(StandInRideSeat::SeatName(0) == "p-AttachPassenger" && StandInRideSeat::SeatName(3) == "p-AttachCopilot" && StandInRideSeat::SeatName(7) == "none");
}

namespace
{
	// Who carries which seat keyword in Fallout4.esm: the player the door gun's, a pilot the pilot's, Danse slot 1, every
	// companion the passenger seat.
	constexpr StandInRideSeat::SeatMask PASSENGER = 1;
	constexpr StandInRideSeat::SeatMask SLOT2 = 2;
	constexpr StandInRideSeat::SeatMask SLOT1 = 4;
	constexpr StandInRideSeat::SeatMask COPILOT = 8;
	constexpr StandInRideSeat::SeatMask GUNNER = 16;
	constexpr StandInRideSeat::SeatMask PILOT = 32;
}

TEST("ride seats: a stand-in is given a seat nobody aboard holds, the companions' first, and none when every one is held")
{
	using StandInRideSeat::FreeSeat;
	// Shadow of Steel as the rig had it: our player on the door gun, the pilot, Danse on slot 1. The passenger seat is free.
	const std::vector<StandInRideSeat::Occupant> sos{ { .local = { -141, -1, -135 }, .seats = GUNNER }, { .local = { 84, 50, -138 }, .seats = SLOT1 },
		{ .local = { -221, 133, -84 }, .seats = PILOT } };
	CHECK(StandInRideSeat::SeatsHeld(sos) == (GUNNER | SLOT1 | PILOT));
	CHECK(FreeSeat(StandInRideSeat::SeatsHeld(sos)) == std::optional<std::size_t>{ 0 });
	// Our companion in the passenger seat too: the second jump seat.
	CHECK(FreeSeat(GUNNER | SLOT1 | PILOT | PASSENGER) == std::optional<std::size_t>{ 1 });
	// No Danse, a companion aboard: slot 2, then slot 1 once that is held.
	CHECK(FreeSeat(GUNNER | PILOT | PASSENGER | SLOT2) == std::optional<std::size_t>{ 2 });
	// Only the copilot's left.
	CHECK(FreeSeat(PASSENGER | SLOT2 | SLOT1) == std::optional<std::size_t>{ 3 });
	// All four passenger seats held (three friends' stand-ins and a companion): none, never the door gun's or the pilot's.
	CHECK(!FreeSeat(PASSENGER | SLOT2 | SLOT1 | COPILOT).has_value());
	CHECK(!FreeSeat(0xFF).has_value());
	// An empty bird: the companions' seat.
	CHECK(FreeSeat(0) == std::optional<std::size_t>{ 0 });
	// The seat it was given stays its own while nobody else holds it, even with an earlier one free now.
	CHECK(FreeSeat(GUNNER | PILOT, std::size_t{ 2 }) == std::optional<std::size_t>{ 2 });
	// Held by somebody now (another friend's stand-in sat there): none for that seat (RemotePlayers then takes its keyword
	// back and asks again with nothing given, which finds the next free one).
	CHECK(!FreeSeat(GUNNER | SLOT1, std::size_t{ 2 }).has_value());
	CHECK(FreeSeat(GUNNER | SLOT1) == std::optional<std::size_t>{ 0 });
	// Never one past the passenger seats.
	CHECK(!FreeSeat(0, std::size_t{ 4 }).has_value());
}

TEST("ride seats: two friends' stand-ins sent in on one update are given two seats, and a seat taken back is free again")
{
	using StandInRideSeat::FreeSeat;
	using StandInRideSeat::Given;
	using StandInRideSeat::SeatsGiven;
	constexpr std::uint32_t OUR_BIRD = 0xFF001165, OTHER_BIRD = 0xFF002158;
	// Shadow of Steel with three players: our player on the door gun, the pilot, Danse. Neither stand-in sits yet (the snap
	// runs a frame or more later), so the occupants alone hold only these.
	const auto aboard = static_cast<StandInRideSeat::SeatMask>(GUNNER | PILOT | SLOT1);
	std::vector<Given> given;
	// The first friend's stand-in: the passenger seat.
	const auto first = FreeSeat(static_cast<StandInRideSeat::SeatMask>(aboard | SeatsGiven(given, OUR_BIRD)));
	REQUIRE(first == std::optional<std::size_t>{ 0 });
	given.push_back({ .vehicle = OUR_BIRD, .seat = *first });
	// The second, on the same update: not the passenger seat again (before, both got it and the second never sat), slot 2.
	const auto second = FreeSeat(static_cast<StandInRideSeat::SeatMask>(aboard | SeatsGiven(given, OUR_BIRD)));
	CHECK(second == std::optional<std::size_t>{ 1 });
	// A seat given in another bird is no seat of ours.
	CHECK(SeatsGiven(std::vector<Given>{ { .vehicle = OTHER_BIRD, .seat = 0 } }, OUR_BIRD) == 0);
	CHECK(SeatsGiven(given, 0) == 0);
	// The first stood up and its keyword was taken back: the passenger seat is free for the next.
	given.clear();
	CHECK(FreeSeat(static_cast<StandInRideSeat::SeatMask>(aboard | SeatsGiven(given, OUR_BIRD))) == std::optional<std::size_t>{ 0 });
	// A later flight with our companion in the passenger seat: a stand-in whose keyword was taken back gets slot 2, not
	// nothing (a keyword kept on it from the last flight blocked it all flight).
	CHECK(FreeSeat(static_cast<StandInRideSeat::SeatMask>(GUNNER | PILOT | PASSENGER)) == std::optional<std::size_t>{ 1 });
	CHECK(!FreeSeat(static_cast<StandInRideSeat::SeatMask>(GUNNER | PILOT | PASSENGER), std::size_t{ 0 }).has_value());
	// Four stand-ins given every passenger seat: a fifth rides standing.
	const std::vector<Given> four{ { OUR_BIRD, 0 }, { OUR_BIRD, 1 }, { OUR_BIRD, 2 }, { OUR_BIRD, 3 } };
	CHECK(SeatsGiven(four, OUR_BIRD) == (PASSENGER | SLOT2 | SLOT1 | COPILOT));
	CHECK(!FreeSeat(SeatsGiven(four, OUR_BIRD)).has_value());
}

TEST("ride seats: with no seat free to give it, a stand-in is never sent in and rides standing; a seated one stays seated")
{
	auto facts = Ready();
	facts.seatFree = false;
	CHECK(StandInRideSeat::Reason(facts) == Why::kNoFreeSeat);
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
	CHECK(std::string_view{ StandInRideSeat::WhyText(Why::kNoFreeSeat) } == "every seat of it is somebody's");
	facts.seatFree = true;
	CHECK(StandInRideSeat::Choose(facts) == Act::kEnter);
	// In its seat, its own keyword counted as held by itself is no reason to stand.
	auto seated = Seated();
	seated.seatFree = false;
	CHECK(StandInRideSeat::Choose(seated) == Act::kSeated);
}

// The maintainer's case: both players ride Shadow of Steel's vertibird (Danse's, from Cambridge Police Station to the
// Prydwen), each game flying its own (the quest's alias made it), and each sees the other seated in theirs. Played out
// update by update in the friend's game, from the rider's boarding to the landing.
TEST("ride seats: Shadow of Steel: the friend boards first, our player boards, the bird flies, the stand-in sits, and gets up at the Prydwen")
{
	StandInRideSeat::Board board;
	const StandInRide::Frame pad{ .translate = { 18000.0f, 12000.0f, 900.0f } };
	auto facts = Ready();
	facts.drawn = true;  // the friend rides the door gun: their weapon reads drawn all flight

	// 1. The friend boards their own bird: here they ride ours (their spot in it is where it stands), our player still walks up.
	board.Update(0, {});
	facts.ourAboard = false;
	facts.takenOff = board.TakenOff(OUR_BIRD);
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
	// 2. Our player boards with a real E press: in our bird, which is still on its pad (Danse snapped in with us).
	board.Update(OUR_BIRD, pad.translate);
	facts.ourAboard = true;
	facts.takenOff = board.TakenOff(OUR_BIRD);
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
	// 3. The scene flies it up and away.
	for (float z = 900.0f; z <= 1400.0f; z += 50.0f) {
		board.Update(OUR_BIRD, { 18000.0f, 12000.0f, z });
	}
	facts.takenOff = board.TakenOff(OUR_BIRD);
	CHECK(facts.takenOff);
	CHECK(StandInRideSeat::Choose(facts) == Act::kEnter);
	facts.tries = 1;
	facts.sinceTried = 0s;
	CHECK(StandInRideSeat::Choose(facts) == Act::kWait);
	// 4. The engine has it in a seat: held there all flight.
	facts.inTarget = true;
	facts.seatings = 1;
	facts.tries = 0;
	CHECK(StandInRideSeat::Choose(facts) == Act::kSeated);
	// 5. A save in flight: the stand-in goes before it (DeleteActor stands it up) and a new one is placed after it, riding
	// standing until it is ready, then sent in again: never left in the air.
	Facts again = Ready();
	again.drawn = true;
	again.takenOff = board.TakenOff(OUR_BIRD);
	again.ready = false;
	CHECK(StandInRideSeat::Choose(again) == Act::kRide);
	again.ready = true;
	CHECK(StandInRideSeat::Choose(again) == Act::kEnter);
	// 6. It lands on the Prydwen: whoever gets off first, the stand-in gets up then.
	auto ourOff = facts;
	ourOff.ourAboard = false;
	CHECK(StandInRideSeat::Choose(ourOff) == Act::kStand);
	auto theirOff = facts;
	theirOff.riding = false;
	theirOff.inOurCopy = false;
	CHECK(StandInRideSeat::Choose(theirOff) == Act::kStand);
	// 7. On the deck, our player boards nothing more and the stand-in walks: it is in no seat.
	auto walked = theirOff;
	walked.inTarget = false;
	CHECK(StandInRideSeat::Choose(walked) == Act::kRide);
}

namespace
{
	using StandInRide::Vec;
	using StandInRideSeat::Occupant;

	// In our bird's frame, as the rig read them (2026-11-29): our player on the door gun, the friend on the door gun of
	// theirs (the same spot: each game's quest put its own player there), Danse on a jump seat across the cabin.
	constexpr Vec OUR_GUN{ -210.0f, 34.0f, 2.0f };
	constexpr Vec THEIR_GUN{ -210.0f, 35.0f, 4.0f };
	constexpr Vec DANSE_SEAT{ 60.0f, -20.0f, 30.0f };
	constexpr Vec JUMP_SEAT{ -60.0f, -80.0f, 30.0f };
	constexpr std::uint32_t OUR_MARKER = 2;
	constexpr std::uint32_t DANSE_MARKER = 4;

	std::vector<Occupant> Aboard() { return { { .marker = OUR_MARKER, .local = OUR_GUN }, { .marker = DANSE_MARKER, .local = DANSE_SEAT } }; }
}

TEST("ride seats: the seat a stand-in is given is never our player's own, nor Danse's, by marker or by spot")
{
	const auto aboard = Aboard();
	// Our player's marker, wherever the engine reads it put: ours.
	CHECK(StandInRideSeat::Taken(OUR_MARKER, JUMP_SEAT, aboard));
	CHECK(StandInRideSeat::Taken(DANSE_MARKER, JUMP_SEAT, aboard));
	// No marker read (the rig's door gun read 4294967295 for our player): their spot tells. Sat on ours or Danse's: taken.
	CHECK(StandInRideSeat::Taken(StandInRideSeat::NO_MARKER, THEIR_GUN, aboard));
	CHECK(StandInRideSeat::Taken(StandInRideSeat::NO_MARKER, { DANSE_SEAT.x + 20.0f, DANSE_SEAT.y, DANSE_SEAT.z }, aboard));
	// A free jump seat, by another marker: free.
	CHECK(!StandInRideSeat::Taken(7, JUMP_SEAT, aboard));
	CHECK(!StandInRideSeat::Taken(StandInRideSeat::NO_MARKER, JUMP_SEAT, aboard));
	// Occupants with no marker never match a stand-in's NO_MARKER by marker.
	const std::vector<Occupant> unknown{ { .local = OUR_GUN } };
	CHECK(!StandInRideSeat::Taken(StandInRideSeat::NO_MARKER, JUMP_SEAT, unknown));
	// A broken spot is never taken for free.
	CHECK(StandInRideSeat::Taken(7, { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, aboard));
	// An empty bird: every seat is free.
	CHECK(!StandInRideSeat::Taken(OUR_MARKER, OUR_GUN, std::vector<Occupant>{}));
}

TEST("ride seats: given somebody's seat it gets up at once, is sent in again, and after two such seats rides standing beside us")
{
	auto facts = Seated();
	facts.taken = true;
	CHECK(StandInRideSeat::Reason(facts) == Why::kTaken);
	CHECK(StandInRideSeat::Choose(facts) == Act::kStand);
	// Up again: one clash, sent in once more.
	auto up = Ready();
	up.clashes = 1;
	up.seatings = 1;
	CHECK(StandInRideSeat::Choose(up) == Act::kEnter);
	// A second: not sent in again on this ride.
	up.clashes = StandInRideSeat::MAX_CLASHES;
	CHECK(StandInRideSeat::Reason(up) == Why::kTakenOften);
	CHECK(StandInRideSeat::Choose(up) == Act::kRide);
	// A free seat is kept, whatever the clashes before it.
	auto kept = Seated();
	kept.clashes = 1;
	CHECK(StandInRideSeat::Choose(kept) == Act::kSeated);
}

TEST("ride seats: their spot in our bird is our player's own door gun, so it stands beside us inside the cabin, never in our body")
{
	const auto aboard = Aboard();
	const auto spot = StandInRideSeat::StandSpot(THEIR_GUN, OUR_GUN, aboard);
	// Not their spot (ours), not inside our body, not at Danse's, and a step from us: beside us.
	CHECK(StandInRide::Distance(spot, OUR_GUN) > StandInRideSeat::CLASH);
	CHECK(StandInRide::Distance(spot, OUR_GUN) <= 2.0f * StandInRideSeat::BESIDE + 0.01f);
	CHECK(!StandInRideSeat::Clashes(spot, aboard));
	CHECK(spot.z == OUR_GUN.z);  // on our floor
	// A step in toward the bird's middle (its frame's upright axis), not out of the door: nearer the middle than we are.
	CHECK(std::hypot(spot.x, spot.y) < std::hypot(OUR_GUN.x, OUR_GUN.y));
	// Their spot free (they sit on a jump seat in theirs): there.
	CHECK(StandInRideSeat::StandSpot(JUMP_SEAT, OUR_GUN, aboard) == JUMP_SEAT);
	// Somebody where the first step would be: the next spot nobody holds.
	const auto stepIn = StandInRideSeat::StandSpot(THEIR_GUN, OUR_GUN, std::vector<Occupant>{ { .local = OUR_GUN } });
	auto       crowded = aboard;
	crowded.push_back({ .local = stepIn });
	const auto next = StandInRideSeat::StandSpot(THEIR_GUN, OUR_GUN, crowded);
	CHECK(!StandInRideSeat::Clashes(next, crowded));
	CHECK(StandInRide::Distance(next, OUR_GUN) > StandInRideSeat::CLASH);
	// Everybody everywhere: two steps in, still never our own spot.
	std::vector<Occupant> packed = aboard;
	for (float x = -400.0f; x <= 400.0f; x += 20.0f) {
		for (float y = -400.0f; y <= 400.0f; y += 20.0f) {
			packed.push_back({ .local = { x, y, OUR_GUN.z } });
		}
	}
	const auto last = StandInRideSeat::StandSpot(THEIR_GUN, OUR_GUN, packed);
	CHECK(std::abs(StandInRide::Distance(last, OUR_GUN) - 2.0f * StandInRideSeat::BESIDE) < 0.01f);
	// Our player at the bird's very middle: a step along a fixed way, still off us.
	CHECK(StandInRide::Distance(StandInRideSeat::StandSpot({}, {}, std::vector<Occupant>{ { .local = {} } }), {}) > StandInRideSeat::CLASH);
}

TEST("ride seats: a seated stand-in is kept seated through a moment its ride does not find the bird, and stood up if the miss lasts")
{
	using StandInRideSeat::Miss;
	// Seated in the bird our player rides; for an update its ride does not find it (an alias refilled, a frame of unusable
	// 3D, their status naming nothing): without the bridge the engine's seat is another actor's to Choose, and it stands.
	auto missed = Ready();
	missed.inOther = true;
	CHECK(StandInRideSeat::Choose(missed) == Act::kStand);
	// Bridged, the update sees the bird it sits in as found: it stays seated, nothing spent.
	const Miss moment{ .seated = true, .ourRide = true, .sameRide = true, .missedFor = 0ms };
	CHECK(StandInRideSeat::Bridge(moment));
	CHECK(StandInRideSeat::Choose(Seated()) == Act::kSeated);
	auto late = moment;
	late.missedFor = StandInRideSeat::MISS_GRACE - 1ms;
	CHECK(StandInRideSeat::Bridge(late));
	// A miss that lasts MISS_GRACE: not bridged, it gets up.
	late.missedFor = StandInRideSeat::MISS_GRACE;
	CHECK(!StandInRideSeat::Bridge(late));
	// Our player got off that bird, their ride is another one now, or it was not sitting: no bridge.
	auto off = moment;
	off.ourRide = false;
	CHECK(!StandInRideSeat::Bridge(off));
	auto other = moment;
	other.sameRide = false;
	CHECK(!StandInRideSeat::Bridge(other));
	auto entering = moment;
	entering.seated = false;
	CHECK(!StandInRideSeat::Bridge(entering));
	// Bridged, every other rule still stands it up: a loading screen, power armor, down (never a drawn weapon: the seat's).
	auto loading = Seated();
	loading.loading = true;
	CHECK(StandInRideSeat::Choose(loading) == Act::kStand);
	auto down = Seated();
	down.down = true;
	CHECK(StandInRideSeat::Choose(down) == Act::kStand);
	auto armor = Seated();
	armor.armor = true;
	CHECK(StandInRideSeat::Choose(armor) == Act::kStand);
}

TEST("ride seats: a seating is counted as it starts sitting, never for the seat the engine still reports after it stood up")
{
	StandInRideSeat::Seatings seatings;
	// Snapped in: in the seat a frame before the engine has it sitting; then sitting, for many updates: one seating.
	CHECK(!seatings.Update(true, false));
	CHECK(seatings.Update(true, true));
	for (int i = 0; i < 10; ++i) {
		CHECK(!seatings.Update(true, true));
	}
	CHECK(seatings.count == 1);
	CHECK(seatings.sitting);
	// Stood up (somebody's seat): the engine still reports the seat, sitting, for a frame or two. No new seating.
	seatings.Stood();
	CHECK(!seatings.sitting);
	CHECK(seatings.leaving);
	CHECK(!seatings.Update(true, true));
	CHECK(!seatings.Update(true, true));
	CHECK(seatings.count == 1);
	// Out of the seat at last; snapped in again: the second seating.
	CHECK(!seatings.Update(false, false));
	CHECK(!seatings.leaving);
	CHECK(!seatings.Update(true, false));
	CHECK(seatings.Update(true, true));
	CHECK(seatings.count == 2);
	// Its sit state flickering while it sits is still the one seating.
	CHECK(!seatings.Update(true, false));
	CHECK(!seatings.Update(true, true));
	CHECK(seatings.count == 2);
	// So MAX_SEATINGS real seatings are needed before Choose stops sending it in: phantoms never count toward them.
	auto facts = Ready();
	facts.seatings = seatings.count;
	CHECK(StandInRideSeat::Choose(facts) == Act::kEnter);
}

TEST("ride seats: the beside-us line is said again only when somebody aboard comes, goes or moves, or the spot moves, 16 units")
{
	const auto aboard = Aboard();
	const Vec  spot{ -150.0f, 30.0f, 2.0f };
	// A unit or two each frame in flight: not said again.
	auto drift = aboard;
	drift[0].local.x += 2.0f;
	CHECK(!StandInRideSeat::LogMoved(Vec{ spot.x + 1.0f, spot.y, spot.z }, drift, spot, aboard));
	CHECK(!StandInRideSeat::LogMoved(spot, aboard, spot, aboard));
	// The spot, or somebody aboard, moved more than LOG_MOVE.
	CHECK(StandInRideSeat::LogMoved(Vec{ spot.x + StandInRideSeat::LOG_MOVE + 1.0f, spot.y, spot.z }, aboard, spot, aboard));
	auto moved = aboard;
	moved[1].local.y += StandInRideSeat::LOG_MOVE + 1.0f;
	CHECK(StandInRideSeat::LogMoved(spot, moved, spot, aboard));
	// Somebody came, or went, or sits at another marker.
	auto more = aboard;
	more.push_back({ .local = JUMP_SEAT });
	CHECK(StandInRideSeat::LogMoved(spot, more, spot, aboard));
	CHECK(StandInRideSeat::LogMoved(spot, aboard, spot, more));
	auto remarked = aboard;
	remarked[0].marker = 7;
	CHECK(StandInRideSeat::LogMoved(spot, remarked, spot, aboard));
	// A broken spot is said.
	CHECK(StandInRideSeat::LogMoved(Vec{ std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, aboard, spot, aboard));
}

namespace
{
	using StandInRideSeat::Lent;
	using StandInRideSeat::SeatKeys;
	using StandInRideSeat::Where;

	constexpr std::uint32_t STAND_IN = 0xFF003A10;      // a friend's stand-in
	constexpr std::uint32_t NEW_STAND_IN = 0xFF003A42;  // the one placed again after a load

	// Seat 0 (the companions' passenger seat) given to STAND_IN in our bird, as UpdateRideSeat's kEnter gives it.
	SeatKeys GivenPassenger()
	{
		SeatKeys keys;
		keys.given = Lent{ .actor = STAND_IN, .seat = 0, .vehicle = OUR_BIRD };
		return keys;
	}

	// Every owed keyword's stand-in is a_where.
	std::vector<Lent> SettleAll(SeatKeys& a_keys, Where a_where)
	{
		return a_keys.Settle([a_where](std::uint32_t) { return a_where; });
	}

	// The seats in a_vehicle no other stand-in may be given while these keys are out.
	StandInRideSeat::SeatMask Lents(const SeatKeys& a_keys, std::uint32_t a_vehicle)
	{
		std::vector<StandInRideSeat::Given> given;
		a_keys.AddTo(given);
		return StandInRideSeat::SeatsGiven(given, a_vehicle);
	}
}

TEST("ride seats: a seat keyword is taken off only a stand-in out of every bird, never from under a seated rider")
{
	// Taken back while in a bird (seated, or getting out): owed, not taken off. Gone: dropped.
	for (const auto where : { Where::kInBird, Where::kOut, Where::kGone }) {
		auto       keys = GivenPassenger();
		const auto now = keys.TakeBack(where);
		CHECK(now.has_value() == (where == Where::kOut));
		CHECK(!keys.given.has_value());
		CHECK(keys.owed.size() == (where == Where::kInBird ? 1u : 0u));
	}
	// Nothing given: nothing to take back, nothing owed.
	SeatKeys none;
	CHECK(!none.TakeBack(Where::kOut).has_value());
	CHECK(!none.TakeBack(Where::kInBird).has_value());
	CHECK(none.owed.empty());
	// Owed ones are taken off each as its own stand-in is out; a gone one is dropped, never taken off; one in a bird stays.
	SeatKeys keys;
	keys.owed = { { .actor = 1, .seat = 0, .vehicle = OUR_BIRD }, { .actor = 2, .seat = 1, .vehicle = OUR_BIRD }, { .actor = 3, .seat = 2, .vehicle = OTHER_BIRD } };
	const auto off = keys.Settle([](std::uint32_t a_actor) { return a_actor == 1 ? Where::kInBird : a_actor == 2 ? Where::kOut : Where::kGone; });
	CHECK(off.size() == 1 && off[0].actor == 2 && off[0].seat == 1);
	CHECK(keys.owed.size() == 1 && keys.owed[0].actor == 1);
	CHECK(SettleAll(keys, Where::kInBird).empty());
	CHECK(keys.owed.size() == 1);
	CHECK(SettleAll(keys, Where::kOut).size() == 1);
	CHECK(keys.owed.empty());
}

TEST("ride seats: a seat stays its stand-in's while it sits in it; given in another bird, or held by somebody, it is taken back")
{
	const Lent given{ .actor = STAND_IN, .seat = 0, .vehicle = OUR_BIRD };
	// Sitting in our copy's seat: never moved, whoever is said to hold it.
	CHECK(!StandInRideSeat::Moved(given, OUR_BIRD, PASSENGER | GUNNER, true));
	CHECK(!StandInRideSeat::Moved(given, 0, 0, true));
	// On its way in, the seat still free in the same bird: kept.
	CHECK(!StandInRideSeat::Moved(given, OUR_BIRD, GUNNER | PILOT, false));
	// Another bird, none (their ride ended, our player got off), or somebody holds it now.
	CHECK(StandInRideSeat::Moved(given, OTHER_BIRD, 0, false));
	CHECK(StandInRideSeat::Moved(given, 0, 0, false));
	CHECK(StandInRideSeat::Moved(given, OUR_BIRD, PASSENGER, false));
}

TEST("ride seats: the friend gets off first: their stand-in's seat keyword stays on it until it is out of our bird")
{
	auto keys = GivenPassenger();
	// Seated in the bird our player rides: kept.
	CHECK(StandInRideSeat::Choose(Seated()) == Act::kSeated);
	CHECK(!StandInRideSeat::Moved(*keys.given, OUR_BIRD, GUNNER | PILOT, true));
	// They got off; for MISS_GRACE the bridge has its ride still in our bird: kept, seated.
	CHECK(StandInRideSeat::Bridge({ .seated = true, .ourRide = true, .sameRide = true, .missedFor = 500ms }));
	CHECK(!StandInRideSeat::Moved(*keys.given, OUR_BIRD, GUNNER | PILOT, true));
	// The grace spent: its ride is in no bird of ours, while the engine still has it in our bird's seat (another actor's to
	// Choose). The seat moved, so it is taken back: owed, not taken off from under it.
	CHECK(!StandInRideSeat::Bridge({ .seated = true, .ourRide = true, .sameRide = true, .missedFor = StandInRideSeat::MISS_GRACE }));
	CHECK(StandInRideSeat::Moved(*keys.given, 0, GUNNER | PILOT, false));
	CHECK(!keys.TakeBack(Where::kInBird).has_value());
	CHECK(keys.owed.size() == 1);
	// Choose stands it up, and it gets out a frame or more later: still owed, its seat still nobody else's.
	auto gotOff = Ready();
	gotOff.riding = false;
	gotOff.inOther = true;
	CHECK(StandInRideSeat::Choose(gotOff) == Act::kStand);
	CHECK(!keys.TakeBack(Where::kInBird).has_value());  // kStand takes back nothing more
	CHECK(SettleAll(keys, Where::kInBird).empty());
	CHECK(Lents(keys, OUR_BIRD) == PASSENGER);
	CHECK(StandInRideSeat::FreeSeat(static_cast<StandInRideSeat::SeatMask>(GUNNER | PILOT | Lents(keys, OUR_BIRD))) == std::optional<std::size_t>{ 1 });
	// Out of the bird: taken off it now.
	const auto off = SettleAll(keys, Where::kOut);
	CHECK(off.size() == 1 && off[0].actor == STAND_IN && off[0].seat == 0);
	CHECK(keys.owed.empty() && !keys.given.has_value());
	CHECK(Lents(keys, OUR_BIRD) == 0);
}

TEST("ride seats: our player already off: the friend getting off has their stand-in's seat keyword kept until it is out")
{
	// Our player off the bird first: their stand-in, still seated there, is stood up at once.
	auto keys = GivenPassenger();
	auto ourOff = Seated();
	ourOff.ourAboard = false;
	CHECK(StandInRideSeat::Choose(ourOff) == Act::kStand);
	CHECK(!keys.TakeBack(Where::kInBird).has_value());  // kStand: owed while it gets out
	CHECK(keys.owed.size() == 1);
	// The friend then gets off too: no bridge with our player off, so its ride is in none of ours at once while it is
	// still getting out. Kept until it is out.
	CHECK(!StandInRideSeat::Bridge({ .seated = true, .ourRide = false, .sameRide = true, .missedFor = 0ms }));
	CHECK(SettleAll(keys, Where::kInBird).empty());
	CHECK(keys.owed.size() == 1);
	CHECK(SettleAll(keys, Where::kOut).size() == 1);
	CHECK(keys.owed.empty());

	// Still seated as its ride names nothing at once (our player already off, so never bridged): the seat moved (none),
	// owed, not taken off.
	auto both = GivenPassenger();
	CHECK(StandInRideSeat::Moved(*both.given, 0, 0, false));
	CHECK(!both.TakeBack(Where::kInBird).has_value());
	CHECK(both.owed.size() == 1);
	CHECK(SettleAll(both, Where::kOut).size() == 1);
}

TEST("ride seats: a loading screen while seated stands it up and forgets its seat, and its keyword stays until it is out")
{
	auto keys = GivenPassenger();
	auto loading = Seated();
	loading.loading = true;
	CHECK(StandInRideSeat::Choose(loading) == Act::kStand);
	// StandUp, then ForgetRideSeat in the same frame: still seated, so owed, not taken off.
	CHECK(!keys.TakeBack(Where::kInBird).has_value());
	CHECK(keys.owed.size() == 1 && keys.owed[0].actor == STAND_IN);
	// The next update forgets the seat again (its stand-in no longer the one the seat was for): the owed one survives.
	CHECK(!keys.TakeBack(Where::kInBird).has_value());
	CHECK(keys.owed.size() == 1);
	// A stand-in placed again is not given the seat the old one still sits in.
	CHECK(StandInRideSeat::FreeSeat(static_cast<StandInRideSeat::SeatMask>(GUNNER | PILOT | Lents(keys, OUR_BIRD))) == std::optional<std::size_t>{ 1 });
	keys.given = Lent{ .actor = NEW_STAND_IN, .seat = 1, .vehicle = OUR_BIRD };
	CHECK(Lents(keys, OUR_BIRD) == (PASSENGER | SLOT2));
	// Still being let out: kept. Out: taken off the old stand-in only; the new one keeps its own.
	CHECK(SettleAll(keys, Where::kInBird).empty());
	const auto off = keys.Settle([](std::uint32_t a_actor) { return a_actor == STAND_IN ? Where::kOut : Where::kInBird; });
	CHECK(off.size() == 1 && off[0].actor == STAND_IN && off[0].seat == 0);
	CHECK(keys.owed.empty() && keys.given && keys.given->actor == NEW_STAND_IN);
}

TEST("ride seats: a stand-in deleted while seated has nothing taken off it: its keyword goes with its reference")
{
	auto keys = GivenPassenger();
	keys.owed.push_back({ .actor = STAND_IN, .seat = 2, .vehicle = OTHER_BIRD });
	keys.Drop();
	CHECK(!keys.given.has_value() && keys.owed.empty());
	// So the ForgetRideSeat that follows takes nothing back.
	CHECK(!keys.TakeBack(Where::kOut).has_value());
	CHECK(SettleAll(keys, Where::kOut).empty());
	// A stand-in gone before it was out of the bird: its owed keyword dropped, never taken off.
	auto gone = GivenPassenger();
	CHECK(!gone.TakeBack(Where::kInBird).has_value());
	CHECK(SettleAll(gone, Where::kGone).empty());
	CHECK(gone.owed.empty());
}
