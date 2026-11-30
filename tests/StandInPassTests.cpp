#include "Test.h"

#include "game/StandInPass.h"

#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

// Our player is let through a friend's stand-in it is held by, or that is put inside its body (StandInPass::Frame), called
// once a frame for each stand-in as RemotePlayers does.
namespace
{
	using namespace std::chrono_literals;
	using StandInPass::Clock;
	using StandInPass::Point;
	using StandInPass::State;
	using StandInPass::Us;
	using StandInPass::Why;

	constexpr float CLEAR = StandInSpace::CLEAR;
	constexpr float BODIES = 56.0f;  // two bodies touching, as measured in a game
	constexpr auto  FRAME = 16ms;

	const auto start = Clock::time_point{} + 1h;

	struct Run
	{
		int               begins = 0;  // times we were let through
		int               ends = 0;    // times it was solid again
		bool              through = false;
		Clock::time_point now = start;
	};

	void Hold(Run& a_run, State& a_state, const Point& a_friend, const Us& a_us, int a_frames, float a_clear = CLEAR)
	{
		for (int i = 0; i < a_frames; ++i) {
			a_run.now += FRAME;
			a_run.through = StandInPass::Frame(a_state, a_friend, a_us, a_clear, a_run.now);
			a_run.begins += a_state.began;
			a_run.ends += a_state.ended;
		}
	}

	constexpr int FramesIn(std::chrono::milliseconds a_time)
	{
		return static_cast<int>(a_time / FRAME);
	}

	// Facing +y, pushing ahead at full.
	Us Pushing(const Point& a_at = {})
	{
		return { .at = a_at, .heading = 0.0f, .inputX = 0.0f, .inputY = 1.0f };
	}

	Us Standing(const Point& a_at = {})
	{
		return { .at = a_at, .heading = 0.0f };
	}
}

TEST("stand-in pass: pushed at dead-centre, we are let through after PASS_AFTER, not before")
{
	State       state;
	Run         run;
	const Point there{ 100.0f, 200.0f + BODIES, 30.0f };
	const Us    us = Pushing({ 100.0f, 200.0f, 30.0f });

	Hold(run, state, there, us, FramesIn(StandInPass::PASS_AFTER) - 2);
	CHECK(!run.through);
	CHECK(run.begins == 0);

	Hold(run, state, there, us, 4);
	CHECK(run.through);
	CHECK(run.begins == 1);
	CHECK(state.why == Why::kPushed);
	CHECK(StandInPass::Pushed(state, run.now) >= StandInPass::PASS_AFTER);

	// and stays through while we walk on through where they stand
	Hold(run, state, there, us, FramesIn(1s));
	CHECK(run.through);
	CHECK(run.begins == 1);
	CHECK(run.ends == 0);
}

TEST("stand-in pass: jostled about while held still counts as held (no stillness asked for)")
{
	State       state;
	Run         run;
	const Point there{ 0.0f, BODIES, 0.0f };
	// Shoved a few units this way and that each frame by the crowd round us, the stick held at it all along.
	for (int i = 0; i < FramesIn(StandInPass::PASS_AFTER) + 4; ++i) {
		const float wobble = (i % 2 ? 1.0f : -1.0f) * 8.0f;
		Hold(run, state, there, Pushing({ wobble, (i % 3) * -3.0f, 0.0f }), 1);  // touching, never inside
	}
	CHECK(run.through);
	CHECK(run.begins == 1);
}

