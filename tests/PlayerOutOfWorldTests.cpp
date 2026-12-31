// A player who dropped out of the world is taken back to their last good spot (src/game/PlayerOutOfWorld.h, which
// PlayerOutOfWorld.cpp follows): in a long walk the game took a player's cell and 3D and never gave them back.

#include "Test.h"

#include "game/PlayerOutOfWorld.h"

#include <limits>

namespace
{
	using namespace PlayerOutOfWorld;

	constexpr float NO_NUMBER = std::numeric_limits<float>::quiet_NaN();
	constexpr float NO_END = std::numeric_limits<float>::infinity();

	const Clock::time_point START = Clock::time_point{} + 1h;

	// Where the long walk's player was last seen.
	constexpr Seen WALKING{ .hasCell = true, .attached = true, .cellX = -12, .cellY = 4, .at = { 0, 0x3C, -45499.0f, 19091.0f, 3093.0f } };
	constexpr Seen INSIDE{ .hasCell = true, .attached = true, .at = { 0x1234, 0, 100.0f, 200.0f, 300.0f } };
	constexpr Seen NOWHERE{ .at = { 0, 0, 1e6f, 1e6f, 3093.0f } };

	Step Run(Watch& a_watch, Clock::duration a_at, const Seen& a_seen, bool a_travels = false, bool a_held = false)
	{
		return a_watch.Frame(START + a_at, a_seen, a_travels, [&] { return a_held; });
	}
}

TEST("out of the world: no cell, or a position that is no number, is out; a border or a loading cell is not")
{
	CHECK(PlaceOf(WALKING) == Place::kGood);
	CHECK(PlaceOf(INSIDE) == Place::kGood);
	CHECK(PlaceOf(NOWHERE) == Place::kOut);
	auto seen = WALKING;
	seen.hasCell = false;  // a good position is no help without a cell
	CHECK(PlaceOf(seen) == Place::kOut);
	for (const float bad : { NO_NUMBER, NO_END, -NO_END }) {
		seen = WALKING;
		seen.at.x = bad;
		CHECK(PlaceOf(seen) == Place::kOut);
		seen = INSIDE;
		seen.at.z = bad;
		CHECK(PlaceOf(seen) == Place::kOut);
	}
	seen = WALKING;
	seen.at.x = -45000.0f;  // over the border, not yet moved to the next cell
	CHECK(PlaceOf(seen) == Place::kBetween);
	seen = WALKING;
	seen.attached = false;  // their own cell, loading
	CHECK(PlaceOf(seen) == Place::kBetween);
	seen.cellX = 0;  // in the cell at 0, 0, which isn't loaded, and not standing in it
	seen.cellY = 0;
	CHECK(PlaceOf(seen) == Place::kOut);
	seen = WALKING;
	seen.at.y = 1e6f;
	CHECK(PlaceOf(seen) == Place::kBetween);  // the game acts on it first
}

TEST("out of the world: a player out for 2 s is taken back to the last good spot, once")
{
	Watch watch;
	CHECK(Run(watch, 0s, WALKING) == Step::kNone);
	CHECK(Run(watch, 1s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 2900ms, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 3s, NOWHERE) == Step::kTakeBack);
	REQUIRE(watch.Kept().has_value());
	CHECK(watch.Kept()->worldspace == 0x3C);
	CHECK(watch.Kept()->x == WALKING.at.x);
	CHECK(watch.Kept()->z == WALKING.at.z);
	CHECK(Run(watch, 3100ms, NOWHERE, true) == Step::kNone);  // on the way
	CHECK(watch.Kept().has_value());
	CHECK(Run(watch, 6s, WALKING) == Step::kBack);
	CHECK(Run(watch, 7s, WALKING) == Step::kNone);
}

TEST("out of the world: who still has a loaded cell at the spot is only moved, anyone else travels")
{
	auto broken = WALKING;
	broken.at.x = broken.at.y = NO_NUMBER;
	CHECK(StillThere(broken, WALKING.at));
	auto next = broken;
	next.cellX += 1;
	CHECK(StillThere(next, WALKING.at));
	auto far = broken;  // the grid's 0, 0, where the game puts a position that is no number
	far.cellX = far.cellY = 0;
	CHECK(!StillThere(far, WALKING.at));
	auto loading = broken;
	loading.attached = false;
	CHECK(!StillThere(loading, WALKING.at));
	CHECK(!StillThere(NOWHERE, WALKING.at));
	CHECK(StillThere(INSIDE, INSIDE.at));
	CHECK(!StillThere(INSIDE, WALKING.at));
	auto other = INSIDE.at;
	other.cell = 0x5678;
	CHECK(!StillThere(INSIDE, other));
}

