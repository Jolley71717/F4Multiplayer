// The locomotion of a puppet the engine's movement step drives (game/LegsSpeed.h): the speed its body is drawn going, smoothed,
// starts and stops it; the speed fed to its process is 0 standing and at least MoveSync::STOP moving, so the engine's own Speed
// channel (5 u/s) never stops it while ours says it moves; and the watch for legs still under a moving body.

#include "Test.h"

#include "game/LegsSpeed.h"
#include "game/MoveSync.h"

#include <chrono>
#include <cmath>
#include <limits>

namespace
{
	using Clock = LegsSpeed::Clock;
	constexpr float FRAME = 1.0f / 60.0f;

	Clock::time_point At(float a_seconds)
	{
		return Clock::time_point{} + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(1000.0f + a_seconds));
	}
}

TEST("LegsSpeed: the drawn speed is smoothed: a frame's dip is not a stop, a real stop is followed in a quarter second")
{
	LegsSpeed::State state;
	CHECK(LegsSpeed::Smooth(state, 400.0f, FRAME) == 400.0f);  // its first: as it is
	// A frame at 0 (the body ahead of its path, or just put on it) in a run.
	const float dipped = LegsSpeed::Smooth(state, 0.0f, FRAME);
	CHECK(dipped > MoveSync::START);
	CHECK(LegsSpeed::Smooth(state, 400.0f, FRAME) > dipped);
	// Stopped: below STOP within a quarter second.
	float t = 0.0f;
	while (LegsSpeed::Smooth(state, 0.0f, FRAME) >= MoveSync::STOP && t < 2.0f) {
		t += FRAME;
	}
	CHECK(t < 0.3f);
	// No time: unchanged; not finite: ignored.
	const float before = state.speed;
	CHECK(LegsSpeed::Smooth(state, 500.0f, 0.0f) == before);
	CHECK(LegsSpeed::Smooth(state, std::numeric_limits<float>::quiet_NaN(), FRAME) == before);
	CHECK(LegsSpeed::Smooth(state, -5.0f, 10.0f) >= 0.0f);
}

TEST("LegsSpeed: fed 0 standing and at least STOP moving: the engine's 5 u/s crossing only with ours")
{
	CHECK(LegsSpeed::Fed(false, 300.0f) == 0.0f);
	CHECK(LegsSpeed::Fed(false, 3.0f) == 0.0f);
	CHECK(LegsSpeed::Fed(true, 0.0f) == MoveSync::STOP);
	CHECK(LegsSpeed::Fed(true, 2.0f) == MoveSync::STOP);
	CHECK(LegsSpeed::Fed(true, 350.0f) == 350.0f);
	CHECK(LegsSpeed::Fed(true, std::numeric_limits<float>::infinity()) == MoveSync::STOP);
	static_assert(MoveSync::STOP > 5.0f);  // the engine's Speed channel stops it below 5 u/s (+DF3710)
}

TEST("LegsSpeed: property: a run with dips to 0 every few frames never stops its locomotion")
{
	// MoveSync's rule on the smoothed speed: start above START, stop below STOP.
	LegsSpeed::State state;
	bool             moving = false;
	int              stops = 0;
	for (int i = 0; i < 600; ++i) {
		const float drawn = i % 7 == 3 || i % 11 == 5 ? 0.0f : 380.0f;
		const float speed = LegsSpeed::Smooth(state, drawn, FRAME);
		if (!moving && speed > MoveSync::START) {
			moving = true;
		} else if (moving && speed < MoveSync::STOP) {
			moving = false;
			++stops;
		}
		CHECK(!moving || LegsSpeed::Fed(moving, drawn) >= MoveSync::STOP);
	}
	CHECK(moving);
	CHECK(stops == 0);
}

