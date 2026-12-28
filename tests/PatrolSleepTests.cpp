#include "Test.h"

#include "game/PatrolSleep.h"

#include <limits>

using PatrolSleep::MOST_SECONDS;
using PatrolSleep::Seconds;

namespace
{
	// What the game asks for in one sleep step (a quarter hour) at a TimeScale.
	float Step(float a_timeScale) { return 900.0f / a_timeScale; }
}

TEST("patrol sleep: a sleep at the usual clock is left as the game has it")
{
	CHECK(Seconds(true, Step(20.0f)) == 45.0f);
	CHECK(Seconds(true, Step(6.0f)) == 150.0f);
	CHECK(Seconds(true, 0.0f) == 0.0f);
}

TEST("patrol sleep: a slowed clock's step is capped, well under the 1023 holds an NPC's count can take")
{
	CHECK(Seconds(true, Step(1.0f)) == MOST_SECONDS);
	CHECK(Seconds(true, Step(0.1f)) == MOST_SECONDS);
	CHECK(MOST_SECONDS * 2.0f < 1023.0f);  // even at two legs a second
}

TEST("patrol sleep: a stopped clock never gives the patrol a time it can't use up")
{
	CHECK(Seconds(true, std::numeric_limits<float>::infinity()) == MOST_SECONDS);
	CHECK(Seconds(true, std::numeric_limits<float>::quiet_NaN()) == 0.0f);
}

TEST("patrol sleep: awake, nothing changes")
{
	CHECK(Seconds(false, 9000.0f) == 9000.0f);
	CHECK(Seconds(false, 45.0f) == 45.0f);
}