TEST("stand-in pass: a friend to one side of a gap narrower than our body counts (80 degrees), one behind us does not")
{
	const float a = 75.0f * std::numbers::pi_v<float> / 180.0f;
	// Two friends at 75 degrees either side of the way we push, touching us: we are wedged between them.
	for (const float side : { -1.0f, 1.0f }) {
		State       state;
		Run         run;
		const Point there{ side * BODIES * std::sin(a), BODIES * std::cos(a), 0.0f };
		Hold(run, state, there, Pushing(), FramesIn(2s));
		CHECK(run.through);
	}
	// Behind us, or beside us at a right angle: our push does not press on it.
	for (const Point there : { Point{ 0.0f, -BODIES, 0.0f }, Point{ BODIES, 0.0f, 0.0f }, Point{ -BODIES, -1.0f, 0.0f } }) {
		State state;
		Run   run;
		Hold(run, state, there, Pushing(), FramesIn(3s));
		CHECK(!run.through);
		CHECK(run.begins == 0);
	}
}

TEST("stand-in pass: the way we push counts, not the way we look")
{
	const float quarter = std::numbers::pi_v<float> / 2.0f;
	const Point there{ BODIES, 0.0f, 0.0f };  // along +x from us
	// facing +y and pushing to our right: at it
	{
		State state;
		Run   run;
		Hold(run, state, there, { .at = {}, .heading = 0.0f, .inputX = 1.0f, .inputY = 0.0f }, FramesIn(2s));
		CHECK(run.through);
	}
	// facing it and pushing back, away from it: nothing
	{
		State state;
		Run   run;
		Hold(run, state, there, { .at = {}, .heading = quarter, .inputX = 0.0f, .inputY = -1.0f }, FramesIn(3s));
		CHECK(!run.through);
	}
	// a stick barely off its middle (under PUSHED) is not a push
	{
		State state;
		Run   run;
		Hold(run, state, there, { .at = {}, .heading = quarter, .inputX = 0.0f, .inputY = 0.15f }, FramesIn(3s));
		CHECK(!run.through);
	}
	// a slow walk is (a single stand-in held a slow walk at it dead-centre on the rig)
	{
		State state;
		Run   run;
		Hold(run, state, there, { .at = {}, .heading = quarter, .inputX = 0.0f, .inputY = 0.4f }, FramesIn(2s));
		CHECK(run.through);
	}
}

TEST("stand-in pass: a push let go of briefly is still one push; a longer let-go starts it again")
{
	const Point there{ 0.0f, BODIES, 0.0f };
	// Pushed for most of the wait, let go for a moment under LAPSE, pushed again: through at PASS_AFTER from the start.
	{
		State state;
		Run   run;
		Hold(run, state, there, Pushing(), FramesIn(1000ms));
		Hold(run, state, there, Standing(), FramesIn(200ms));
		Hold(run, state, there, Pushing(), FramesIn(400ms));
		CHECK(run.through);
	}
	// Let go for longer than LAPSE: the wait starts again.
	{
		State state;
		Run   run;
		Hold(run, state, there, Pushing(), FramesIn(1000ms));
		Hold(run, state, there, Standing(), FramesIn(StandInPass::LAPSE) + 4);
		Hold(run, state, there, Pushing(), FramesIn(1000ms));
		CHECK(!run.through);
		Hold(run, state, there, Pushing(), FramesIn(600ms));
		CHECK(run.through);
	}
}

TEST("stand-in pass: one put inside our body lets us through at once, whatever we do, so it never pushes us out")
{
	for (const float apart : { 0.0f, 0.5f, 20.0f, 40.0f, StandInPass::Inside(CLEAR) - 0.5f }) {
		State state;
		Run   run;
		Hold(run, state, { apart, 0.0f, 5.0f }, Standing(), 1);
		CHECK(run.through);
		CHECK(state.why == Why::kInside);
		CHECK(run.begins == 1);
	}
	// StandInSpace's step out from our very spot (a friend come onto it) is inside a body's touch: let through too.
	{
		State state;
		Run   run;
		Hold(run, state, { 0.0f, StandInSpace::CLEAR, 0.0f }, Standing(), 1);
		CHECK(run.through);
	}
	// Two bodies touching are not inside one another: that one stays solid while we stand.
	{
		State state;
		Run   run;
		Hold(run, state, { 0.0f, BODIES, 0.0f }, Standing(), FramesIn(5s));
		CHECK(!run.through);
	}
}

