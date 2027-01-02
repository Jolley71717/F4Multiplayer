#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

// Shared storage in the quick list (the list a container shows as our player looks at it): when a look at a container another
// game keeps opens the view its menu would open, and when that view closes (StorageView::Client::LookAt, LookEnds).
//
// - Opens once the list has shown the same container for WAIT: walking past a row of boxes asks the server for nothing, and no
//   player asks for more than five views a second (the server allows eight: STORAGE_VIEWS_PER_SECOND).
// - Closes the frame the list shows something else, or nothing: our player may be on their way out of the cell.
// - Where a look opened nothing (something of our player's own lies in it) or the server wouldn't have it (it is shut to
//   them), it is tried again after RETRY, or once our player has looked away.
//
// Kept free of the game so it can be tested: tests/QuickLooksTests.cpp.
namespace QuickLooks
{
	using Clock = std::chrono::steady_clock;

	inline constexpr Clock::duration WAIT = std::chrono::milliseconds{ 200 };
	inline constexpr Clock::duration RETRY = std::chrono::seconds{ 5 };

	enum class Act : std::uint8_t
	{
		kNone,
		kOpen,   // what the list shows
		kClose,  // what we view; nothing is opened in the same frame
	};

	class Looks
	{
	public:
		// Every frame. a_shown: the container of another game's the list shows, 0 for none. a_viewed: the one a look views now.
		[[nodiscard]] Act Step(Clock::time_point a_now, std::uint32_t a_shown, std::optional<std::uint32_t> a_viewed)
		{
			if (a_shown != shown) {
				shown = a_shown;
				from = a_now + WAIT;
			}
			if (a_viewed) {
				return *a_viewed != a_shown ? Act::kClose : Act::kNone;
			}
			return a_shown != 0 && a_now >= from ? Act::kOpen : Act::kNone;
		}

		// A look opened nothing, or the server closed what it opened.
		void NotNow(Clock::time_point a_now) { from = a_now + RETRY; }

	private:
		std::uint32_t     shown = 0;
		Clock::time_point from{};  // when it may open
	};
}
