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
		JumpTell::Air               air;
		bool                        told = false;
		JumpTell::Clock::time_point t{};

		Tell Feed(bool a_inAir, float a_z, std::chrono::milliseconds a_after, bool a_jumping = false)
		{
			t += a_after;
			const auto tell = JumpTell::Next(air, told, a_inAir, a_jumping, a_z, t);
			told = tell == Tell::kStart || tell == Tell::kFall || (told && tell != Tell::kLand);
			return tell;
		}

		// In the air for a_span at a_z (a state every 33 ms), then a state on the ground: how many tells.
		int Flicker(std::chrono::milliseconds a_span, float a_z, float a_zStep = 0.0f)
		{
			int   tells = 0;
			float z = a_z;
			for (auto in = 0ms; in < a_span; in += 33ms) {
				tells += Feed(true, z, 33ms) != Tell::kNone;
				z += a_zStep;
			}
			tells += Feed(false, z, 33ms) != Tell::kNone;
			return tells;
		}
	};
}

TEST("jump tell: the rig's flickers on the flat, 30 ms to 606 ms in the air every 32 to 583 ms, are told nothing")
{
	Graph g;
	int   tells = 0;
	// The take's spans: 65 under 150 ms, 15 of 150-300, 6 of 300-600, one of 606, the height unchanged.
	for (int i = 0; i < 65; ++i) {
		tells += g.Flicker(std::chrono::milliseconds(33 + (i * 17) % 110), 100.0f);
		tells += g.Feed(false, 100.0f, std::chrono::milliseconds(32 + (i * 37) % 550)) != Tell::kNone;
	}
	for (int i = 0; i < 15; ++i) {
		tells += g.Flicker(std::chrono::milliseconds(150 + i * 10), 100.0f);
	}
	for (int i = 0; i < 6; ++i) {
		tells += g.Flicker(std::chrono::milliseconds(300 + i * 50), 100.0f);
	}
	tells += g.Flicker(606ms, 100.0f);
	CHECK(tells == 0);
	CHECK(!g.told);
}

TEST("jump tell: a 300 ms span in the air at one height is told nothing")
{
	Graph g;
	CHECK(g.Flicker(300ms, 50.0f) == 0);
}

TEST("jump tell: a jump that comes as kInAir alone (its kJumping missed) is told a jump as it rises, and lands once")
{
	Graph g;
	CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 10.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 30.0f, 33ms) == Tell::kNone);   // risen 20 u
	CHECK(g.Feed(true, 46.0f, 33ms) == Tell::kStart);  // 36 u
	CHECK(g.Feed(true, 70.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 20.0f, 300ms) == Tell::kNone);  // coming down past where it left: told already
	CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kLand);
	CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kNone);
}

TEST("jump tell: a jump whose kJumping came is told at once")
{
	Graph g;
	CHECK(g.Feed(true, 0.0f, 33ms, true) == Tell::kStart);
	CHECK(g.Feed(true, 10.0f, 33ms) == Tell::kNone);
}

TEST("jump tell: off a ledge is told a fall once they have dropped below a step, and its landing")
{
	Graph g;
	CHECK(g.Feed(true, 100.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 98.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 92.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(true, 82.0f, 33ms) == Tell::kNone);  // 18 u down
	CHECK(g.Feed(true, 72.0f, 33ms) == Tell::kNone);  // 28 u: a step's drop or so
	CHECK(g.Feed(true, 60.0f, 33ms) == Tell::kFall);  // 40 u
	CHECK(g.Feed(true, 30.0f, 33ms) == Tell::kNone);
	CHECK(g.Feed(false, 0.0f, 33ms) == Tell::kLand);
}

TEST("jump tell: a long fall's own flicker back to the ground and up again lands it and falls again, not each state")
{
	Graph g;
	g.Feed(true, 500.0f, 0ms);
	CHECK(g.Feed(true, 460.0f, 200ms) == Tell::kFall);
	CHECK(g.Feed(false, 450.0f, 33ms) == Tell::kLand);
	CHECK(g.Feed(true, 440.0f, 33ms) == Tell::kNone);  // in the air again: dropping from here
	CHECK(g.Feed(true, 400.0f, 160ms) == Tell::kFall);
}

TEST("jump tell: running up stairs or a slope with the state flickering is no jump")
{
	Graph g;
	int   tells = 0;
	// A stair's 16 u in a 60 ms flicker, then sprinting up a steep slope (300 u/s up) in flickers of up to 100 ms.
	tells += g.Flicker(66ms, 0.0f, 16.0f);
	tells += g.Feed(false, 40.0f, 33ms) != Tell::kNone;
	for (int i = 0; i < 20; ++i) {
		tells += g.Flicker(std::chrono::milliseconds(33 + (i % 3) * 33), 40.0f + i * 30.0f, 10.0f);
	}
	CHECK(tells == 0);
}

TEST("jump tell: running down a slope with the state flickering is no fall")
{
	Graph g;
	int   tells = 0;
	for (int i = 0; i < 20; ++i) {
		tells += g.Flicker(std::chrono::milliseconds(33 + (i % 3) * 33), 1000.0f - i * 30.0f, -8.0f);  // 240 u/s down
	}
	CHECK(tells == 0);
}

TEST("jump tell: a graph rebuilt in the air (nothing told) is told the fall again")
{
	Graph g;
	g.Feed(true, 100.0f, 0ms);
	CHECK(g.Feed(true, 60.0f, 200ms) == Tell::kFall);
	g.told = false;  // Puppets clears appliedFlags with a new graph
	CHECK(g.Feed(true, 30.0f, 33ms) == Tell::kFall);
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