TEST("stand-in pass: pushed into, a stand-in is a body for PASS_AFTER; deeper than a push gets, or into us while we push away, it lets us through at once")
{
	constexpr float RUN_INTO = 43.2f;  // how close pushing into one presses us (on the rig: 43.2 to 46, walking or running)
	REQUIRE(RUN_INTO > StandInPass::Deep(CLEAR));
	REQUIRE(RUN_INTO < StandInPass::Inside(CLEAR));
	// running at it: held a moment, then through
	{
		State state;
		Run   run;
		Hold(run, state, { 0.0f, RUN_INTO, 0.0f }, Pushing(), FramesIn(StandInPass::PASS_AFTER) - 2);
		CHECK(!run.through);
		Hold(run, state, { 0.0f, RUN_INTO, 0.0f }, Pushing(), 4);
		CHECK(run.through);
		CHECK(state.why == Why::kPushed);
	}
	// as close while pushing away from it, or along past it: it came to us
	for (const Us us : { Us{ .heading = 0.0f, .inputY = -1.0f }, Us{ .heading = 0.0f, .inputX = 1.0f } }) {
		State state;
		Run   run;
		Hold(run, state, { 0.0f, RUN_INTO, 0.0f }, us, 1);
		CHECK(run.through);
		CHECK(state.why == Why::kInside);
	}
	// deeper than a run gets, even while pushing at it: through at once (StandInSpace's step out from our spot among them)
	for (const float apart : { 10.0f, StandInSpace::CLEAR, StandInPass::Deep(CLEAR) - 0.5f }) {
		State state;
		Run   run;
		Hold(run, state, { 0.0f, apart, 0.0f }, Pushing(), 1);
		CHECK(run.through);
		CHECK(state.why == Why::kInside);
	}
}

TEST("stand-in pass: solid again only once clear of it, and never while it is in our body")
{
	State state;
	Run   run;
	const Point there{ 0.0f, BODIES, 0.0f };
	Hold(run, state, there, Pushing(), FramesIn(2s));
	REQUIRE(run.through);
	// walking through where they stand: inside, then out the other side
	for (float y = 0.0f; y < BODIES + StandInPass::Apart(CLEAR) - 1.0f; y += 4.0f) {
		Hold(run, state, there, Pushing({ 0.0f, y, 0.0f }), 1);
		CHECK(run.through);
	}
	CHECK(run.ends == 0);
	Hold(run, state, there, Pushing({ 0.0f, BODIES + StandInPass::Apart(CLEAR) + 1.0f, 0.0f }), 1);
	CHECK(!run.through);
	CHECK(run.ends == 1);
	// and solid from then on as we walk on, the push not timed toward it any more (it is behind us)
	Hold(run, state, there, Pushing({ 0.0f, 300.0f, 0.0f }), FramesIn(3s));
	CHECK(!run.through);
	CHECK(run.begins == 1);
}

TEST("stand-in pass: a friend standing still inside us stays passable; one that walks off is solid again")
{
	State state;
	Run   run;
	Hold(run, state, { 10.0f, 10.0f, 0.0f }, Standing(), FramesIn(5s));
	CHECK(run.through);
	CHECK(run.begins == 1);
	CHECK(run.ends == 0);
	Hold(run, state, { 10.0f, 200.0f, 0.0f }, Standing(), 1);
	CHECK(!run.through);
	CHECK(run.ends == 1);
}

TEST("stand-in pass: on another floor nothing counts, and through ends")
{
	{
		State state;
		Run   run;
		Hold(run, state, { 0.0f, 10.0f, StandInSpace::TALL + 1.0f }, Pushing(), FramesIn(3s));
		CHECK(!run.through);
	}
	{
		State state;
		Run   run;
		Hold(run, state, { 0.0f, 10.0f, 0.0f }, Standing(), 1);
		REQUIRE(run.through);
		Hold(run, state, { 0.0f, 10.0f, -StandInSpace::TALL - 1.0f }, Standing(), 1);
		CHECK(!run.through);
		CHECK(run.ends == 1);
	}
}

