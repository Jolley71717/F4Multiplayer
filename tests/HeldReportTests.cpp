#include "Test.h"

#include "game/HeldReport.h"

#include <chrono>

namespace
{
	using namespace std::chrono_literals;
	using HeldReport::AFTER;

	const HeldReport::Clock::time_point T0 = HeldReport::Clock::time_point{} + 1h;

	// How often it is logged over a stretch without the dialogue menu, looked at every 100 ms: from a_from up to a_to.
	int Logged(HeldReport::Watch& a_watch, bool a_trading, HeldReport::Clock::duration a_from, HeldReport::Clock::duration a_to)
	{
		int logged = 0;
		for (auto at = a_from; at < a_to; at += 100ms) {
			logged += a_watch.Update(false, a_trading, T0 + at) ? 1 : 0;
		}
		return logged;
	}
}

TEST("held report: in dialogue without the dialogue menu is logged once, after the wait")
{
	HeldReport::Watch watch;
	CHECK(!watch.Update(false, false, T0));
	CHECK(!watch.Update(false, false, T0 + AFTER - 1ms));
	CHECK(watch.Update(false, false, T0 + AFTER));
	CHECK(Logged(watch, false, AFTER + 100ms, 1min) == 0);
	CHECK(!watch.Update(true, false, T0 + 1min));  // the menu again: afresh
	CHECK(Logged(watch, false, 1min + 100ms, 1min + 5s) == 0);
	CHECK(Logged(watch, false, 1min + 5s, 2min) == 1);
}

TEST("held report: the time a trade's window is open does not count, however long it is")
{
	HeldReport::Watch watch;
	CHECK(Logged(watch, true, 0s, 10min) == 0);

	HeldReport::Watch after;  // 4 s before the trade and 5 s after it: 9 s in all
	CHECK(Logged(after, false, 0s, 4s) == 0);
	CHECK(Logged(after, true, 4s, 5min) == 0);
	CHECK(Logged(after, false, 5min, 5min + 5s) == 0);
	CHECK(Logged(after, false, 5min + 5s, 5min + 8s) == 1);  // still held after a trade: logged

	HeldReport::Watch still;  // no frame runs while the window is up
	CHECK(!still.Update(false, true, T0));
	CHECK(!still.Update(false, false, T0 + 1min));
	CHECK(!still.Update(false, false, T0 + 1min + AFTER - 1ms));
	CHECK(still.Update(false, false, T0 + 1min + AFTER));
}

TEST("held report: a loading screen starts the wait over and does not log a second time")
{
	HeldReport::Watch watch;
	CHECK(Logged(watch, false, 0s, 9s) == 0);
	watch.Restart();
	CHECK(Logged(watch, false, 1min, 1min + 9s) == 0);
	CHECK(Logged(watch, false, 1min + 9s, 1min + 11s) == 1);
	watch.Restart();
	CHECK(Logged(watch, false, 2min, 3min) == 0);
	watch.Reset();  // out of dialogue
	CHECK(Logged(watch, false, 3min, 4min) == 1);
}
