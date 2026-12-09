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

// The keeper (FastLoadCap::Keeper): fast loading only puts back the vsync it took itself (GitHub #723, not reproduced: a
// game left with no vsync runs fast). Intervals as the engine sets them: 3 on a 144 Hz screen, 2 on a 64 Hz one.
using FastLoadCap::Keeper;

namespace
{
	// Another mod that turns vsync off for loading screens, as one would write it: saves what it finds as the screen
	// opens, puts that back as it closes.
	struct OtherMod
	{
		std::uint32_t saved = 0;
		void          Open(std::uint32_t& a_interval) { saved = a_interval, a_interval = 0; }
		void          Close(std::uint32_t& a_interval) { a_interval = saved; }
	};

	// Fast loading up to 0.26.1, line for line (FastLoad.cpp's Apply before the keeper): on kOff it saved whatever interval
	// it found and set 0; on every change that restores vsync it wrote the saved one back.
	struct OldFastLoad
	{
		Cap           cap;
		std::uint32_t savedInterval = 1;
		void          Apply(Change a_change, std::uint32_t& a_interval)
		{
			if (a_change == Change::kOff) {
				savedInterval = a_interval;
				a_interval = 0;
			} else if (FastLoadCap::RestoresVsync(a_change)) {
				a_interval = savedInterval;
			}
		}
	};

	// Fast loading now: the same decision, the keeper choosing what is written.
	struct NewFastLoad
	{
		Cap    cap;
		Keeper keeper;
		void   Apply(Change a_change, std::uint32_t& a_interval)
		{
			if (a_change == Change::kOff) {
				if (keeper.TurnOff(a_interval)) {
					a_interval = 0;
				}
			} else if (FastLoadCap::RestoresVsync(a_change)) {
				if (const auto value = keeper.PutBack(a_interval)) {
					a_interval = *value;
				}
			}
		}
	};

	// One loading screen with the other mod registered first (the menu event reaches the sinks in the order they
	// registered, opening and closing alike). The interval after it.
	template <class Fast>
	std::uint32_t OtherModFirst(Fast& a_ours, OtherMod& a_other, std::uint32_t a_interval, Clock::time_point a_at)
	{
		a_other.Open(a_interval);
		a_ours.Apply(a_ours.cap.Opened(true, 20s, a_at), a_interval);
		a_other.Close(a_interval);
		a_ours.Apply(a_ours.cap.Closed(), a_interval);
		return a_interval;
	}
}

TEST("fast load keeper: the old put-back left vsync off for good after one screen with another mod heard first")
{
	// The proof the change is needed: the sequence played through the old code, then the same through the keeper.
	OldFastLoad old;
	OtherMod    other;
	std::uint32_t interval = 3;
	interval = OtherModFirst(old, other, interval, START);
	CHECK(interval == 0);  // the other mod put its 3 back, then the old code wrote the 0 it had found: no vsync
	// And it stays so: the next screen the other mod saves that 0, and the old code saves it too.
	interval = OtherModFirst(old, other, interval, START + 1min);
	CHECK(interval == 0);

	NewFastLoad now;
	OtherMod    other2;
	interval = 3;
	for (int screen = 0; screen < 5; ++screen) {
		interval = OtherModFirst(now, other2, interval, START + std::chrono::minutes(screen));
		CHECK(interval == 3);  // found off: nothing taken, nothing put back; the other mod's 3 stands
	}
	CHECK(now.keeper.FoundOff() == 5);
	CHECK(now.keeper.OffAgain() == 0);
}

TEST("fast load keeper: a normal load takes the interval and puts the same one back")
{
	Keeper keeper;
	CHECK(keeper.TurnOff(3));
	CHECK(keeper.Taken() == 3);
	CHECK(keeper.PutBack(0) == std::optional<std::uint32_t>{ 3 });
	CHECK(keeper.Taken() == 0);
	CHECK(!keeper.PutBack(3).has_value());  // twice: nothing
	for (auto now = START; now < START + 20s; now += 1s) {
		CHECK(!keeper.Tick(3, false, now));
	}
	CHECK(!keeper.Uncapped());
	CHECK(keeper.OffAgain() == 0);
	CHECK(keeper.OthersFirst() == 0);
}

TEST("fast load keeper: vsync already off as a screen opens is left off, and never 'put back' as 0")
{
	std::uint32_t interval = 0;
	Keeper        keeper;
	CHECK(!keeper.TurnOff(interval));
	CHECK(keeper.FoundOff() == 1);
	CHECK(!keeper.PutBack(interval).has_value());
	// The player's own settings: no vsync, said once after UNCAPPED_AFTER ticks out of loading screens, never changed.
	int said = 0;
	for (auto i = 0u; i < 3 * Keeper::UNCAPPED_AFTER; ++i) {
		CHECK(!keeper.Tick(interval, false, START + std::chrono::seconds(i)));
		said += keeper.Uncapped() ? 1 : 0;
	}
	CHECK(said == 1);
	CHECK(keeper.OffAgain() == 0);
}

TEST("fast load keeper: another mod heard after ours puts our 0 back: counted for the log, never changed")
{
	// Ours first: we take 3, the other saves our 0; we put 3 back, then the other writes its 0. The old code did the same;
	// the keeper only says so (Tick true once per screen) and writes nothing.
	std::uint32_t interval = 3;
	NewFastLoad   ours;
	OtherMod      other;
	for (int screen = 0; screen < 3; ++screen) {
		const auto at = START + std::chrono::minutes(screen);
		ours.Apply(ours.cap.Opened(true, 20s, at), interval);
		other.Open(interval);
		ours.Apply(ours.cap.Closed(), interval);
		other.Close(interval);
		int said = 0;
		for (auto now = at + 1s; now < at + 10s; now += 1s) {
			said += ours.keeper.Tick(interval, false, now) ? 1 : 0;
		}
		CHECK(said == (screen == 0 ? 1 : 0));  // after the first screen vsync is 0 as the next opens: found off, nothing taken
		CHECK(interval == 0);
	}
	CHECK(ours.keeper.OffAgain() == 1);
	CHECK(ours.keeper.FoundOff() == 2);
}

TEST("fast load keeper: a writer that set the interval while we had it off is counted, and what we took goes back")
{
	Keeper keeper;
	CHECK(keeper.TurnOff(3));
	CHECK(keeper.PutBack(1) == std::optional<std::uint32_t>{ 3 });  // set to 1 meanwhile: the old code put its 3 back too
	CHECK(keeper.OthersFirst() == 1);
	CHECK(!keeper.Tick(3, false, START));
}

TEST("fast load keeper: the watch waits out a screen still up, and ends WATCH after it")
{
	Keeper keeper;
	CHECK(keeper.TurnOff(2));
	CHECK(keeper.PutBack(0) == std::optional<std::uint32_t>{ 2 });  // the limit: the screen stays up
	// While the screen is up nothing is judged, however long.
	for (auto now = START; now < START + 60s; now += 1s) {
		CHECK(!keeper.Tick(0, true, now));
	}
	// Down, vsync on: watched for WATCH, then a later 0 is the player's or the game's own, not counted.
	for (auto now = START + 60s; now <= START + 60s + Keeper::WATCH; now += 1s) {
		CHECK(!keeper.Tick(2, false, now));
	}
	CHECK(!keeper.Tick(0, false, START + 70s));
	CHECK(keeper.OffAgain() == 0);
	// A new screen starts a new watch.
	CHECK(keeper.TurnOff(2));
	CHECK(keeper.PutBack(0).has_value());
	CHECK(keeper.Tick(0, false, START + 90s));
	CHECK(keeper.OffAgain() == 1);
}