TEST("LegsSpeed: the watch warns once an episode of moving fast with no footstep, a line at most every WARN_GAP")
{
	LegsSpeed::Watch watch;
	std::uint32_t    feet = 0;
	float            t = 0.0f;
	CHECK(LegsSpeed::Look(watch, 0.0f, 0.0f, feet, At(t)) == LegsSpeed::Seen::kNone);  // starts the watch
	// Walking with steps every 0.4 s: never.
	int seen = 0;
	for (int i = 0; i < 300; ++i) {
		t += FRAME;
		if (i % 24 == 0) {
			++feet;
		}
		seen += LegsSpeed::Look(watch, 150.0f, FRAME, feet, At(t)) != LegsSpeed::Seen::kNone;
	}
	CHECK(seen == 0);
	// Gliding with no steps: one episode, logged, after FOR.
	float first = -1.0f;
	int   logged = 0;
	for (int i = 0; i < 300; ++i) {
		t += FRAME;
		const auto look = LegsSpeed::Look(watch, 150.0f, FRAME, feet, At(t));
		if (look != LegsSpeed::Seen::kNone && first < 0.0f) {
			first = t;
		}
		seen += look != LegsSpeed::Seen::kNone;
		logged += look == LegsSpeed::Seen::kGlideLogged;
	}
	CHECK(seen == 1);
	CHECK(logged == 1);
	// Stopped, then gliding again within WARN_GAP: counted, not logged.
	for (int i = 0; i < 30; ++i) {
		t += FRAME;
		(void)LegsSpeed::Look(watch, 0.0f, FRAME, feet, At(t));
	}
	seen = 0;
	logged = 0;
	for (int i = 0; i < 200; ++i) {
		t += FRAME;
		const auto look = LegsSpeed::Look(watch, 150.0f, FRAME, feet, At(t));
		seen += look != LegsSpeed::Seen::kNone;
		logged += look == LegsSpeed::Seen::kGlideLogged;
	}
	CHECK(seen == 1);
	CHECK(logged == 0);
	// After WARN_GAP a new episode is logged again.
	t += LegsSpeed::WARN_GAP;
	(void)LegsSpeed::Look(watch, 0.0f, LegsSpeed::WARN_GAP, feet, At(t));
	logged = 0;
	for (int i = 0; i < 200; ++i) {
		t += FRAME;
		logged += LegsSpeed::Look(watch, 150.0f, FRAME, feet, At(t)) == LegsSpeed::Seen::kGlideLogged;
	}
	CHECK(logged == 1);
}

TEST("LegsSpeed: the watch: slow, briefly fast, or a single leap is no episode")
{
	LegsSpeed::Watch watch;
	float            t = 0.0f;
	(void)LegsSpeed::Look(watch, 0.0f, 0.0f, 0, At(t));
	int seen = 0;
	for (int i = 0; i < 600; ++i) {  // creeping at 4 u/s (under the engine's moving line), no steps seen
		t += FRAME;
		seen += LegsSpeed::Look(watch, 4.0f, FRAME, 0, At(t)) != LegsSpeed::Seen::kNone;
	}
	for (int i = 0; i < 50; ++i) {  // fast under a second
		t += FRAME;
		seen += LegsSpeed::Look(watch, 300.0f, FRAME, 0, At(t)) != LegsSpeed::Seen::kNone;
	}
	t += FRAME;
	seen += LegsSpeed::Look(watch, 0.0f, FRAME, 0, At(t)) != LegsSpeed::Seen::kNone;
	t += FRAME;
	seen += LegsSpeed::Look(watch, 200000.0f, FRAME, 0, At(t)) != LegsSpeed::Seen::kNone;  // a teleport in one frame
	t += FRAME;
	seen += LegsSpeed::Look(watch, 0.0f, FRAME, 0, At(t)) != LegsSpeed::Seen::kNone;
	CHECK(seen == 0);
	// A long gap (a pause) counts at most FOR of it.
	t += 30.0f;
	CHECK(LegsSpeed::Look(watch, 100.0f, 30.0f, 0, At(t)) == LegsSpeed::Seen::kNone);
}
