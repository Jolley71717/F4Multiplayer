// The game's time multiplier across event orders (GitHub #723: a host's game ran fast after a while). game/RealTime.cpp
// runs RealTimeVats::Clock each frame and is the one writer of the multiplier; this drives Clock against a model of the
// engine's VATS, with the ways the engine might set the multiplier back as VATS closes, and checks nothing of ours ever
// leaves the multiplier above 1 or makes it build up cycle after cycle.
#include "Test.h"

#include "game/RealTimeVats.h"

#include <algorithm>
#include <functional>

namespace
{
	constexpr float VATS_SLOWDOWN = 0.04f;  // the game's VATS aiming (measured on 1.11.240)

	// The engine, as far as the multiplier goes. VATS slows the world through its magic slowdown each frame it is up; as
	// it closes, `close` sets the multiplier (the engine's own way is not known: it is modelled more than one way below).
	struct Engine
	{
		float                               multiplier = 1.0f;
		float                               slowdown = 0.0f;
		bool                                vats = false;
		float                               atOpen = 1.0f;  // the multiplier as VATS opened
		std::function<float(const Engine&)> close = [](const Engine&) { return 1.0f; };

		void Open()
		{
			atOpen = multiplier;
			vats = true;
		}
		void Close()
		{
			vats = false;
			slowdown = 0.0f;
			multiplier = close(*this);
		}
	};

	struct Run
	{
		Engine              game;
		RealTimeVats::Clock clock;
		bool                session = true;
		float               group = 0.0f;
		int                 writes = 0;
		float               highest = 0.0f;  // the highest multiplier ever seen

		void Frames(int a_count)
		{
			for (int i = 0; i < a_count; ++i) {
				if (game.vats) {
					game.slowdown = VATS_SLOWDOWN;
					game.multiplier = VATS_SLOWDOWN;  // the engine's VATS, every frame (ours sets it back after)
				}
				const float set = clock.Frame(session, true, game.vats, game.multiplier, game.slowdown, group);
				if (set > 0.0f) {
					game.multiplier = set;
					++writes;
				}
				highest = (std::max)(highest, game.multiplier);
			}
		}
		void Vats(int a_in, int a_after)
		{
			game.Open();
			Frames(a_in);
			game.Close();
			Frames(a_after);
		}
	};
}

TEST("time speed: VATS in and out a thousand times in a session leaves the game at 1, never above")
{
	Run run;
	for (int i = 0; i < 1000; ++i) {
		run.Vats(30, 12);
	}
	CHECK(run.game.multiplier == 1.0f);
	CHECK(run.highest <= 1.0f);
	CHECK(run.writes > 0);  // real time VATS did its work in VATS
}

TEST("time speed: nothing of ours compounds the multiplier, even with an engine that restores what it found as VATS opened")
{
	// A "previous" multiplier saved while it is already off 1 and restored, cycle after cycle: nothing of ours saves one,
	// and with an engine that does, real time VATS has it at 1 as VATS closes, so each cycle restores 1 again.
	Run run;
	run.game.close = [](const Engine& a_game) { return a_game.atOpen; };
	for (int i = 0; i < 200; ++i) {
		run.Vats(25, 20);
	}
	CHECK(run.game.multiplier == 1.0f);
	CHECK(run.highest <= 1.0f);
	// Started slowed by the console (0.5) before VATS: what the engine restores is its own business, never above it.
	run.game.multiplier = 0.5f;
	for (int i = 0; i < 50; ++i) {
		run.Vats(25, 20);
	}
	CHECK(run.highest <= 1.0f);
}

TEST("time speed: a menu over VATS and a session ending in VATS leave the multiplier to the game")
{
	Run run;
	run.game.Open();
	run.Frames(200);  // the pause menu or the Pip-Boy over VATS: VATS is still up, real time VATS holds 1
	CHECK(run.game.multiplier == 1.0f);
	run.session = false;
	run.Frames(10);
	CHECK(run.game.multiplier == VATS_SLOWDOWN);  // out of the session the game's own VATS has it
	run.game.Close();
	run.Frames(10);
	CHECK(run.game.multiplier == 1.0f);
	CHECK(run.highest <= 1.0f);
}

TEST("time speed: the group's slow motion ends at 1, also when it ends in VATS")
{
	Run run;
	run.group = 0.3f;
	run.Vats(60, 60);
	CHECK(run.game.multiplier == 0.3f);  // a friend still in VATS: every game at the group's speed
	run.group = 0.0f;
	run.Frames(5);
	CHECK(run.game.multiplier == 1.0f);
	run.group = 0.3f;
	run.game.Open();
	run.Frames(30);
	run.group = 0.0f;
	run.Frames(30);
	run.game.close = [](const Engine&) { return 0.3f; };
	run.game.Close();
	run.Frames(5);
	CHECK(run.game.multiplier == 1.0f);
	CHECK(run.highest <= 1.0f);
}
