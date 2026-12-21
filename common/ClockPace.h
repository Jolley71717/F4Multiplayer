#pragma once

#include "Protocol.h"
#include "game/ClockMath.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>

// How fast a player's clock may move the session's on (kReportTime, Server's handleTime) when that player's game isn't
// the host's: on a dedicated server the clock is the longest-joined player's (the lowest player ID), and every game
// follows it (src/game/WorldClock.cpp: up to MAX_FOLLOW_HOURS a report by the day count, or lined up by the time of day).
//
// Honest play moves the clock on at the game's own pace (a game hour in a few real minutes) and by a sleep or a wait (up
// to a day at once). Each report is measured as a follower would move for it, from the last one passed on, and paid for
// out of a budget of game hours: BURST_HOURS at once (a week of sleeps and waits), refilled at HOURS_PER_MINUTE (far past the game's
// own pace). One that costs more than is left is passed on moved only as far as the budget goes, so the others' clocks
// follow a long sleep within minutes, never days in a moment. A report that moves the clock back costs nothing (a game
// that loaded an older save); what moves it on again from there is paid for. The host's own game is the session's world
// and has no budget. Kept free of the server so it can be tested (tests/ClockPaceTests.cpp).
namespace ClockPace
{
	using Clock = std::chrono::steady_clock;

	inline constexpr double BURST_HOURS = 7.0 * 24.0;  // a week: days slept or waited through in a row pass at once
	inline constexpr double HOURS_PER_MINUTE = 2.4;  // a day in ten real minutes; the game's own pace is a third of an hour
	// As src/game/WorldClock.cpp: a follower goes by the day count within these, else lines up the time of day.
	inline constexpr double MAX_FOLLOW_HOURS = 72.0;
	inline constexpr double MAX_HOUR_DRIFT = 0.25;

	// Game hours a follower whose clock is at a_last moves forward for a_next (0 for one it moves back, or not at all).
	inline double Forward(const Protocol::WorldTime& a_last, const Protocol::WorldTime& a_next)
	{
		const double byDays = (static_cast<double>(a_next.daysPassed) - a_last.daysPassed) * 24.0;
		const bool   byCount = std::fabs(byDays) <= MAX_FOLLOW_HOURS &&
		                     std::fabs(ClockMath::HourGap(a_next.gameHour, std::fmod(a_last.gameHour + byDays + 24.0 * 8.0, 24.0))) <= MAX_HOUR_DRIFT;
		const double moved = byCount ? byDays : ClockMath::LineUp(a_next.gameHour, a_last.gameHour);
		return std::isfinite(moved) ? (std::max)(moved, 0.0) : 0.0;
	}

	// a_from moved a_hours forward, its day count with it.
	inline Protocol::WorldTime Moved(const Protocol::WorldTime& a_from, double a_hours)
	{
		auto out = a_from;
		out.gameHour = static_cast<float>(std::fmod(a_from.gameHour + a_hours, 24.0));
		out.daysPassed = static_cast<float>(a_from.daysPassed + a_hours / 24.0);
		return out;
	}

	class Pace
	{
	public:
		// a_time from the clock's keeper a_keeper (a player ID): what to pass on (a_time, or a_time's clock moved only as far
		// as the budget goes). A new keeper starts from the last one's clock: their game lines up the time of day.
		[[nodiscard]] Protocol::WorldTime Take(std::uint32_t a_keeper, const Protocol::WorldTime& a_time, Clock::time_point a_now)
		{
			Refill(a_now);
			if (!last) {
				last = a_time;
				keeper = a_keeper;
				return a_time;
			}
			const double cost = keeper == a_keeper ? Forward(*last, a_time) : (std::max)(ClockMath::LineUp(a_time.gameHour, last->gameHour), 0.0);
			Protocol::WorldTime out = a_time;
			if (cost > budget) {
				// As far as the budget goes, from where the session's clock is: the day count and the hour together, so a
				// follower goes by its day count.
				out = Moved(*last, budget);
				out.worldspace = a_time.worldspace;
				out.weather = a_time.weather;
				out.outgoing = a_time.outgoing;
				out.transition = a_time.transition;
				out.region = a_time.region;
				out.x = a_time.x;
				out.y = a_time.y;
				out.playerId = a_time.playerId;
				++clamped;
				budget = 0.0;
			} else {
				budget -= cost;
			}
			last = out;
			keeper = a_keeper;
			return out;
		}

		// The host's own game's clock, passed on as it is: where the next keeper's is measured from, should the host's game go.
		void Took(std::uint32_t a_keeper, const Protocol::WorldTime& a_time)
		{
			last = a_time;
			keeper = a_keeper;
		}

		// The session's clock is forgotten (everyone left): the next keeper starts afresh. The budget stays.
		void Forget() { last.reset(); }

		[[nodiscard]] double Budget() const { return budget; }
		[[nodiscard]] std::uint32_t Clamped() const { return clamped; }

	private:
		void Refill(Clock::time_point a_now)
		{
			if (refilled != Clock::time_point{} && a_now > refilled) {
				budget = (std::min)(BURST_HOURS, budget + std::chrono::duration<double>(a_now - refilled).count() / 60.0 * HOURS_PER_MINUTE);
			}
			if (refilled == Clock::time_point{} || a_now > refilled) {
				refilled = a_now;
			}
		}

		std::optional<Protocol::WorldTime> last;
		std::uint32_t                      keeper = 0;
		double                             budget = BURST_HOURS;
		Clock::time_point                  refilled{};
		std::uint32_t                      clamped = 0;
	};
}
