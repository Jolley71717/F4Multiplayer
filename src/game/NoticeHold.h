#pragma once

#include <algorithm>
#include <chrono>
#include <string>
#include <string_view>
#include <utility>

// Keeps one HUD notice up long enough to read (GitHub #817, Hud::NotifyToRead). How long a notice stays is not the
// engine's doing: the HUD's update (HUDMessages, +9D2310, ID 2220629) hands each one to HUDMenu.swf, whose
// HUDMessageItem clip plays a fixed timeline at 30 frames a second: 7 frames of fading in, then its "FadeOut" part, 58
// frames at full strength and 7 of fading. So every notice can be read for about two seconds, long or short. The one
// to be read is stopped at the start of its "FadeOut" part and played on after READ.
//
// While it is stopped the HUD takes no new notice (Messages.CanAddMessage), and the engine keeps them queued: so it is
// for a rare notice, and a stopped clip is always played on, unless it is gone. Free of the game, so it is unit tested.
namespace NoticeHold
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	constexpr auto READ = 5s;       // held this long; the clip's own two seconds come on top
	constexpr auto GIVE_UP = 60s;   // a notice not seen on the HUD by then isn't waited for (another HUD movie)
	constexpr auto MAX_STEP = 250ms;  // the most one update counts for: a menu or a pause between two isn't reading time

	enum class Step
	{
		kNone,
		kStop,  // stop the notice's clip
		kPlay,  // let it play on
	};

	class Hold
	{
	public:
		// The next notice with this text is to be held. One already held is seen through first (its clip must be
		// played on), and the new one goes by like any other.
		void Expect(std::string_view a_text)
		{
			if (!held) {
				text = a_text;
				ticking = false;
				counted = {};
			}
		}

		// The text looked for, or empty.
		[[nodiscard]] const std::string& Text() const { return text; }

		// Each update of the HUD while there is a text: whether its clip is there, and whether it has begun its "FadeOut" part.
		Step Update(Clock::time_point a_now, bool a_there, bool a_fading)
		{
			if (text.empty()) {
				return Step::kNone;
			}
			if (std::exchange(ticking, true)) {
				counted += std::min<Clock::duration>(a_now - last, MAX_STEP);
			}
			last = a_now;
			if (held) {
				if (a_there && counted < READ) {
					return Step::kNone;
				}
				Reset();
				return a_there ? Step::kPlay : Step::kNone;
			}
			if (a_there && a_fading) {
				held = true;
				counted = {};
				return Step::kStop;
			}
			if (counted >= GIVE_UP) {
				Reset();
			}
			return Step::kNone;
		}

	private:
		void Reset()
		{
			text.clear();
			held = false;
			ticking = false;
			counted = {};
		}

		std::string       text;
		bool              held = false;
		bool              ticking = false;  // `last` is set
		Clock::time_point last{};
		Clock::duration   counted{};        // since it was expected, then since it was stopped
	};
}
