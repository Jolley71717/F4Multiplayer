#include "Test.h"

#include "game/SlowLoadRules.h"

using namespace std::chrono_literals;
using SlowLoadRules::Back;
using SlowLoadRules::Clock;
using SlowLoadRules::Report;
using SlowLoadRules::Role;
using SlowLoadRules::Screen;

namespace
{
	const auto START = Clock::time_point{} + 1h;
}

TEST("slow load: only a screen up for longer than 10 s is slow")
{
	CHECK(!SlowLoadRules::Slow(0s));
	CHECK(!SlowLoadRules::Slow(9999ms));
	CHECK(!SlowLoadRules::Slow(10s));
	CHECK(SlowLoadRules::Slow(10001ms));
	CHECK(SlowLoadRules::Slow(66s));
}

TEST("slow load: a short screen gives no line and awaits no frame")
{
	Screen screen;
	screen.Opened(START, 1000, true, Role::kHosting);
	screen.VsyncOff(START, 1000, true);
	CHECK(!screen.Closed(START + 6s, 4000));
	CHECK(!screen.AwaitingFrame());
	CHECK(!screen.FrameWorked(START + 7s, START + 7s + 5ms));
}

TEST("slow load: fast loading off, the line says so with the frame rate")
{
	Screen screen;
	screen.Opened(START, 100, false, Role::kHosting);
	const auto report = screen.Closed(START + 66s, 100 + 3960);
	CHECK(report.has_value());
	CHECK(report->up == 66s);
	CHECK(report->drawn == 3960);
	CHECK(SlowLoadRules::Line(*report) ==
		  "Loading: a loading screen was up 66.0 s (over 10 s; 3960 frames drawn); hosting; fast loading off (bFastLoading): vsync as the game has it, 60 fps; "
		  "no save written inside it");
}

TEST("slow load: vsync off the whole screen, back as it closed, with a save inside it")
{
	Screen screen;
	screen.Opened(START, 0, true, Role::kJoined);
	screen.VsyncOff(START, 0, true);
	screen.SaveWritten("Autosave3 (Concord, 2026-10-26 21:14:05)", 1450);
	const auto report = screen.Closed(START + 12500ms, 1500);
	CHECK(report.has_value());
	CHECK(report->back == Back::kClosed);
	CHECK(report->vsyncOff == 12500ms);
	CHECK(SlowLoadRules::Line(*report) ==
		  "Loading: a loading screen was up 12.5 s (over 10 s; 1500 frames drawn); joined; fast loading on: vsync off for 12.5 s at 120 fps, back as it closed; "
		  "save Autosave3 (Concord, 2026-10-26 21:14:05) written inside it (1450 ms)");
}

TEST("slow load: vsync back at its limit, the rest of the screen at the game's frame rate")
{
	Screen screen;
	screen.Opened(START, 0, true, Role::kNone);
	screen.VsyncOff(START, 0, true);
	screen.VsyncBack(START + 20s, 1200, Back::kLimit);  // a limiter held it at 60 even with vsync off
	const auto report = screen.Closed(START + 34s, 1200 + 840);
	CHECK(report.has_value());
	CHECK(report->vsyncOff == 20s);
	CHECK(report->drawnVsyncOff == 1200);
	CHECK(SlowLoadRules::Line(*report) ==
		  "Loading: a loading screen was up 34.0 s (over 10 s; 2040 frames drawn); not in a session; fast loading on: vsync off for 20.0 s at 60 fps, back at its "
		  "limit (iFastLoadingSeconds) with the screen still up, then 14.0 s at 60 fps; no save written inside it");
}

TEST("slow load: vsync back early on a stall")
{
	Screen screen;
	screen.Opened(START, 0, true, Role::kHosting);
	screen.VsyncOff(START, 0, true);
	screen.VsyncBack(START + 3s, 3000, Back::kStalled);
	const auto report = screen.Closed(START + 15s, 3720);
	CHECK(report.has_value());
	CHECK(SlowLoadRules::Line(*report).find("vsync off for 3.0 s at 1000 fps, back early as no game work ran while the game drew with the screen still up, then 12.0 s at 60 fps") !=
		  std::string::npos);
}

