#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

// Whether a Steam connection's own queue stays behind: what is sent to that player waits over BEHIND before it even goes
// out, for STAYS at a stretch. Steam sends at most so much a second (256 KB by default) and queues the rest, so everything
// of that player's comes late, and nothing in the session says so. Said once a connection, for the log. Pure, so it can
// be tested without Steam.
namespace SteamTransport
{
	struct QueueWatch
	{
		using Clock = std::chrono::steady_clock;

		static constexpr std::chrono::microseconds BEHIND = std::chrono::seconds{ 1 };
		static constexpr Clock::duration           STAYS = std::chrono::seconds{ 3 };
		static constexpr Clock::duration           LOOK_EVERY = std::chrono::milliseconds{ 500 };

		// Whether it is time to ask Steam again (asking costs a call).
		[[nodiscard]] bool Due(Clock::time_point a_now)
		{
			if (said || a_now < next) {
				return false;
			}
			next = a_now + LOOK_EVERY;
			return true;
		}

		// What Steam says a message sent now would wait (none: it can't say). True the one time it is to be logged.
		[[nodiscard]] bool Look(std::optional<std::chrono::microseconds> a_wait, Clock::time_point a_now)
		{
			if (!a_wait || *a_wait <= BEHIND) {
				since.reset();
				return false;
			}
			if (!since) {
				since = a_now;
			}
			if (said || a_now - *since < STAYS) {
				return false;
			}
			said = true;
			return true;
		}

	private:
		std::optional<Clock::time_point> since;  // behind without a break since then
		Clock::time_point                next{};
		bool                             said = false;
	};
}
