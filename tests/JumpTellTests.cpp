#include "Test.h"

#include "game/JumpTell.h"

#include <chrono>

// When a puppet's graph is told its friend left the ground or landed (src/game/JumpTell.h): not on a flicker of their state.

namespace
{
	using namespace std::chrono_literals;
	using JumpTell::Tell;

	// Feeds one state, keeping whether a jump or fall is told and not landed as Puppets keeps it in appliedFlags.
	struct Graph
	{
		JumpTell::Air            air;
		bool                     told = false;
		JumpTell::Clock::time_point t{};

		Tell Feed(bool a_inAir, float a_z, std::chrono::milliseconds a_after, bool a_jumping = false)
		{
			t += a_after;
			const auto tell = JumpTell::Next(air, told, a_inAir, a_jumping, a_z, t);
			told = tell == Tell::kStart || tell == Tell::kFall || (told && tell != Tell::kLand);
			return tell;
		}
	};
}

TEST("jump tell: the rig's flicker on the flat (in the air for a state or two, every 30 to 300 ms) is told nothing")
{
	Graph g;
	int   told = 0;
	for (int i = 0; i < 86; ++i) {
		told += g.Feed(true, 100.0f, 33ms) != Tell::kNone;
		told += g.Feed(true, 100.5f, 33ms) != Tell::kNone;  // two states in the air
		told += g.Feed(false, 100.0f, 33ms) != Tell::kNone;
		told += g.Feed(false, 100.0f, std::chrono::milliseconds(30 + (i * 37) % 270)) != Tell::kNone;
	}
	CHECK(told == 0);
	CHECK(!g.told);
}

TEST("jump tell: a jump that comes as kInAir alone (its kJumping missed) is told a jump as it rises, and lands once")
{
	Graph g;
	CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 6.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 24.0f, 33ms) == Tell::kStart);  // risen 18 u since it left the ground at 6, 33 ms after
	CHECK(g.Feed(true, 40.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 50.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 20.0f, 300ms) == Tell::kNone);
	CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kLand);
	CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kNone);
}

TEST("jump tell: a jump whose kJumping came is told at once")
{
	Graph g;
	CHECK(g.Feed(true, 0.0f, 33ms, true) == Tell::kStart);
	CHECK(g.Feed(true, 10.0f, 33ms) == Tell::kNone);
}

TEST("jump tell: off a ledge is told a fall once they have been in the air long enough, and its landing")
{
	Graph g;
	CHECK(g.Feed(true, 100.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 98.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 92.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 82.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 70.0f, 33ms) == Tell::kNone);  // 132 ms in the air
	CHECK(g.Feed(true, 55.0f, 33ms) == Tell::kFall);  // 165 ms
	CHECK(g.Feed(true, 40.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kLand);
}

TEST("jump tell: a long fall's own flicker back to the ground and up again lands it and falls again, not each state")
{
	Graph g;
	g.Feed(true, 500.0f, 0ms);
	CHECK(g.Feed(true, 480.0f, 200ms) == Tell::kFall);
	CHECK(g.Feed(false, 470.0f, 33ms) == Tell::kLand);
	CHECK(g.Feed(true, 460.0f, 33ms) == Tell::kNone);  // in the air again: a new time off the ground
	CHECK(g.Feed(true, 400.0f, 160ms) == Tell::kFall);
}

TEST("jump tell: running up stairs with the state flickering is no jump (a step is under the rise)")
{
	Graph g;
	float z = 0.0f;
	int   starts = 0;
	for (int i = 0; i < 40; ++i) {
		z += 6.0f;  // up 180 u/s
		starts += g.Feed(i % 3 == 0, z, 33ms) == Tell::kStart;
	}
	CHECK(starts == 0);
}

TEST("jump tell: a graph rebuilt in the air (nothing told) is told the fall again")
{
	Graph g;
	g.Feed(true, 100.0f, 0ms);
	CHECK(g.Feed(true, 90.0f, 200ms) == Tell::kFall);
	g.told = false;  // Puppets clears appliedFlags with a new graph
	CHECK(g.Feed(true, 60.0f, 33ms) == Tell::kFall);
}

TEST("jump tell: standing on the ground tells nothing, and nothing lands that was not told")
{
	Graph g;
	for (int i = 0; i < 30; ++i) {
		CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kNone);
	}
	CHECK(g.Feed(true, 0.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kNone);
}