TEST("slow load: vsync found off as the screen opened")
{
	Screen screen;
	screen.Opened(START, 0, true, Role::kHosting);
	screen.VsyncOff(START, 0, false);
	const auto report = screen.Closed(START + 11s, 660);
	CHECK(report.has_value());
	CHECK(report->foundOff);
	CHECK(report->vsyncOff == 0s);
	CHECK(SlowLoadRules::Line(*report).find("fast loading on, but vsync was already off as it opened (left as it was): 60 fps") != std::string::npos);
}

TEST("slow load: saves before or after the screen are not counted; several inside it say the last")
{
	Screen screen;
	screen.SaveWritten("Save1 (Sanctuary, 2026-10-26 20:00:00)", 900);  // no screen up
	screen.Opened(START, 0, false, Role::kHosting);
	screen.SaveWritten("Autosave1 (Concord, 2026-10-26 21:14:05)", 1200);
	screen.SaveWritten("Autosave2 (Concord, 2026-10-26 21:14:07)", 1300);
	const auto report = screen.Closed(START + 20s, 1200);
	CHECK(report.has_value());
	CHECK(report->saves == 2);
	CHECK(SlowLoadRules::Line(*report).ends_with("2 saves written inside it, the last Autosave2 (Concord, 2026-10-26 21:14:07) (1300 ms)"));
	screen.SaveWritten("Autosave3 (Concord, 2026-10-26 21:15:00)", 1000);  // after the close
	screen.Opened(START + 1min, 0, false, Role::kHosting);
	const auto next = screen.Closed(START + 1min + 11s, 0);
	CHECK(next.has_value());
	CHECK(next->saves == 0);
}

TEST("slow load: the first frame of game work after a slow screen gets the follow-up, once")
{
	Screen screen;
	screen.Opened(START, 0, true, Role::kHosting);
	screen.VsyncOff(START, 0, true);
	CHECK(screen.Closed(START + 30s, 3000).has_value());
	CHECK(screen.AwaitingFrame());
	const auto line = screen.FrameWorked(START + 30s + 340ms, START + 30s + 352ms);
	CHECK(line.has_value());
	CHECK(*line == "Loading: the first frame of game work after that loading screen took 12 ms, 340 ms after it closed");
	CHECK(!screen.AwaitingFrame());
	CHECK(!screen.FrameWorked(START + 31s, START + 31s + 5ms));
}

TEST("slow load: a new screen before the first frame drops the follow-up; a second open keeps the first's time")
{
	Screen screen;
	screen.Opened(START, 0, false, Role::kHosting);
	CHECK(screen.Closed(START + 11s, 0).has_value());
	screen.Opened(START + 12s, 0, false, Role::kHosting);
	CHECK(!screen.AwaitingFrame());
	screen.Opened(START + 15s, 0, false, Role::kJoined);  // a second open, no close heard
	const auto report = screen.Closed(START + 24s, 0);
	CHECK(report.has_value());
	CHECK(report->up == 12s);
	CHECK(report->role == Role::kHosting);
}

TEST("slow load: a close with no open heard gives nothing")
{
	Screen screen;
	CHECK(!screen.Closed(START + 60s, 100));
	CHECK(!screen.AwaitingFrame());
}

TEST("slow load: seconds and frame rates as the line writes them")
{
	CHECK(SlowLoadRules::Seconds(0ms) == "0.0");
	CHECK(SlowLoadRules::Seconds(10049ms) == "10.0");
	CHECK(SlowLoadRules::Seconds(66789ms) == "66.7");
	CHECK(SlowLoadRules::Fps(600, 10s) == 60);
	CHECK(SlowLoadRules::Fps(100, 0s) == 0);
}
