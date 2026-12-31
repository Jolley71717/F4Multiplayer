#include "Test.h"

#include "game/ClipSync.h"

#include <limits>

using ClipSync::Info;
using ClipSync::OPEN;
using ClipSync::Stuck;

namespace
{
	constexpr float INF = std::numeric_limits<float>::infinity();
	constexpr float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();

	// A clip of a_length, between two of its sync points.
	Info Clip(float a_length, float a_start, float a_end, bool a_loops = true)
	{
		Info info{};
		info.length = a_length;
		info.start = a_start;
		info.end = a_end;
		info.startPoint = 1;
		info.endPoint = 2;
		info.loops = a_loops;
		return info;
	}

	// A leader of 1 s at a_time that has no sync point after it (its last is at a_start) ...
	Info PastItsLast(float a_time, float a_start)
	{
		auto info = Clip(1.0f, a_start, 1.0f);
		info.time = a_time;
		info.endPoint = OPEN;
		return info;
	}

	// ... or none before it (its first is at a_end).
	Info BeforeItsFirst(float a_time, float a_end)
	{
		auto info = Clip(1.0f, 0.0f, a_end);
		info.time = a_time;
		info.startPoint = OPEN;
		return info;
	}
}

TEST("clip sync: a looping clip of no length is never put into the engine's loops")
{
	// The rig's freeze: the leader is 0.4 s before its first sync point, and the clip has no length to go back by.
	CHECK(Stuck(Clip(0.0f, 0.0f, 0.0f), BeforeItsFirst(0.1f, 0.5f)) == 0.0f);
	// The other loop: 0.4 s past its last one. The time is the clip's end, as for one that doesn't loop.
	CHECK(Stuck(Clip(0.0f, 0.0f, 0.0f), PastItsLast(0.9f, 0.5f)) == 0.0f);
	CHECK(Stuck(Clip(0.0f, 0.2f, 0.3f), PastItsLast(0.9f, 0.5f)) == 0.3f);
}

TEST("clip sync: clips with a length are the engine's")
{
	CHECK(!Stuck(Clip(1.2f, 0.0f, 0.2f), BeforeItsFirst(0.1f, 0.5f)));  // one round back
	CHECK(!Stuck(Clip(1.2f, 1.0f, 1.2f), PastItsLast(0.9f, 0.5f)));
	CHECK(!Stuck(Clip(0.01f, 0.0f, 0.0f), BeforeItsFirst(0.1f, 0.5f)));  // forty rounds: they end
	CHECK(!Stuck(Clip(0.01f, 0.0f, 0.0f), PastItsLast(0.9f, 0.5f)));
}

TEST("clip sync: where the engine enters no loop, a clip of no length is left to it")
{
	const auto none = Clip(0.0f, 0.0f, 0.0f);
	CHECK(!Stuck(Clip(0.0f, 0.0f, 0.0f, false), BeforeItsFirst(0.1f, 0.5f)));  // it doesn't loop
	CHECK(!Stuck(Clip(0.0f, 0.0f, 0.0f, false), PastItsLast(0.9f, 0.5f)));
	CHECK(!Stuck(none, BeforeItsFirst(0.5f, 0.5f)));  // the leader is at its point: the time is 0, not below
	CHECK(!Stuck(none, PastItsLast(0.5f, 0.5f)));
	auto between = Clip(1.0f, 0.2f, 0.8f);
	between.time = 0.5f;
	CHECK(!Stuck(none, between));  // the leader has a point on either side
	CHECK(!Stuck(none, BeforeItsFirst(0.7f, 0.5f)));  // its time isn't between the two: found another way
	auto open = none;
	open.startPoint = open.endPoint = OPEN;
	CHECK(!Stuck(open, BeforeItsFirst(0.1f, 0.5f)));  // the clip has no points at all: matched by its length
}

TEST("clip sync: a length or a time no loop can end on")
{
	CHECK(Stuck(Clip(-1.0f, 0.0f, 0.0f), BeforeItsFirst(0.1f, 0.5f)) == 0.0f);
	CHECK(Stuck(Clip(-1.0f, 0.0f, 0.3f), PastItsLast(0.9f, 0.5f)) == 0.3f);
	CHECK(Stuck(Clip(NOT_A_NUMBER, 0.0f, 0.0f), BeforeItsFirst(0.1f, 0.5f)) == 0.0f);
	CHECK(Stuck(Clip(1e-30f, 0.0f, 0.0f), BeforeItsFirst(0.1f, 0.5f)) == 0.0f);  // adding it changes nothing
	CHECK(Stuck(Clip(1.0f, 0.0f, -INF), BeforeItsFirst(0.1f, 0.5f)) == 0.0f);
	CHECK(Stuck(Clip(1.0f, INF, 0.3f), PastItsLast(0.9f, 0.5f)) == 0.3f);
	// A time that isn't a number: the second loop's test (comiss, jb) takes it for below 0 each round, the first is never entered.
	CHECK(Stuck(Clip(1.0f, 0.0f, NOT_A_NUMBER), BeforeItsFirst(0.1f, 0.5f)) == 0.0f);
	CHECK(!Stuck(Clip(1.0f, NOT_A_NUMBER, 0.3f), PastItsLast(0.9f, 0.5f)));
	CHECK(!Stuck(Clip(0.0f, 0.0f, 0.0f), BeforeItsFirst(NOT_A_NUMBER, 0.5f)));  // the leader's: the engine finds it another way
}
