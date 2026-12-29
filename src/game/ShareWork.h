#pragma once

#include <algorithm>
#include <chrono>
#include <exception>

// The plan's work on a thread of its own, and who waits for it (StoryShare). Free of the game.
namespace ShareWork
{
	// Does it, and says whether it came to its end: nothing it throws leaves the thread, and whoever waits is told.
	template <class Work, class Log>
	bool Guarded(const Work& a_work, Log&& a_log)
	{
		try {
			a_work();
			return true;
		} catch (const std::exception& e) {
			a_log(e.what());
		} catch (...) {
			a_log("an exception of no known kind");
		}
		return false;
	}

	// Something asked for until it comes: again EVERY after it couldn't begin, and later each time it failed. Never given up,
	// and never thought under way once it has failed.
	class Asking
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr std::chrono::seconds EVERY{ 5 }, LONGEST{ 60 };

		bool Due(Clock::time_point a_now) const { return !underWay && a_now >= next; }
		void Asked(bool a_begun, Clock::time_point a_now)
		{
			underWay = a_begun;
			next = a_now + EVERY;
		}
		void Came()
		{
			underWay = false;
			failures = 0;
		}
		void Failed(Clock::time_point a_now)
		{
			underWay = false;
			++failures;
			next = a_now + (std::min)(EVERY * failures, LONGEST);
		}
		void Reset() { *this = {}; }
		bool UnderWay() const { return underWay; }

	private:
		bool              underWay = false;
		int               failures = 0;
		Clock::time_point next{};
	};
}
