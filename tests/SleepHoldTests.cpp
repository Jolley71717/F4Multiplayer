#include "Test.h"

#include "game/ClockMath.h"
#include "game/SleepHold.h"

namespace
{
	using namespace std::chrono_literals;

	const SleepHold::Clock::time_point START{ std::chrono::hours{ 1 } };

	const auto BUSY = [] { return true; };
	const auto DONE = [] { return false; };
}

TEST("sleep hold: a friend awake isn't held")
{
	SleepHold::Hold hold;
	CHECK(!hold.Update(false, START, BUSY));
	CHECK(!hold.Update(false, START + 1h, BUSY));
}

TEST("sleep hold: held through the sleep and until the scripts have heard of its end")
{
	SleepHold::Hold hold;
	CHECK(hold.Update(true, START, DONE));
	CHECK(hold.Update(true, START + 8s, DONE));
	CHECK(hold.Update(false, START + 9s, DONE));
	CHECK(hold.Update(false, START + 9s + SleepHold::SETTLE - 1ms, DONE));
	CHECK(!hold.Update(false, START + 9s + SleepHold::SETTLE, DONE));
	CHECK(!hold.Update(false, START + 1h, BUSY));
}

TEST("sleep hold: Survival's script is waited for, and let go the moment it is done")
{
	SleepHold::Hold hold;
	CHECK(hold.Update(true, START, BUSY));
	CHECK(hold.Update(false, START + 8s, BUSY));
	CHECK(hold.Update(false, START + 18s, BUSY));
	CHECK(!hold.Update(false, START + 19s, DONE));
}

TEST("sleep hold: a script that never says it is done doesn't hold the clock for good")
{
	SleepHold::Hold hold;
	CHECK(hold.Update(true, START, BUSY));
	CHECK(hold.Update(false, START + 8s, BUSY));
	CHECK(hold.Update(false, START + 8s + SleepHold::LONGEST_SCRIPT - 1ms, BUSY));
	CHECK(!hold.Update(false, START + 8s + SleepHold::LONGEST_SCRIPT, BUSY));
	CHECK(!hold.Update(false, START + 1h, BUSY));
}

TEST("sleep hold: a sleep that never ends doesn't hold the clock for good, and the next one is held again")
{
	SleepHold::Hold hold;
	CHECK(hold.Update(true, START, BUSY));
	CHECK(hold.Update(true, START + SleepHold::LONGEST_SLEEP - 1ms, BUSY));
	CHECK(!hold.Update(true, START + SleepHold::LONGEST_SLEEP, BUSY));
	CHECK(!hold.Update(true, START + SleepHold::LONGEST_SLEEP + 1s, BUSY));
	CHECK(!hold.Update(false, START + 1h, BUSY));
	CHECK(hold.Update(true, START + 2h, BUSY));
}

TEST("sleep hold: a second sleep right after the first has its own time")
{
	SleepHold::Hold hold;
	CHECK(hold.Update(true, START, DONE));
	CHECK(hold.Update(true, START + 2min, DONE));
	CHECK(hold.Update(false, START + 2min + 1s, DONE));
	CHECK(hold.Update(true, START + 2min + 2s, DONE));
	CHECK(hold.Update(true, START + 4min, DONE));
	CHECK(hold.Update(false, START + 4min + 1s, DONE));
	CHECK(hold.Update(false, START + 4min + 3s, DONE));
	CHECK(!hold.Update(false, START + 4min + 4s, DONE));
}

TEST("sleep hold: a load ends it")
{
	SleepHold::Hold hold;
	CHECK(hold.Update(true, START, BUSY));
	hold.Clear();
	CHECK(!hold.Update(false, START + 1s, BUSY));
}

TEST("clock: a day or more ahead is lined up anew, less waits for the host's midnight")
{
	CHECK(ClockMath::DaysAhead(-24.0));
	CHECK(ClockMath::DaysAhead(-40.0));
	CHECK(!ClockMath::DaysAhead(-23.9));
	CHECK(!ClockMath::DaysAhead(-8.0));
	CHECK(!ClockMath::DaysAhead(30.0));
}
