#pragma once

#include <cmath>

// Pure clock arithmetic behind WorldClock, kept free of the game so it is unit tested.
namespace ClockMath
{
	// The signed shortest distance in hours from a_from to a_to on the 24-hour clock, in (-12, 12].
	inline double HourGap(double a_to, double a_from)
	{
		double gap = std::fmod(a_to - a_from + 36.0, 24.0) - 12.0;
		return gap <= -12.0 ? gap + 24.0 : gap;
	}

	// Hours to move so the local clock lines up with the owner's time of day: forward, or back if
	// that stays on the same day (never back across midnight).
	inline double LineUp(double a_ownerHour, double a_localHour)
	{
		double delta = std::fmod(a_ownerHour - a_localHour + 24.0, 24.0);
		if (delta > 12.0 && a_localHour - (24.0 - delta) >= 0.0) {
			delta -= 24.0;
		}
		return delta;
	}

	// The hours to move for a clock ahead of the owner's (a_hours below 0), its whole days taken off: a clock only goes back
	// within its day, so it would never get back over days (a friend who slept two through). It stays that many days on and
	// follows the rest, back or waiting: never moved forward for it.
	inline double WholeDaysOff(double a_hours)
	{
		return a_hours <= -24.0 ? std::fmod(a_hours, 24.0) : a_hours;
	}

	// The game's clock tick (+C1F3D0, ID 2228558) adds real seconds x time scale / 3600 to the hour, a float, and starts the
	// new day once the sum is over MIDNIGHT. Near midnight a float hour moves in steps of about 0.000002, so a time scale
	// far below 1 adds nothing at all at an ordinary frame rate (Workshop Plus freezes time in workshop mode at 0.1), and a
	// clock put just before midnight stays there. A clock put just past it is rolled over by the next tick at any time scale.
	inline constexpr float MIDNIGHT = 24.0f;
	inline constexpr float PAST_MIDNIGHT = 24.0005f;
	inline constexpr float SLOWEST_ROLLING = 1.0f;  // real time: 23.99 to midnight in 36 seconds

	// Whether a clock waiting just before midnight can't be left to the game at this time scale (no number counts as one).
	inline bool NeverRollsOver(float a_timeScale)
	{
		return !(a_timeScale >= SLOWEST_ROLLING);
	}

	// Whether a clock at a_localHour can go back by a_hours (below 0) and stay on its day; else it waits.
	inline bool BackToday(double a_localHour, double a_hours)
	{
		return a_localHour + a_hours >= 0.0;
	}
}
