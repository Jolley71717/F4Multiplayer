#pragma once

#include <chrono>
#include <optional>

// When a friend's clock is left alone because they sleep or wait. Pure.
//
// A sleep runs the friend's own clock ahead, an hour at a time, and the session's clock would pull it back every few
// seconds. The scripts count a sleep as the time at its end less the time at its start (Survival's tiredness, hunger and
// healing), so a friend slept eight hours and was given one or two. So the clock is held from the start of a sleep or
// wait until the scripts have read it after the end, and then lines up with the session's again.
namespace SleepHold
{
	using Clock = std::chrono::steady_clock;

	// Held this long after the end at the least: the scripts hear of the end some frames later.
	inline constexpr Clock::duration SETTLE = std::chrono::seconds{ 3 };
	// Survival's script says when it has done with a sleep; one that never says so is waited for no longer than this.
	inline constexpr Clock::duration LONGEST_SCRIPT = std::chrono::seconds{ 20 };
	// The game sleeps an hour in about a second, a day at the most. One that runs on longer than this is held no more.
	inline constexpr Clock::duration LONGEST_SLEEP = std::chrono::minutes{ 3 };

	class Hold
	{
	public:
		// Each frame: whether the clock is held. a_busy is asked only when its answer counts: whether Survival's script
		// is still at work on the sleep.
		template <class Busy>
		bool Update(bool a_asleep, Clock::time_point a_now, Busy&& a_busy)
		{
			if (a_asleep) {
				if (spent) {
					return false;
				}
				if (!started || stopped) {  // a new one, the last one's end still being waited out or not
					started = a_now;
					stopped.reset();
				}
				if (a_now - *started < LONGEST_SLEEP) {
					return true;
				}
				Clear();
				spent = true;
				return false;
			}
			spent = false;
			if (!started) {
				return false;
			}
			if (!stopped) {
				stopped = a_now;
			}
			const auto since = a_now - *stopped;
			if (since < SETTLE || (since < LONGEST_SCRIPT && a_busy())) {
				return true;
			}
			Clear();
			return false;
		}

		void Clear()
		{
			started.reset();
			stopped.reset();
			spent = false;
		}

	private:
		std::optional<Clock::time_point> started;
		std::optional<Clock::time_point> stopped;
		bool                             spent = false;  // this one ran on too long: not held again before it ends
	};
}
