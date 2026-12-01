#include "Test.h"

#include "game/FastLoadCap.h"

using namespace std::chrono_literals;
using FastLoadCap::Cap;
using FastLoadCap::Change;
using FastLoadCap::Clock;

namespace
{
	const auto START = Clock::time_point{} + 1h;
}

TEST("fast load cap: a normal load has vsync off from the screen's open to its close")
{
	Cap cap;
	CHECK(!cap.Off());
	CHECK(cap.Opened(true, 20s, START) == Change::kOff);
	CHECK(cap.Off());
	CHECK(cap.OffFor(START + 4s) == 4s);
	// The watch ticks once a second meanwhile: nothing to do before the limit.
	for (auto now = START + 1s; now < START + 8s; now += 1s) {
		CHECK(cap.Tick(now, false) == Change::kNone);
	}
	CHECK(cap.Closed() == Change::kOnClosed);
	CHECK(!cap.Off());
	CHECK(cap.OffFor(START + 8s) == 0s);
	// Closed again (or a tick after): nothing is put back twice.
	CHECK(cap.Closed() == Change::kNone);
	CHECK(cap.Tick(START + 9s, false) == Change::kNone);
}

TEST("fast load cap: a loading screen up for the limit gets vsync back while it stays up, once")
{
	Cap cap;
	CHECK(cap.Opened(true, 20s, START) == Change::kOff);
	CHECK(cap.Tick(START + 19s, false) == Change::kNone);
	CHECK(cap.Tick(START + 20s, false) == Change::kOnLimit);
	CHECK(!cap.Off());
	// The screen stays up: the ticks go on with nothing to do, and its close puts nothing back a second time.
	CHECK(cap.Tick(START + 21s, false) == Change::kNone);
	CHECK(cap.Tick(START + 12min, false) == Change::kNone);
	CHECK(cap.Closed() == Change::kNone);
}

TEST("fast load cap: a new loading screen starts the uncapped stretch again")
{
	Cap cap;
	CHECK(cap.Opened(true, 20s, START) == Change::kOff);
	CHECK(cap.Tick(START + 20s, false) == Change::kOnLimit);
	CHECK(cap.Closed() == Change::kNone);
	// The next one, a minute on: off again, for its own 20 s.
	CHECK(cap.Opened(true, 20s, START + 1min) == Change::kOff);
	CHECK(cap.Tick(START + 1min + 19s, false) == Change::kNone);
	CHECK(cap.Tick(START + 1min + 20s, false) == Change::kOnLimit);
}

TEST("fast load cap: a second open event with no close heard keeps vsync off and counts from the new one")
{
	Cap cap;
	CHECK(cap.Opened(true, 20s, START) == Change::kOff);
	CHECK(cap.Opened(true, 20s, START + 15s) == Change::kNone);  // off already: nothing to flip
	CHECK(cap.Off());
	CHECK(cap.Tick(START + 20s, false) == Change::kNone);  // 5 s into the new stretch
	CHECK(cap.Tick(START + 35s, false) == Change::kOnLimit);
}

TEST("fast load cap: the frame watch finding the game stuck puts vsync back at once")
{
	Cap cap;
	CHECK(cap.Opened(true, 20s, START) == Change::kOff);
	CHECK(cap.Tick(START + 5s, false) == Change::kNone);
	CHECK(cap.Tick(START + 6s, true) == Change::kOnStalled);
	CHECK(!cap.Off());
	// Still stalled on the next ticks, and the screen's close later: nothing more to do.
	CHECK(cap.Tick(START + 7s, true) == Change::kNone);
	CHECK(cap.Closed() == Change::kNone);
	// The stall reported before a screen opens does not touch the next screen: only a stall while it is up.
	CHECK(cap.Opened(true, 20s, START + 1min) == Change::kOff);
	CHECK(cap.Tick(START + 1min + 1s, false) == Change::kNone);
	CHECK(cap.Off());
}

TEST("fast load cap: with fast loading off nothing is flipped, and the limit is this screen's setting")
{
	Cap cap;
	CHECK(cap.Opened(false, 20s, START) == Change::kNone);
	CHECK(!cap.Off());
	CHECK(cap.Tick(START + 1min, true) == Change::kNone);
	CHECK(cap.Closed() == Change::kNone);
	// Turned on in the menu, with a limit of its own, before the next screen.
	CHECK(cap.Opened(true, 5s, START + 2min) == Change::kOff);
	CHECK(cap.Tick(START + 2min + 4s, false) == Change::kNone);
	CHECK(cap.Tick(START + 2min + 5s, false) == Change::kOnLimit);
	// A limit of 0: back at the first tick, as good as off.
	CHECK(cap.Opened(true, 0s, START + 3min) == Change::kOff);
	CHECK(cap.Tick(START + 3min, false) == Change::kOnLimit);
}

TEST("fast load cap: which changes put vsync back, and their names")
{
	CHECK(!FastLoadCap::RestoresVsync(Change::kNone));
	CHECK(!FastLoadCap::RestoresVsync(Change::kOff));
	CHECK(FastLoadCap::RestoresVsync(Change::kOnClosed));
	CHECK(FastLoadCap::RestoresVsync(Change::kOnLimit));
	CHECK(FastLoadCap::RestoresVsync(Change::kOnStalled));
	CHECK(std::string_view{ FastLoadCap::Name(Change::kOnLimit) } == "the loading screen has been up for the limit");
	CHECK(std::string_view{ FastLoadCap::Name(Change::kNone) } == "none");
}

