// When a dressed stand-in is told to the game as loaded again (game/StandInLoaded.h). It goes out once for each dressing,
// as soon as its biped holds the clothes or after StandInLoaded::SETTLE_WAIT when it never does, and never without 3D.

#include "Test.h"

#include "game/StandInLoaded.h"

namespace
{
	using StandInLoaded::Clock;
	using namespace std::chrono_literals;

	const Clock::time_point T0 = Clock::time_point{} + 100s;

	constexpr std::uint32_t SUIT = 0x0001EED7;   // a Vault 111 jumpsuit
	constexpr std::uint32_t HEELS = 0x01000F99;  // shoes from a mod
}

TEST("StandInLoaded: a stand-in never dressed is not told")
{
	StandInLoaded::State state;
	CHECK(!StandInLoaded::Pending(state));
	CHECK(!StandInLoaded::Due(state, true, true, T0));
}

TEST("StandInLoaded: dressed, it is told as soon as its biped holds the clothes, and once")
{
	StandInLoaded::State state;
	StandInLoaded::Dressed(state, T0, { SUIT }, true);
	CHECK(StandInLoaded::Pending(state));
	CHECK(!StandInLoaded::Due(state, true, false, T0 + 100ms));  // the models are not in its biped yet
	CHECK(StandInLoaded::Due(state, true, true, T0 + 200ms));
	CHECK(!StandInLoaded::Pending(state));
	CHECK(!StandInLoaded::Due(state, true, true, T0 + 300ms));
}

TEST("StandInLoaded: a biped that never holds the clothes is told after the settle wait")
{
	StandInLoaded::State state;
	StandInLoaded::Dressed(state, T0, { SUIT }, true);
	CHECK(!StandInLoaded::Due(state, true, false, T0 + StandInLoaded::SETTLE_WAIT - 1ms));
	CHECK(StandInLoaded::Due(state, true, false, T0 + StandInLoaded::SETTLE_WAIT));
}

TEST("StandInLoaded: without 3D it waits, however long, and is told once its 3D is there")
{
	StandInLoaded::State state;
	StandInLoaded::Dressed(state, T0, { SUIT }, true);
	CHECK(!StandInLoaded::Due(state, false, true, T0 + 1s));
	CHECK(!StandInLoaded::Due(state, false, false, T0 + 10s));
	CHECK(StandInLoaded::Due(state, true, true, T0 + 11s));
}

TEST("StandInLoaded: a dressing landing before the last was told starts the wait again, and both are told once")
{
	StandInLoaded::State state;
	StandInLoaded::Dressed(state, T0, { SUIT }, true);
	StandInLoaded::Dressed(state, T0 + 2s, { SUIT }, true);
	CHECK(!StandInLoaded::Due(state, true, false, T0 + StandInLoaded::SETTLE_WAIT));  // only 1 s since the second
	CHECK(StandInLoaded::Due(state, true, false, T0 + 2s + StandInLoaded::SETTLE_WAIT));
	CHECK(!StandInLoaded::Pending(state));
}

TEST("StandInLoaded: a change put on after it was told is told again")
{
	StandInLoaded::State state;
	StandInLoaded::Dressed(state, T0, { SUIT }, true);
	CHECK(StandInLoaded::Due(state, true, true, T0));
	StandInLoaded::Dressed(state, T0 + 30s, { SUIT, HEELS }, false);  // they put their heels on
	CHECK(StandInLoaded::Pending(state));
	CHECK(StandInLoaded::Due(state, true, true, T0 + 30s + 50ms));
}

TEST("StandInLoaded: a change of gun alone, its armor the same, is not told again")
{
	StandInLoaded::State state;
	StandInLoaded::Dressed(state, T0, { SUIT }, true);
	CHECK(StandInLoaded::Due(state, true, true, T0));
	StandInLoaded::Dressed(state, T0 + 10s, { SUIT }, false);  // they drew another gun
	CHECK(!StandInLoaded::Pending(state));
}

TEST("StandInLoaded: a fresh dressing is told even in the same armor as the last")
{
	StandInLoaded::State state;
	StandInLoaded::Dressed(state, T0, { SUIT }, true);
	CHECK(StandInLoaded::Due(state, true, true, T0));
	StandInLoaded::Dressed(state, T0 + 60s, { SUIT }, true);  // the stand-in was placed again and dressed afresh
	CHECK(StandInLoaded::Pending(state));
}
