#pragma once

#include "game/UsedIds.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

// A piece our player built that the host's game took over stays standing here as our copy, while the workbench's scripts
// are told it was scrapped (WorkshopSync's NotifyDestroyed: its settler and the workshop's counts let go of it). The game
// itself deletes a piece it says that of, so a mod may switch the piece off as it hears it: Workshop Plus does for every
// piece on one of its layers, and the builder no longer saw what they had built, while everybody else did (GitHub 1329).
// So a piece told of like that is looked at for a while, and switched back on, once, if something here switched it off.
// Only at the second look in a row that finds it off: Workshop Plus moves the piece far down, reads its layer, switches it
// off and moves it back up in calls of its own, and a look in between would show it down there.
// Once: a second time is somebody's wish (a layer the player hides), not the answer to our word.
//
// The engine is behind Engine (WorkshopSync.cpp's, or a test's stand-in). An Engine gives:
//
//   Seen LookAt(const UsedIds::Reference&)     how the piece stands now
//   void Show(const UsedIds::Reference&)       switched back on
//
// Free of the game: tests/HiddenCopiesTests.cpp.
namespace HiddenCopies
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// Scripts answer when their turn comes, which takes seconds in a game with many of them.
	inline constexpr Clock::duration WATCHED_FOR = 60s;
	inline constexpr Clock::duration LOOK_EVERY = 250ms;
	inline constexpr std::uint32_t   LOOKS_HIDDEN = 2;  // found off this many looks in a row: the script is done with it
	inline constexpr std::size_t     MAX_WATCHED = 1024;  // a blueprint handed over at once: the oldest go unwatched

	enum class Seen : std::uint8_t
	{
		kGone,    // no copy of ours any more (scrapped, or its ID another's): not watched on
		kStands,  // switched on, or not to be judged now (its cell away, in the player's hands): looked at again
		kOurs,    // switched off by us, or by its damage: stays so, looked at again
		kHidden,  // switched off by something else
	};

	class Watch
	{
	public:
		// The workbench's scripts were just told the piece was scrapped, and it stands on as our copy.
		void Told(const UsedIds::Reference& a_ref, Clock::time_point a_now)
		{
			std::erase_if(watched, [&](const Entry& a_entry) { return a_entry.ref.id == a_ref.id; });
			if (watched.size() >= MAX_WATCHED) {
				watched.erase(watched.begin());
			}
			watched.push_back({ a_ref, a_now + WATCHED_FOR });
		}

		// Looks at those watched; how many were switched back on.
		template <class Engine>
		std::size_t Frame(Engine& a_engine, Clock::time_point a_now)
		{
			if (watched.empty() || a_now < nextLook) {
				return 0;
			}
			nextLook = a_now + LOOK_EVERY;
			std::size_t shown = 0;
			std::erase_if(watched, [&](Entry& a_entry) {
				const auto seen = a_engine.LookAt(a_entry.ref);
				a_entry.hidden = seen == Seen::kHidden ? a_entry.hidden + 1 : 0;
				switch (seen) {
				case Seen::kGone:
					return true;
				case Seen::kHidden:
					if (a_entry.hidden < LOOKS_HIDDEN) {
						return false;  // (at the minute's end too: the next look decides)
					}
					a_engine.Show(a_entry.ref);
					++shown;
					return true;
				default:
					return a_now >= a_entry.until;
				}
			});
			return shown;
		}

		void Clear() { watched.clear(); }

		[[nodiscard]] std::size_t Size() const { return watched.size(); }

	private:
		struct Entry
		{
			UsedIds::Reference ref;
			Clock::time_point  until;
			std::uint32_t      hidden = 0;  // looks in a row that found it off
		};

		std::vector<Entry> watched;
		Clock::time_point  nextLook{};
	};
}
