#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

// How long fast loading (FastLoad.cpp) keeps the game's vsync off. A loading screen in Fallout 4 loads in
// lockstep with frame presentation, so with vsync off a load is done in a fraction of the time: bFastLoading
// turns it off as the loading screen opens and back on as it closes. A loading screen that never closed drew
// on with no cap for 12 minutes, at ~1800 fps (a host hung on a coc as a friend left: the frame watch counted
// 1.3 million frames in 735 s). So the uncapped stretch is bounded here: vsync stays off for the first
// iFastLoadingSeconds of a loading screen (every real load is done well within them; one that is not just
// finishes at the game's frame rate), then goes back while the screen stays up. A new loading screen starts
// the stretch again. It goes back at once when the frame watch finds no game work running while the game
// draws (the screen is not loading, it is stuck). The decision only, free of the game, so it is unit tested;
// FastLoad.cpp flips the renderer.
namespace FastLoadCap
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// iFastLoadingSeconds' default: a long load with every mod there is takes 10 s or so with vsync off.
	constexpr auto UNCAPPED = 20s;

	// What to do to the renderer's vsync.
	enum class Change : std::uint8_t
	{
		kNone,
		kOff,        // turn it off: a loading screen opened with fast loading on
		kOnClosed,   // put it back: the loading screen closed
		kOnLimit,    // put it back: the screen has been up for the limit
		kOnStalled,  // put it back: the frame watch finds the game stuck while the screen is up
	};

	constexpr bool RestoresVsync(Change a_change)
	{
		return a_change == Change::kOnClosed || a_change == Change::kOnLimit || a_change == Change::kOnStalled;
	}

	constexpr const char* Name(Change a_change)
	{
		switch (a_change) {
		case Change::kOff:
			return "off";
		case Change::kOnClosed:
			return "the loading screen closed";
		case Change::kOnLimit:
			return "the loading screen has been up for the limit";
		case Change::kOnStalled:
			return "no game work runs while the game draws";
		default:
			return "none";
		}
	}

	class Cap
	{
	public:
		// The loading screen opened (the menu event). a_enabled: bFastLoading, read per screen (the in-game menu
		// changes it); a_limit: iFastLoadingSeconds, likewise. A screen that opens while vsync is still off from
		// the last one (two open events, no close heard) keeps it off and starts the stretch again.
		[[nodiscard]] Change Opened(bool a_enabled, Clock::duration a_limit, Clock::time_point a_now)
		{
			if (!a_enabled) {
				return Change::kNone;
			}
			since = a_now;
			limit = a_limit;
			if (off) {
				return Change::kNone;
			}
			off = true;
			return Change::kOff;
		}

		// The loading screen closed (the menu event).
		[[nodiscard]] Change Closed()
		{
			if (!off) {
				return Change::kNone;  // on already, or never off for this screen
			}
			off = false;
			return Change::kOnClosed;
		}

		// Once a second, from a thread of ours that runs whatever the game does (the frame watch's: a stuck load
		// may hold the main thread in the engine's pump, where no frame of ours runs). a_stalled: the frame watch
		// finds no game work running while the game draws.
		[[nodiscard]] Change Tick(Clock::time_point a_now, bool a_stalled)
		{
			if (!off) {
				return Change::kNone;
			}
			if (a_stalled) {
				off = false;
				return Change::kOnStalled;
			}
			if (a_now - since >= limit) {
				off = false;
				return Change::kOnLimit;
			}
			return Change::kNone;
		}

		// Whether vsync is off now.
		[[nodiscard]] bool Off() const { return off; }

		// How long vsync has been off (none when it is on).
		[[nodiscard]] Clock::duration OffFor(Clock::time_point a_now) const { return off ? a_now - since : Clock::duration{}; }

	private:
		bool              off = false;
		Clock::time_point since{};  // when the loading screen opened (the latest open event)
		Clock::duration   limit{};  // this screen's iFastLoadingSeconds
	};

	// What fast loading may write to the renderer's vsync, its presentInterval. The engine sets it from the monitor's
	// refresh rate (3 on a 144 Hz screen, 2 on a 64 Hz one: the rig, 2026-11-30); 0 is no vsync, an uncapped frame rate,
	// and above its frame limit Fallout 4 runs fast (walking, animations, voices). Fast loading only puts back what it
	// took itself: a screen that opens with vsync already off (the player's own settings, or another mod that turns it off
	// for loading screens and heard the event first) is left as it is, and nothing is put back after it. Before, the 0
	// found was saved and "put back" as the screen closed: with another mod heard first that left a game with no vsync for
	// the rest of its run (the test "the old put-back left vsync off" plays that sequence through the old code). That is
	// the only change to what fast loading writes; the rest is for the log (GitHub #723, not reproduced, cause unknown):
	// - as it puts back, a writer that set the interval meanwhile is counted (OthersFirst); what we took is put back, as
	//   it always was;
	// - for WATCH after it put vsync back, with no screen up: vsync found off again (another mod that saved our 0 and put
	//   it back after us) is counted and said (Tick true), never changed;
	// - vsync off outside loading screens for UNCAPPED_AFTER ticks is said once (Uncapped) and never changed: the
	//   player's settings are theirs.
	// Ticks come once a second (the frame watch's thread), the menu events on the UI's; the caller holds a lock. Free of
	// the game, so it is unit tested; FastLoad.cpp reads and writes the renderer.
	class Keeper
	{
	public:
		static constexpr auto          WATCH = 5s;
		static constexpr std::uint32_t UNCAPPED_AFTER = 10;  // ticks

		// A screen opened with fast loading on and vsync ours to turn off (Cap said kOff). a_current: the interval now.
		// True: set it to 0.
		[[nodiscard]] bool TurnOff(std::uint32_t a_current)
		{
			watch = 0;
			if (a_current == 0) {
				taken = 0;
				++foundOff;
				return false;
			}
			taken = a_current;
			return true;
		}

		// Cap says vsync goes back (the screen closed, its limit, a stall). The interval to set, if any: what we took.
		[[nodiscard]] std::optional<std::uint32_t> PutBack(std::uint32_t a_current)
		{
			if (taken == 0) {
				return std::nullopt;  // not ours: found off, or put back already
			}
			const auto value = taken;
			taken = 0;
			watch = value;
			watchFrom.reset();
			if (a_current != 0) {
				++othersFirst;  // set by someone else while we had it off: counted for the log, ours put back as always
			}
			return value;
		}

		// Once a second. a_screenUp: a loading screen is up, or fast loading has vsync off. True when another writer turned
		// vsync off within WATCH after we put it back: for the log only, nothing is written.
		[[nodiscard]] bool Tick(std::uint32_t a_current, bool a_screenUp, Clock::time_point a_now)
		{
			offTicks = (a_current == 0 && !a_screenUp) ? offTicks + 1 : 0;
			if (watch == 0 || a_screenUp) {
				return false;
			}
			if (!watchFrom) {
				watchFrom = a_now;
			}
			if (a_current == 0) {
				watch = 0;
				++offAgain;
				return true;
			}
			if (a_now - *watchFrom >= WATCH) {
				watch = 0;
			}
			return false;
		}

		// True once a run: on the tick vsync has been off outside loading screens for UNCAPPED_AFTER ticks.
		[[nodiscard]] bool Uncapped()
		{
			if (said || offTicks < UNCAPPED_AFTER) {
				return false;
			}
			said = true;
			return true;
		}

		[[nodiscard]] std::uint32_t Taken() const { return taken; }
		[[nodiscard]] std::uint32_t FoundOff() const { return foundOff; }
		[[nodiscard]] std::uint32_t OthersFirst() const { return othersFirst; }
		[[nodiscard]] std::uint32_t OffAgain() const { return offAgain; }

	private:
		std::uint32_t                    taken = 0;  // the interval we turned off, to put back (0: nothing of ours)
		std::uint32_t                    watch = 0;  // the interval we put back, watched for WATCH (0: none)
		std::optional<Clock::time_point> watchFrom;  // the watch's first tick with no screen up
		std::uint32_t                    offTicks = 0;
		bool                             said = false;
		std::uint32_t                    foundOff = 0;
		std::uint32_t                    othersFirst = 0;
		std::uint32_t                    offAgain = 0;
	};
}
