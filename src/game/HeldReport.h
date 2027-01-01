#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

// When the log says that our player is held in dialogue without the dialogue menu (Dialogue.cpp, ReportHeld). Kept free of the
// game so it can be tested (tests/HeldReportTests.cpp). It decides about that log line alone, nothing else.
//
// A trade opened from a talk closes the dialogue menu and leaves the player in dialogue until it is over, for as long as they
// like: the time its window is open doesn't count.
namespace HeldReport
{
	using Clock = std::chrono::steady_clock;

	// Being in dialogue without the dialogue menu this long is logged.
	inline constexpr auto AFTER = std::chrono::seconds(10);

	class Watch
	{
	public:
		// Each frame in dialogue. a_menu: the dialogue menu is open. a_trading: a barter or container window is. Whether to log it
		// now: once, until the menu has been open again.
		bool Update(bool a_menu, bool a_trading, Clock::time_point a_now)
		{
			if (a_menu) {
				Reset();
				return false;
			}
			if (!since) {
				since = a_now;
			} else if (a_trading || trading) {
				*since += a_now - last;
			}
			last = a_now;
			trading = a_trading;
			if (reported || a_now - *since < AFTER) {
				return false;
			}
			reported = true;
			return true;
		}

		// A loading screen is up: the wait starts over once it is gone.
		void Restart() { since.reset(); }

		// Out of dialogue, or the menu is open.
		void Reset() { *this = {}; }

	private:
		std::optional<Clock::time_point> since;
		Clock::time_point                last{};
		bool                             trading = false;
		bool                             reported = false;
	};
}