// The keeper (FastLoadCap::Keeper): fast loading only puts back the vsync it took itself (GitHub #723: a game left with
// no vsync runs fast). Intervals as the engine sets them: 3 on a 144 Hz screen, 2 on a 64 Hz one.
using FastLoadCap::Keeper;

TEST("fast load keeper: a normal load takes the interval and puts the same one back")
{
	Keeper keeper;
	CHECK(keeper.TurnOff(3));
	CHECK(keeper.Taken() == 3);
	CHECK(keeper.PutBack(0) == std::optional<std::uint32_t>{ 3 });
	CHECK(keeper.Taken() == 0);
	CHECK(!keeper.PutBack(3).has_value());  // twice: nothing
	for (auto now = START; now < START + 20s; now += 1s) {
		CHECK(!keeper.Tick(3, false, now).has_value());
	}
	CHECK(!keeper.Uncapped());
	CHECK(keeper.Repairs() == 0);
}

TEST("fast load keeper: vsync already off as a screen opens is left off, and never 'put back' as 0")
{
	// Before, the 0 found was saved and put back: a game whose vsync another writer had off at that moment kept none.
	std::uint32_t interval = 0;
	Keeper        keeper;
	CHECK(!keeper.TurnOff(interval));
	CHECK(keeper.FoundOff() == 1);
	CHECK(!keeper.PutBack(interval).has_value());
	// The player's own settings: no vsync, said once after UNCAPPED_AFTER ticks out of loading screens, never changed.
	int said = 0;
	for (auto i = 0u; i < 3 * Keeper::UNCAPPED_AFTER; ++i) {
		CHECK(!keeper.Tick(interval, false, START + std::chrono::seconds(i)).has_value());
		said += keeper.Uncapped() ? 1 : 0;
	}
	CHECK(said == 1);
	CHECK(keeper.Repairs() == 0);
}

TEST("fast load keeper: another mod that turns vsync off for loading screens, in either order, never leaves it off")
{
	// The other mod as one would write it: saves what it finds as the screen opens, puts that back as it closes.
	struct Other
	{
		std::uint32_t saved = 0;
		void          Open(std::uint32_t& a_interval) { saved = a_interval, a_interval = 0; }
		void          Close(std::uint32_t& a_interval) { a_interval = saved; }
	};
	const auto run = [](bool a_oursFirst) {
		std::uint32_t interval = 3;
		Keeper        keeper;
		Other         other;
		Cap           cap;
		const auto    ours = [&](Change a_change) {
			if (a_change == Change::kOff) {
				if (keeper.TurnOff(interval)) {
					interval = 0;
				}
			} else if (FastLoadCap::RestoresVsync(a_change)) {
				if (const auto value = keeper.PutBack(interval)) {
					interval = *value;
				}
			}
		};
		for (int screen = 0; screen < 5; ++screen) {
			const auto at = START + std::chrono::minutes(screen);
			// The menu event reaches the sinks in the order they registered, opening and closing alike.
			if (a_oursFirst) {
				ours(cap.Opened(true, 20s, at));
				other.Open(interval);
			} else {
				other.Open(interval);
				ours(cap.Opened(true, 20s, at));
			}
			CHECK(interval == 0);
			if (a_oursFirst) {
				ours(cap.Closed());
				other.Close(interval);
			} else {
				other.Close(interval);
				ours(cap.Closed());
			}
			for (auto now = at + 1s; now < at + 10s; now += 1s) {
				if (const auto value = keeper.Tick(interval, false, now)) {
					interval = *value;
				}
			}
			CHECK(interval == 3);
		}
		return keeper;
	};
	// Ours first: the other saves our 0 and puts it back after us; the watch sets it back, once per screen.
	const auto first = run(true);
	CHECK(first.Repairs() == 5);
	// The other first: we find vsync off and touch nothing; the other puts its 3 back.
	const auto second = run(false);
	CHECK(second.FoundOff() == 5);
	CHECK(second.Repairs() == 0);
}

TEST("fast load keeper: a writer that set the interval while we had it off is left to it")
{
	Keeper keeper;
	CHECK(keeper.TurnOff(3));
	CHECK(!keeper.PutBack(1).has_value());  // set to 1 meanwhile (the game's own settings menu)
	CHECK(keeper.OthersFirst() == 1);
	CHECK(!keeper.Tick(1, false, START).has_value());
}

TEST("fast load keeper: the watch waits out a screen still up, and ends WATCH after it")
{
	Keeper keeper;
	CHECK(keeper.TurnOff(2));
	CHECK(keeper.PutBack(0) == std::optional<std::uint32_t>{ 2 });  // the limit: the screen stays up
	// While the screen is up nothing is judged, however long.
	for (auto now = START; now < START + 60s; now += 1s) {
		CHECK(!keeper.Tick(0, true, now).has_value());
	}
	// Down, vsync on: watched for WATCH, then a later 0 is the player's or the game's own, not set back.
	for (auto now = START + 60s; now <= START + 60s + Keeper::WATCH; now += 1s) {
		CHECK(!keeper.Tick(2, false, now).has_value());
	}
	CHECK(!keeper.Tick(0, false, START + 70s).has_value());
	CHECK(keeper.Repairs() == 0);
	// A new screen starts a new watch.
	CHECK(keeper.TurnOff(2));
	CHECK(keeper.PutBack(0).has_value());
	CHECK(keeper.Tick(0, false, START + 90s) == std::optional<std::uint32_t>{ 2 });
	CHECK(keeper.Repairs() == 1);
}