TEST("out of the world: from a position that is no number a player is taken back at once, but not in a load")
{
	auto broken = WALKING;
	broken.at.x = NO_NUMBER;
	Watch watch;
	Run(watch, 0s, WALKING);
	CHECK(Run(watch, 1s, broken, false, true) == Step::kNone);
	CHECK(Run(watch, 2s, broken) == Step::kTakeBack);
	CHECK(watch.Kept()->x == WALKING.at.x);
	CHECK(Run(watch, 3s, broken) == Step::kNone);  // the second try waits as any
	CHECK(Run(watch, 13s, broken) == Step::kTakeBack);
}

TEST("out of the world: a short gap is left alone, and the 2 s start again")
{
	Watch watch;
	Run(watch, 0s, WALKING);
	CHECK(Run(watch, 1s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 2s, WALKING) == Step::kNone);
	CHECK(Run(watch, 3500ms, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 5s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 5500ms, NOWHERE) == Step::kTakeBack);
}

TEST("out of the world: nothing during a load, a menu or a death, and the 2 s count from its end")
{
	Watch watch;
	Run(watch, 0s, WALKING);
	CHECK(Run(watch, 1s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 10s, NOWHERE, false, true) == Step::kNone);
	CHECK(Run(watch, 60s, NOWHERE, false, true) == Step::kNone);
	CHECK(Run(watch, 61s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 63s, NOWHERE) == Step::kTakeBack);
}

TEST("out of the world: a travel or a loaded save forgets the old spot")
{
	Watch watch;
	Run(watch, 0s, WALKING);
	CHECK(Run(watch, 1s, WALKING, true) == Step::kNone);
	CHECK(!watch.Kept());
	CHECK(Run(watch, 2s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 4s, NOWHERE) == Step::kNoSpot);  // said once
	CHECK(Run(watch, 60s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 61s, INSIDE) == Step::kNone);  // back by themselves: watched again, with the new spot
	CHECK(Run(watch, 62s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 64s, NOWHERE) == Step::kTakeBack);
	CHECK(watch.Kept()->cell == 0x1234);
	watch.Forget();
	CHECK(!watch.Kept());
	CHECK(watch.Tries() == 0);
}

TEST("out of the world: a try that doesn't take is made once more, then never again")
{
	Watch watch;
	Run(watch, 0s, WALKING);
	Run(watch, 1s, NOWHERE);
	CHECK(Run(watch, 3s, NOWHERE) == Step::kTakeBack);
	CHECK(Run(watch, 33s, NOWHERE, true) == Step::kNone);  // the teleport's own time runs out
	CHECK(Run(watch, 34s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 43s, NOWHERE) == Step::kNone);
	CHECK(Run(watch, 44s, NOWHERE) == Step::kTakeBack);
	Run(watch, 74s, NOWHERE, true);
	Run(watch, 75s, NOWHERE);
	CHECK(Run(watch, 85s, NOWHERE) == Step::kGiveUp);
	for (int second = 86; second < 600; ++second) {
		CHECK(Run(watch, std::chrono::seconds{ second }, NOWHERE) == Step::kNone);
	}
}

TEST("out of the world: a spot that throws them out again is no loop, and half a minute in the world starts afresh")
{
	Watch       watch;
	int         taken = 0;
	std::size_t gaveUp = 0;
	// In for 5 s, out until taken back, for ten minutes.
	auto back = START;
	for (auto now = START; now < START + 10min; now += 100ms) {
		const bool in = now - back < 5s;
		const auto step = watch.Frame(now, in ? WALKING : NOWHERE, false, [] { return false; });
		if (step == Step::kTakeBack) {
			++taken;
			back = now;
		}
		gaveUp += step == Step::kGiveUp;
	}
	CHECK(taken == 2);
	CHECK(gaveUp == 1);

	Watch calm;
	Run(calm, 0s, WALKING);
	Run(calm, 1s, NOWHERE);
	CHECK(Run(calm, 3s, NOWHERE) == Step::kTakeBack);
	CHECK(Run(calm, 5s, WALKING) == Step::kBack);
	CHECK(Run(calm, 34s, WALKING) == Step::kNone);
	CHECK(calm.Tries() == 1);
	CHECK(Run(calm, 35s, WALKING) == Step::kNone);
	CHECK(calm.Tries() == 0);
}
