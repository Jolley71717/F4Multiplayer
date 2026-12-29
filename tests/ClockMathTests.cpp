#include "Test.h"

#include "game/ClockMath.h"

TEST("clock: the hour gap is the shortest way round the clock")
{
	CHECK(std::abs(ClockMath::HourGap(12.0, 9.0) - 3.0) < 1e-9);
	CHECK(std::abs(ClockMath::HourGap(9.0, 12.0) + 3.0) < 1e-9);
	CHECK(std::abs(ClockMath::HourGap(1.0, 23.0) - 2.0) < 1e-9);
	CHECK(std::abs(ClockMath::HourGap(23.0, 1.0) + 2.0) < 1e-9);
	CHECK(std::abs(ClockMath::HourGap(10.0, 10.0)) < 1e-9);
}

TEST("clock: lining up moves forward, or back within the day")
{
	CHECK(std::abs(ClockMath::LineUp(12.0, 9.0) - 3.0) < 1e-9);   // forward 3
	CHECK(std::abs(ClockMath::LineUp(9.0, 12.0) + 3.0) < 1e-9);   // back 3, same day
	CHECK(std::abs(ClockMath::LineUp(23.0, 1.0) - 22.0) < 1e-9);  // never back across midnight: forward 22
}

namespace
{
	// The hour as the game's clock tick leaves it (+C1F3D0), and whether it started a new day.
	bool Tick(float& a_hour, float a_seconds, float a_timeScale)
	{
		a_hour = a_seconds * a_timeScale * 0.00027777778f + a_hour;
		const bool rolled = a_hour > ClockMath::MIDNIGHT;
		if (rolled) {
			a_hour -= 24.0f;
		}
		return rolled;
	}
}

TEST("clock: a game whose time a mod froze never leaves 23:59 by itself, and one put past midnight rolls over at once")
{
	constexpr float FRAME = 1.0f / 60.0f;
	constexpr float FROZEN = 0.1f;  // Workshop Plus's frozen time

	float hour = 23.99f;
	for (int i = 0; i < 60 * 60 * 10; ++i) {  // ten minutes
		CHECK(!Tick(hour, FRAME, FROZEN));
	}
	CHECK(hour == 23.99f);
	CHECK(ClockMath::NeverRollsOver(FROZEN));

	for (const float scale : { FROZEN, 0.0f }) {
		hour = ClockMath::PAST_MIDNIGHT;
		CHECK(Tick(hour, FRAME, scale));
		CHECK(hour >= 0.0f && hour < 0.001f);
	}
}

TEST("clock: at the game's own pace, and down to real time, midnight is left to the game")
{
	CHECK(!ClockMath::NeverRollsOver(20.0f));
	CHECK(!ClockMath::NeverRollsOver(1.0f));
	CHECK(ClockMath::NeverRollsOver(0.0f));
	CHECK(ClockMath::NeverRollsOver(std::nanf("")));

	float hour = 23.99f;
	bool  rolled = false;
	for (int i = 0; i < 60 * 60 && !rolled; ++i) {  // within a minute
		rolled = Tick(hour, 1.0f / 60.0f, 1.0f);
	}
	CHECK(rolled);
}
