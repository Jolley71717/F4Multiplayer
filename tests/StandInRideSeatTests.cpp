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
	// is ready, their gun is long put away, and no snap was tried yet.
	Facts Ready()
	{
		Facts facts;
		facts.riding = true;
		facts.inOurCopy = true;
		facts.ourAboard = true;
		facts.takenOff = true;
		facts.ready = true;
		facts.holstered = 10s;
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
		{ "their gun is drawn (the door gun)", [](Facts& a_facts) { a_facts.drawn = true; }, Why::kDrawn },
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

TEST("ride seats: a seated stand-in stays put whatever is only asked of a way in (taken off, ready, holstered long, the tries and seatings)")
{
	auto seated = Seated();
	seated.takenOff = false;  // a bird that lands with them aboard keeps them sitting until somebody gets off
	seated.ready = false;
	seated.holstered = 0s;
	seated.tries = StandInRideSeat::MAX_TRIES;
	seated.sinceTried = 1h;
	seated.seatings = StandInRideSeat::MAX_SEATINGS;
	CHECK(StandInRideSeat::Choose(seated) == Act::kSeated);
}

TEST("ride seats: their gun put away, it sits again after three seconds; a friend drawing all flight has it seated three times at most")
{
	auto facts = Ready();
	facts.holstered = 1s;
	CHECK(StandInRideSeat::Choose(facts) == Act::kRide);
	CHECK(StandInRideSeat::Reason(facts) == Why::kDrawn);
	facts.holstered = StandInRideSeat::HOLSTERED_FOR;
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

TEST("ride seats: Choose and Reason agree on every combination of the facts")
{
	int combos = 0;
	for (int bits = 0; bits < (1 << 14); ++bits) {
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
		facts.holstered = (bits & 512) != 0 ? 10s : 0s;
		facts.inTarget = (bits & 1024) != 0;
		facts.inOther = (bits & 2048) != 0 && !facts.inTarget;
		facts.gaveUp = (bits & 4096) != 0;
		facts.tries = (bits & 8192) != 0 ? StandInRideSeat::MAX_TRIES : 0;
		facts.sinceTried = 1h;
		const auto act = StandInRideSeat::Choose(facts);
		const auto why = StandInRideSeat::Reason(facts);
		const bool in = facts.inTarget || facts.inOther;
		CHECK((act == Act::kSeated) == (in && why == Why::kSeated));
		CHECK((act == Act::kStand) == (in && why != Why::kSeated));
		CHECK((act == Act::kEnter || act == Act::kWait) == (!in && why == Why::kSeated));
		CHECK((act == Act::kRide) == (!in && why != Why::kSeated));
		// Never sent in, nor kept, without both riding the very bird in our copy, outside a loading screen, out of armor.
		if (act == Act::kEnter || act == Act::kSeated) {
			CHECK(facts.riding && facts.inOurCopy && facts.ourAboard && !facts.loading && !facts.armor && !facts.down && !facts.drawn && !facts.inOther);
		}
		// Sent in only once the bird flew.
		if (act == Act::kEnter) {
			CHECK(facts.takenOff && facts.ready);
		}
		CHECK(StandInRideSeat::WhyText(why)[0] != '?');
		++combos;
	}
	CHECK(combos == 1 << 14);
}

// The maintainer's case: both players ride Shadow of Steel's vertibird (Danse's, from Cambridge Police Station to the
// Prydwen), each game flying its own (the quest's alias made it), and each sees the other seated in theirs. Played out
// update by update in the friend's game, from the rider's boarding to the landing.
TEST("ride seats: Shadow of Steel: the friend boards first, our player boards, the bird flies, the stand-in sits, and gets up at the Prydwen")
{
	StandInRideSeat::Board board;
	const StandInRide::Frame pad{ .translate = { 18000.0f, 12000.0f, 900.0f } };
	auto facts = Ready();
	facts.holstered = 1h;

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
	again.holstered = 1h;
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
