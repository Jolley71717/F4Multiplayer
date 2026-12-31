#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

	// Notices that are not true any more (Hud::Withdraw: "You're down!" once the player is up). One the engine already has
	// can't be taken out of its queue, so its clip is hidden when it comes, or where it is, and sent to its end as soon as
	// MayEnd allows. Hidden alone it would play its two seconds, and the HUD draws its shaded box behind it all that time.
	constexpr auto WITHDRAWN_FOR = 30s;  // well past the few notices that can be waiting ahead of it

	class Withdrawn
	{
	public:
		void Add(std::string_view a_text, Clock::time_point a_now)
		{
			Asked(a_text);
			texts.emplace_back(a_text, a_now + WITHDRAWN_FOR);
		}

		// The same text is asked for again (down once more): it is true again.
		void Asked(std::string_view a_text)
		{
			std::erase_if(texts, [&](const auto& a_one) { return a_one.first == a_text; });
		}

		// Whether there is any to look for; those whose time is over are let go.
		[[nodiscard]] bool Any(Clock::time_point a_now)
		{
			std::erase_if(texts, [&](const auto& a_one) { return a_now >= a_one.second; });
			return !texts.empty();
		}

		[[nodiscard]] bool Hides(std::string_view a_text) const
		{
			return std::ranges::any_of(texts, [&](const auto& a_one) { return a_one.first == a_text; });
		}

	private:
		std::vector<std::pair<std::string, Clock::time_point>> texts;  // each with when it is let go
	};

	// The frame from which HUDMenu.swf's Messages takes a clip off the HUD by itself (its END_ANIM_FRAME; the clip has 85).
	constexpr int END_FRAME = 80;

	// Whether a withdrawn notice's clip may be sent to END_FRAME now. Messages takes no new notice while it believes one is
	// moving (bAnimating), and only looks at that again while it has a clip: the last one gone at the wrong moment leaves it
	// believing so for good. It is safe once the clip has begun to fade in and Messages either would take a new notice
	// (a_canAdd, its CanAddMessage) or is fading this one out, and while it has others (a_shown, its ShownCount): those keep
	// it looking. A friend's "joined" sliding in beside it kept it there hidden for two seconds more. a_frame: the clip's
	// own, so it is sent there once.
	constexpr bool MayEnd(bool a_fadeInStarted, bool a_fadeOutStarted, bool a_canAdd, int a_shown, int a_frame)
	{
		return a_fadeInStarted && (a_fadeOutStarted || a_canAdd || a_shown > 1) && a_frame < END_FRAME;
	}

	// Notices given to the HUD one at a time (Hud::NotifyInTurn), each when the HUD has none up. What is withdrawn meanwhile was
	// never given, so at most one clip has to be ended, and it is the oldest there. One given behind others would wait in the
	// engine's queue, where it can't be taken back, and come up after it was withdrawn: hidden, with the HUD's box around it.
	constexpr auto NOT_SEEN = 5s;  // one not seen on the HUD by then isn't waited for (another HUD movie)
	constexpr auto SETTLED = 250ms;  // free this long: one the engine was just handed isn't on the HUD yet, and would be ahead
	constexpr auto MAX_BUSY = 4s;  // a HUD that is never free of others' notices is waited for this long

	class InTurn
	{
	public:
		static constexpr std::size_t MAX_WAITING = 8;

		void Push(std::string_view a_text)
		{
			if (waiting.size() < MAX_WAITING) {
				waiting.emplace_back(a_text);
			}
		}

		void Remove(std::string_view a_text)
		{
			std::erase(waiting, a_text);
			if (waiting.empty()) {
				waitsSince.reset();
				freeSince.reset();
			}
			if (given == a_text) {
				given.clear();
			}
		}

		[[nodiscard]] bool Idle() const { return given.empty() && waiting.empty(); }

		// The text to look for on the HUD, or empty.
		[[nodiscard]] const std::string& Given() const { return given; }

		// Each update of the HUD: whether the given one's clip is there, and whether the HUD has no notice at all. The next to
		// give, if it is due.
		[[nodiscard]] std::optional<std::string> Next(Clock::time_point a_now, bool a_there, bool a_free)
		{
			if (!given.empty()) {
				seen = seen || a_there;
				if (seen ? a_there : a_now - since < NOT_SEEN) {
					return std::nullopt;
				}
				given.clear();
			}
			if (waiting.empty()) {
				waitsSince.reset();
				freeSince.reset();
				return std::nullopt;
			}
			waitsSince = waitsSince.value_or(a_now);
			freeSince = a_free ? std::optional{ freeSince.value_or(a_now) } : std::nullopt;
			if ((!freeSince || a_now - *freeSince < SETTLED) && a_now - *waitsSince < MAX_BUSY) {
				return std::nullopt;
			}
			waitsSince.reset();
			freeSince.reset();
			given = std::move(waiting.front());
			waiting.pop_front();
			since = a_now;
			seen = false;
			return given;
		}

	private:
		std::deque<std::string>          waiting;
		std::string                      given;
		Clock::time_point                since{};  // when it was given
		std::optional<Clock::time_point> waitsSince;  // the next one, for its turn
		std::optional<Clock::time_point> freeSince;   // the HUD, while one waits
		bool                             seen = false;
	};
}
