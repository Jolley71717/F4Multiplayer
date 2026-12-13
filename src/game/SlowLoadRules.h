#pragma once

#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>

// One log line for each loading screen up for more than SLOW, so a player's log tells why a load was slow. A loading
// screen in Fallout 4 loads in lockstep with frame presentation (FastLoadCap.h), so a long one is most often held to the
// frame rate: fast loading off, a driver or frame limiter holding the frame rate with vsync off, or a load still running
// when vsync came back at iFastLoadingSeconds. The line tells which: the screen's length; fast loading and vsync, with
// the frames drawn (the frame rate while vsync was off, and after it came back); the save written inside it, if any;
// hosting or joined. A short second line gives the cost of the first frame of the plugin's game work after the screen
// closed. Logging only: nothing here changes what the game or the plugin does. The decision and the text, free of the
// game, so they are unit tested; SlowLoad.cpp feeds them.
namespace SlowLoadRules
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// A loading screen up for longer than this is logged.
	constexpr auto SLOW = 10s;

	[[nodiscard]] constexpr bool Slow(Clock::duration a_up)
	{
		return a_up > SLOW;
	}

	// Ours as the screen opened: hosting, joined to someone's, or neither.
	enum class Role : std::uint8_t
	{
		kNone,
		kHosting,
		kJoined,
	};

	[[nodiscard]] constexpr const char* RoleName(Role a_role)
	{
		switch (a_role) {
		case Role::kHosting:
			return "hosting";
		case Role::kJoined:
			return "joined";
		default:
			return "not in a session";
		}
	}

	// Why fast loading put vsync back (FastLoadCap::Change's restores).
	enum class Back : std::uint8_t
	{
		kNotYet,   // still off as the screen closed (it goes back with the close)
		kClosed,   // with the screen's close
		kLimit,    // at iFastLoadingSeconds, the screen still up
		kStalled,  // no game work ran while the game drew, the screen still up
	};

	// One slow screen, for its line.
	struct Report
	{
		Clock::duration up{};                 // from its open event to its close event
		std::uint32_t   drawn = 0;            // frames the game drew meanwhile
		bool            fastLoading = false;  // bFastLoading, as the screen opened
		bool            foundOff = false;     // vsync was off already as it opened (not ours: left as it was)
		Clock::duration vsyncOff{};           // how long fast loading had vsync off
		std::uint32_t   drawnVsyncOff = 0;    // frames drawn meanwhile
		Back            back = Back::kNotYet;
		Role            role = Role::kNone;
		std::uint32_t   saves = 0;            // saves written inside it
		std::string     saveLabel;            // the last one's (AutoSaveRules::Label)
		long long       saveMs = -1;          // its time, as its "Save: ... written" line says (-1: unknown)
	};

	// Seconds with a tenth: "34.2".
	[[nodiscard]] inline std::string Seconds(Clock::duration a_time)
	{
		const auto tenths = std::chrono::duration_cast<std::chrono::milliseconds>(a_time).count() / 100;
		return std::format("{}.{}", tenths / 10, tenths % 10);
	}

	// Frames per second over a stretch, rounded down (0 over no time).
	[[nodiscard]] inline std::uint64_t Fps(std::uint32_t a_frames, Clock::duration a_time)
	{
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(a_time).count();
		return ms > 0 ? static_cast<std::uint64_t>(a_frames) * 1000 / static_cast<std::uint64_t>(ms) : 0;
	}

	[[nodiscard]] inline std::string Line(const Report& a_report)
	{
		std::string vsync;
		if (!a_report.fastLoading) {
			vsync = std::format("fast loading off (bFastLoading): vsync as the game has it, {} fps", Fps(a_report.drawn, a_report.up));
		} else if (a_report.foundOff) {
			vsync = std::format("fast loading on, but vsync was already off as it opened (left as it was): {} fps", Fps(a_report.drawn, a_report.up));
		} else if (a_report.vsyncOff == Clock::duration{}) {
			vsync = std::format("fast loading on, but vsync was never turned off: {} fps", Fps(a_report.drawn, a_report.up));
		} else {
			vsync = std::format("fast loading on: vsync off for {} s at {} fps", Seconds(a_report.vsyncOff), Fps(a_report.drawnVsyncOff, a_report.vsyncOff));
			if (a_report.back == Back::kLimit || a_report.back == Back::kStalled) {
				const auto rest = a_report.up > a_report.vsyncOff ? a_report.up - a_report.vsyncOff : Clock::duration{};
				const auto restDrawn = a_report.drawn > a_report.drawnVsyncOff ? a_report.drawn - a_report.drawnVsyncOff : 0;
				vsync += std::format(", back {} with the screen still up, then {} s at {} fps",
					a_report.back == Back::kLimit ? "at its limit (iFastLoadingSeconds)" : "early as no game work ran while the game drew", Seconds(rest),
					Fps(restDrawn, rest));
			} else {
				vsync += ", back as it closed";
			}
		}
		std::string save = "no save written inside it";
		if (a_report.saves == 1) {
			save = std::format("save {} written inside it ({} ms)", a_report.saveLabel, a_report.saveMs);
		} else if (a_report.saves > 1) {
			save = std::format("{} saves written inside it, the last {} ({} ms)", a_report.saves, a_report.saveLabel, a_report.saveMs);
		}
		return std::format("Loading: a loading screen was up {} s (over {} s; {} frames drawn); {}; {}; {}", Seconds(a_report.up),
			std::chrono::duration_cast<std::chrono::seconds>(SLOW).count(), a_report.drawn, RoleName(a_report.role), vsync, save);
	}

	// The follow-up, on the first frame of game work after a slow screen closed.
	[[nodiscard]] inline std::string FirstFrameLine(Clock::duration a_cost, Clock::duration a_afterClose)
	{
		return std::format("Loading: the first frame of game work after that loading screen took {} ms, {} ms after it closed",
			std::chrono::duration_cast<std::chrono::milliseconds>(a_cost).count(), std::chrono::duration_cast<std::chrono::milliseconds>(a_afterClose).count());
	}

	// One loading screen at a time, from its open event to the first frame of game work after its close. The menu events
	// come on the UI's thread, the saves and frames on the main thread, fast loading's ticks on the frame watch's: the
	// caller holds a lock.
	class Screen
	{
	public:
		// The open event. A second open with no close heard keeps the first's time: the screen has been up since then.
		void Opened(Clock::time_point a_now, std::uint32_t a_drawn, bool a_fastLoading, Role a_role)
		{
			awaitingFrame = false;
			if (up) {
				return;
			}
			up = true;
			report = Report{ .fastLoading = a_fastLoading, .role = a_role };
			openedAt = a_now;
			openedDrawn = a_drawn;
		}

		// Fast loading turned vsync off for this screen (a_ours), or found it off already.
		void VsyncOff(Clock::time_point a_now, std::uint32_t a_drawn, bool a_ours)
		{
			if (!up) {
				return;
			}
			if (!a_ours) {
				report.foundOff = true;
				return;
			}
			if (!offAt) {
				offAt = a_now;
				offDrawn = a_drawn;
			}
		}

		// Fast loading put back the vsync it had turned off.
		void VsyncBack(Clock::time_point a_now, std::uint32_t a_drawn, Back a_why)
		{
			if (!up || !offAt) {
				return;
			}
			report.vsyncOff = a_now - *offAt;
			report.drawnVsyncOff = a_drawn - offDrawn;
			report.back = a_why;
			offAt.reset();
		}

		// A save was written (its "Save: ... written" line): counted when the screen is up.
		void SaveWritten(std::string a_label, long long a_ms)
		{
			if (!up) {
				return;
			}
			++report.saves;
			report.saveLabel = std::move(a_label);
			report.saveMs = a_ms;
		}

		// The close event. The report when the screen was up longer than SLOW; then the next frame of game work is
		// awaited for the follow-up line.
		[[nodiscard]] std::optional<Report> Closed(Clock::time_point a_now, std::uint32_t a_drawn)
		{
			if (!up) {
				return std::nullopt;  // no open heard (the plugin came in under it)
			}
			up = false;
			if (offAt) {
				// Still off: fast loading puts it back with the close (heard before this).
				report.vsyncOff = a_now - *offAt;
				report.drawnVsyncOff = a_drawn - offDrawn;
				report.back = Back::kClosed;
				offAt.reset();
			}
			report.up = a_now - openedAt;
			report.drawn = a_drawn - openedDrawn;
			if (!Slow(report.up)) {
				return std::nullopt;
			}
			awaitingFrame = true;
			closedAt = a_now;
			return report;
		}

		// A frame of game work ran from a_began to a_now. The follow-up line on the first after a slow screen.
		[[nodiscard]] std::optional<std::string> FrameWorked(Clock::time_point a_began, Clock::time_point a_now)
		{
			if (!awaitingFrame || up) {
				return std::nullopt;
			}
			awaitingFrame = false;
			return FirstFrameLine(a_now - a_began, a_began > closedAt ? a_began - closedAt : Clock::duration{});
		}

		[[nodiscard]] bool Up() const { return up; }
		[[nodiscard]] bool AwaitingFrame() const { return awaitingFrame; }

	private:
		bool                             up = false;
		bool                             awaitingFrame = false;
		Report                           report;
		Clock::time_point                openedAt{};
		std::uint32_t                    openedDrawn = 0;
		std::optional<Clock::time_point> offAt;  // fast loading turned vsync off (none: it is on, or not ours)
		std::uint32_t                    offDrawn = 0;
		Clock::time_point                closedAt{};
	};
}
