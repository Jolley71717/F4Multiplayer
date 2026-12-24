// How fast a clock other than the host's game's may move the session's on (common/ClockPace.h): a sleep's pace, never days
// at once.

#include "Test.h"

#include "ClockPace.h"

#include <cmath>

using namespace std::chrono_literals;
using ClockPace::Pace;

namespace
{
	const auto T0 = ClockPace::Clock::time_point{} + 1h;

	// A game's clock: its day count goes with the hour (GameDaysPassed = midnights passed + hour / 24).
	Protocol::WorldTime At(double a_days)
	{
		Protocol::WorldTime time;
		time.daysPassed = static_cast<float>(a_days);
		time.gameHour = static_cast<float>(std::fmod(a_days, 1.0) * 24.0);
		time.worldspace = 0x3C;
		time.weather = 0x1234;
		time.outgoing = 0x5678;
		time.transition = 0.25f;
		time.region = 0x9ABC;
		time.x = 1024.0f;
		time.y = -2048.0f;
		return time;
	}

	bool Same(float a_a, double a_b) { return std::fabs(a_a - a_b) < 1e-3; }
}

TEST("clock pace: a follower moves as far forward as the day count says, or lines up the hour")
{
	CHECK(Same(static_cast<float>(ClockPace::Forward(At(3.25), At(3.5))), 6.0));
	CHECK(Same(static_cast<float>(ClockPace::Forward(At(3.25), At(4.25))), 24.0));
	CHECK(Same(static_cast<float>(ClockPace::Forward(At(3.5), At(3.25))), 0.0));  // back: free
	// Days past what a follower goes by: it lines up the hour alone.
	CHECK(Same(static_cast<float>(ClockPace::Forward(At(3.25), At(30.5))), 6.0));
	// An hour that doesn't go with the day count is lined up as an hour.
	auto odd = At(3.25);
	odd.gameHour = 18.0f;
	CHECK(Same(static_cast<float>(ClockPace::Forward(At(3.25), odd)), 12.0));
}

TEST("clock pace: play's own pace and a night's sleep pass as they are")
{
	Pace pace;
	auto now = T0;
	double days = 3.25;
	const auto first = pace.Take(1, At(days), now);
	CHECK(Same(first.daysPassed, days));
	// An hour of play: the game's own pace, reported every five seconds.
	for (int i = 0; i < 36; ++i) {
		now += 5s;
		days += 100.0 / 86400.0;
		CHECK(Same(pace.Take(1, At(days), now).daysPassed, days));
	}
	// A night's sleep, then another day's.
	days += 8.0 / 24.0;
	CHECK(Same(pace.Take(1, At(days), now).daysPassed, days));
	days += 1.0;
	CHECK(Same(pace.Take(1, At(days), now).daysPassed, days));
	CHECK(pace.Clamped() == 0);
}

TEST("clock pace: days ahead are passed on only as far as the budget goes, then at its refill")
{
	Pace pace;
	CHECK(Same(pace.Take(1, At(3.25), T0).daysPassed, 3.25));
	// Six days in moments, two at a time (a follower goes by its day count up to three): the burst is a week.
	CHECK(Same(pace.Take(1, At(5.25), T0).daysPassed, 5.25));
	CHECK(Same(pace.Take(1, At(7.25), T0).daysPassed, 7.25));
	CHECK(Same(pace.Take(1, At(9.25), T0).daysPassed, 9.25));
	// Two more: one day is left, so the session's clock goes that far (its weather goes on).
	auto next = pace.Take(1, At(11.25), T0);
	CHECK(Same(next.daysPassed, 10.25));
	CHECK(Same(next.gameHour, 6.0));
	CHECK(next.weather == 0x1234);
	CHECK(next.outgoing == 0x5678);  // and the change of it under way
	CHECK(next.transition == 0.25f);
	CHECK(next.region == 0x9ABC);  // and where the sender stood
	CHECK(next.x == 1024.0f);
	CHECK(next.y == -2048.0f);
	CHECK(pace.Clamped() == 1);
	// Five minutes on: half a day of it.
	next = pace.Take(1, At(11.25), T0 + 5min);
	CHECK(Same(next.daysPassed, 10.75));
	CHECK(Same(next.gameHour, 18.0));
	// A few minutes more: the rest.
	next = pace.Take(1, At(11.25), T0 + 11min);
	CHECK(Same(next.daysPassed, 11.25));
	CHECK(pace.Clamped() == 2);
}

TEST("clock pace: hours that skip around the clock pay for every step forward")
{
	Pace pace;
	const auto base = At(3.25);
	auto       prev = pace.Take(1, base, T0);
	double     moved = 0.0;
	for (int i = 0; i < 20; ++i) {
		auto odd = base;
		odd.gameHour = i % 2 == 0 ? 18.0f : 6.0f;  // the day count never moves; the hour goes on 12 hours each time
		const auto out = pace.Take(1, odd, T0);
		moved += ClockPace::Forward(prev, out);
		prev = out;
	}
	CHECK(moved <= ClockPace::BURST_HOURS + 1e-6);  // four such steps, then none
	CHECK(pace.Clamped() > 0);
}

TEST("clock pace: the host's own clock costs nothing, and a new keeper's is measured from it")
{
	Pace pace;
	pace.Took(1, At(3.25));
	pace.Took(1, At(10.25));
	CHECK(pace.Budget() == ClockPace::BURST_HOURS);
	// The host's game goes; the next keeper's game has its own day count, and lines up the hour only.
	const auto out = pace.Take(2, At(40.5), T0);
	CHECK(Same(out.daysPassed, 40.5));
	CHECK(Same(static_cast<float>(pace.Budget()), ClockPace::BURST_HOURS - 6.0));
}