TEST("stand-in pass: in power armor the body's room is wider")
{
	const float armor = StandInSpace::CLEAR_ARMOR;
	// 60 units: inside in power armor (two suits touch further apart), only touching out of it
	{
		State state;
		Run   run;
		Hold(run, state, { 0.0f, 60.0f, 0.0f }, Standing(), 1, armor);
		CHECK(run.through);
	}
	{
		State state;
		Run   run;
		Hold(run, state, { 0.0f, 60.0f, 0.0f }, Standing(), 1, CLEAR);
		CHECK(!run.through);
	}
	// a push at a suit touching us counts in its reach
	{
		State state;
		Run   run;
		Hold(run, state, { 0.0f, 85.0f, 0.0f }, Pushing(), FramesIn(2s), armor);
		CHECK(run.through);
	}
}

TEST("stand-in pass: any number of friends round us: each is judged alone, and every one we push at lets us through")
{
	// Five friends in a ring touching us, the way out ahead of us between two of them (a crowd in a doorway).
	std::vector<Point> ring;
	for (int i = 0; i < 5; ++i) {
		const float t = (36.0f + 72.0f * i) * std::numbers::pi_v<float> / 180.0f;  // none dead ahead: 36 degrees either side of it
		ring.push_back({ BODIES * std::sin(t), BODIES * std::cos(t), 0.0f });
	}
	std::vector<State> states(ring.size());
	auto               now = start;
	for (int f = 0; f < FramesIn(2s); ++f) {
		now += FRAME;
		for (std::size_t i = 0; i < ring.size(); ++i) {
			StandInPass::Frame(states[i], ring[i], Pushing(), CLEAR, now);
		}
	}
	// the two either side of the way ahead let us through; the ones beside and behind us are left as they are
	CHECK(states[0].through);
	CHECK(states[4].through);
	CHECK(!states[1].through);
	CHECK(!states[2].through);
	CHECK(!states[3].through);
}

TEST("stand-in pass: not numbers change nothing")
{
	const float nan = std::numeric_limits<float>::quiet_NaN();
	{
		State state;
		Run   run;
		Hold(run, state, { nan, 0.0f, 0.0f }, Pushing(), FramesIn(3s));
		CHECK(!run.through);
	}
	// let through, then a frame of not numbers: still through (made solid then, it could push us out)
	{
		State state;
		Run   run;
		Hold(run, state, { 0.0f, 10.0f, 0.0f }, Standing(), 1);
		REQUIRE(run.through);
		Hold(run, state, { 0.0f, 10.0f, 0.0f }, { .at = {}, .heading = nan }, 1);
		CHECK(run.through);
		CHECK(run.ends == 0);
		Hold(run, state, { 0.0f, 10.0f, 0.0f }, Standing(), 1, nan);
		CHECK(run.through);
	}
}

TEST("stand-in pass: the controller's flag is set while through, and taken off only when it is ours and the stand-in is up")
{
	using StandInPass::Flag;
	using StandInPass::FlagDo;
	CHECK(FlagDo(true, false, false, false) == Flag::kSet);
	CHECK(FlagDo(true, true, true, false) == Flag::kLeave);
	CHECK(FlagDo(true, true, false, true) == Flag::kLeave);  // a down of its own set it: nothing to do
	CHECK(FlagDo(false, true, true, false) == Flag::kClear);
	CHECK(FlagDo(false, true, false, false) == Flag::kLeave);  // not ours (the engine's)
	CHECK(FlagDo(false, true, true, true) == Flag::kLeave);    // down: the engine's end of the down takes it off
	CHECK(FlagDo(false, false, false, false) == Flag::kLeave);
}
