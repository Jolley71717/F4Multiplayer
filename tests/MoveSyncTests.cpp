#include "Test.h"

#include "game/MoveSync.h"

#include <cstring>

// Whether a puppet's graph is told to start or stop moving, against a graph that, like the game's
// locomotion graph, takes "moveStart" only while standing and "moveStop" only while moving, and neither
// in the middle of a jump.
namespace
{
	using namespace std::chrono_literals;

	const auto     t0 = MoveSync::Clock::time_point{} + 1h;
	constexpr auto FRAME = 16ms;

	struct Graph
	{
		bool walking = false;  // in its locomotion state
		bool jumping = false;  // takes neither event
		// In the weapon-drawn relaxed idle (the rig's legsprobe, 2026-11-29): refuses "moveStart" and "moveStop", yet a start
		// sent there is caught by its ExitOnMoveStart and walks on its next update (Update).
		bool relaxed = false;
		bool setsOff = false;  // ... such a start was sent
		int  starts = 0;       // events sent
		int  stops = 0;
		int  stopsAfterCaughtStart = 0;  // stops sent while a caught start waited for the next update

		// The graph's own update, before the puppet's on each frame (the rig: its out events come just before our next send).
		void Update()
		{
			if (setsOff) {
				walking = true;
				relaxed = false;
				setsOff = false;
			}
		}

		bool operator()(MoveSync::Event a_event)
		{
			const bool start = MoveSync::Starts(a_event);
			++(start ? starts : stops);
			if (relaxed) {
				setsOff = setsOff || start;
				stopsAfterCaughtStart += !start && setsOff;
				return false;
			}
			if (jumping || walking == start) {
				return false;
			}
			walking = start;
			return true;
		}
	};

	struct Puppet
	{
		bool                        moving = false;
		MoveSync::Clock::time_point nextResync{};
		bool                        keepsCheck = true;  // keeps the step's setOffCheck for the next (as Puppets does)
		MoveSync::Clock::time_point setOffCheck{};
		int                         resent = 0;     // resends the graph took
		int                         found = 0;      // ... of them, the set-off check's
		int                         outOfStep = 0;  // frames its graph walked while it was held to stand (no Speed, no way told)

		void Frame(Graph& a_graph, float a_speed, MoveSync::Clock::time_point a_now)
		{
			a_graph.Update();
			const auto step = MoveSync::Drive(moving, nextResync, a_speed, a_now, a_graph, false, setOffCheck);
			moving = step.moving;
			nextResync = step.nextResync;
			setOffCheck = keepsCheck ? step.setOffCheck : MoveSync::Clock::time_point{};
			resent += step.resent != nullptr;
			found += step.setOffFound;
			outOfStep += a_graph.walking && !moving && a_speed > MoveSync::START;
		}

		// Frames from a_from for a_for at a_speed; returns the end time.
		MoveSync::Clock::time_point Run(Graph& a_graph, float a_speed, MoveSync::Clock::time_point a_from, MoveSync::Clock::duration a_for)
		{
			auto t = a_from;
			for (; t < a_from + a_for; t += FRAME) {
				Frame(a_graph, a_speed, t);
			}
			return t;
		}
	};
}

TEST("move sync: a puppet starts above START and stops below STOP")
{
	Graph  graph;
	Puppet puppet;
	auto   t = puppet.Run(graph, 0.0f, t0, 100ms);
	CHECK(!graph.walking && !puppet.moving);
	t = puppet.Run(graph, MoveSync::START + 1.0f, t, 100ms);
	CHECK(graph.walking && puppet.moving);
	t = puppet.Run(graph, (MoveSync::START + MoveSync::STOP) / 2.0f, t, 100ms);  // slowing, not stopped
	CHECK(graph.walking && puppet.moving);
	puppet.Run(graph, 0.0f, t, 100ms);
	CHECK(!graph.walking && !puppet.moving);
	CHECK(puppet.resent == 0);
}

TEST("move sync: a graph found walking while its owner's copy stands is stopped within RESYNC")
{
	// Back from a jump or a stagger in its locomotion state, and no stop was ever sent again: the friend
	// stood still and their stand-in walked on the spot.
	Graph  graph{ .walking = true };
	Puppet puppet{ .nextResync = t0 + 1s };
	auto   t = puppet.Run(graph, 0.0f, t0, 1s);
	CHECK(graph.walking);  // not yet due
	t = puppet.Run(graph, 0.0f, t, MoveSync::RESYNC + FRAME);
	CHECK(!graph.walking && !puppet.moving);
	CHECK(puppet.resent == 1);
}

TEST("move sync: a stop refused mid-jump is sent again after the landing")
{
	Graph  graph;
	Puppet puppet;
	auto   t = puppet.Run(graph, 300.0f, t0, 100ms);
	REQUIRE(graph.walking);
	graph.jumping = true;  // the friend jumps and lets go of the stick in the air
	t = puppet.Run(graph, 0.0f, t, 300ms);
	CHECK(!puppet.moving && graph.walking);  // told to stop, refused
	graph.jumping = false;                   // landed, still walking
	t = puppet.Run(graph, 0.0f, t, MoveSync::RESYNC + FRAME);
	CHECK(!graph.walking);
	CHECK(puppet.resent == 1);
}

TEST("move sync: a graph in step is told again only every RESYNC, and refuses")
{
	Graph  graph;
	Puppet puppet;
	puppet.Run(graph, 0.0f, t0, 2s);
	CHECK(graph.starts == 0);
	CHECK(graph.stops >= 4 && graph.stops <= 5);  // 2 s of standing: about one every 500 ms
	CHECK(puppet.resent == 0);
}

TEST("move sync: a puppet walking while its owner's copy runs is stopped and started again")
{
	// It walks (graph) while we think it stands, so every start is refused and Speed stays 0: a walk at
	// a walk's pace while its owner's copy ran. A stand-in back in its walk, or a mirror its own AI had
	// walking when mirroring began (every puppet starts out standing, as far as we know). A stop it takes
	// shows that, and a start puts it right, on the first frame.
	Graph  graph{ .walking = true };
	Puppet puppet;
	puppet.Frame(graph, 300.0f, t0);
	CHECK(puppet.moving && graph.walking);
	CHECK(graph.stops == 1 && graph.starts == 2);
	CHECK(puppet.resent == 1);
}

TEST("move sync: a refused start is tested with a stop every frame of the set-off check, then no more than every RESYNC")
{
	// Mid-jump, or held by an idle (a dog sitting, which IdleRelease deals with): it takes neither, so the
	// test changes nothing.
	Graph  graph{ .jumping = true };
	Puppet puppet;
	auto   t = puppet.Run(graph, 300.0f, t0, MoveSync::SET_OFF_CHECK);
	const int checked = graph.stops;
	CHECK(checked >= 14 && checked <= 17);  // the first frame's (due), then every frame of the check
	puppet.Run(graph, 300.0f, t, 2s - MoveSync::SET_OFF_CHECK);
	CHECK(!puppet.moving && !graph.walking);
	CHECK(graph.starts >= 100);                             // asked every frame
	CHECK(graph.stops - checked >= 3 && graph.stops - checked <= 4);  // then tested every 500 ms
	CHECK(puppet.resent == 0 && puppet.found == 0);
}

TEST("move sync: a caller that keeps no set-off check tests a refused start every RESYNC, as before it")
{
	Graph  graph{ .jumping = true };
	Puppet puppet{ .keepsCheck = false };
	puppet.Run(graph, 300.0f, t0, 2s);
	CHECK(graph.stops >= 4 && graph.stops <= 5);
}

TEST("move sync: a set-off out of the relaxed idle, refused but acted on, is found moving on the next frame (issue #711)")
{
	// Stood a couple of seconds with its weapon out, the stand-in's graph is in its relaxed idle (RelaxedStateStart). Its
	// friend backs away: the start is refused, yet the graph runs on its next update. Held to stand, it was fed Speed 0 and
	// its way was not told until the resync's stop found it walking: a forward run 0.2 to 0.45 s while going back.
	Graph  graph;
	Puppet puppet;
	auto   t = puppet.Run(graph, 0.0f, t0, 550ms);  // standing, in step: the last resync just went
	REQUIRE(!puppet.moving && puppet.nextResync > t + 300ms);
	graph.relaxed = true;
	puppet.Frame(graph, 300.0f, t);
	CHECK(!puppet.moving && graph.setsOff);       // refused, and caught
	CHECK(graph.stopsAfterCaughtStart == 0);      // no stop sent with it: it would reach the graph before its set-off
	puppet.Frame(graph, 300.0f, t + FRAME);       // the graph ran on its update; the check's stop finds it, and starts it again
	CHECK(puppet.moving && graph.walking);
	CHECK(puppet.found == 1 && puppet.resent == 1);
	CHECK(puppet.outOfStep == 0);  // never a frame where it ran while held to stand
}

TEST("move sync: without the set-off check, the relaxed idle's set-off is found only at the resync")
{
	// What main did: the measure the fix is held to (the forward-run spell is the rest of the RESYNC).
	Graph  graph;
	Puppet puppet{ .keepsCheck = false };
	auto   t = puppet.Run(graph, 0.0f, t0, 550ms);
	graph.relaxed = true;
	const auto left = puppet.nextResync - t;
	puppet.Run(graph, 300.0f, t, 600ms);
	CHECK(puppet.moving && graph.walking);
	CHECK(puppet.found == 0);
	CHECK(puppet.outOfStep * FRAME >= left - 2 * FRAME);
}

TEST("move sync: the set-off check opens again at the next set-off, and not while the graph keeps refusing")
{
	Graph  graph{ .jumping = true };
	Puppet puppet;
	auto   t = puppet.Run(graph, 300.0f, t0, 1s);
	REQUIRE(puppet.setOffCheck != MoveSync::Clock::time_point{});
	CHECK(puppet.setOffCheck < t);  // run out, and kept: no second check in the same set-off
	t = puppet.Run(graph, 0.0f, t, 100ms);  // its owner's copy stood again
	CHECK(puppet.setOffCheck == MoveSync::Clock::time_point{});
	graph.jumping = false;
	graph.relaxed = true;
	puppet.Run(graph, 300.0f, t, 3 * FRAME);
	CHECK(puppet.moving && graph.walking && puppet.found == 1);
	CHECK(puppet.setOffCheck == MoveSync::Clock::time_point{});  // moving: none
}

TEST("move sync: a set-off the graph took opens no check")
{
	Graph      graph;
	const auto step = MoveSync::Drive(false, t0 + 1s, 300.0f, t0, graph, false, MoveSync::Clock::time_point{});
	CHECK(step.moving && graph.walking);
	CHECK(step.setOffCheck == MoveSync::Clock::time_point{});
	CHECK(!step.setOffFound && graph.stops == 0);
}

TEST("move sync: a resend that puts the graph right says what it sent")
{
	Graph      graph{ .walking = true };
	const auto step = MoveSync::Drive(false, t0, 0.0f, t0, graph);
	REQUIRE(step.resent != nullptr);
	CHECK(std::strcmp(step.resent, "moveStop") == 0);
	CHECK(step.nextResync == t0 + MoveSync::RESYNC);
}

TEST("move sync: something that keeps happening is logged the first few times, then every 50th")
{
	CHECK(MoveSync::Loggable(1));
	CHECK(MoveSync::Loggable(5));
	CHECK(!MoveSync::Loggable(6));
	CHECK(!MoveSync::Loggable(49));
	CHECK(MoveSync::Loggable(50));
	CHECK(!MoveSync::Loggable(51));
	CHECK(MoveSync::Loggable(100));
}

TEST("move sync: a moving graph is told again that it moves, never asked to set off again")
{
	// A set-off may play a clip (a sneak's) that a moving graph would start over: the resync asks kStillMoving.
	int  starts = 0;
	int  still = 0;
	bool walking = false;
	bool moving = false;
	auto next = MoveSync::Clock::time_point{};
	for (auto t = t0; t < t0 + 2s; t += FRAME) {
		const auto step = MoveSync::Drive(moving, next, 300.0f, t, [&](MoveSync::Event a_event) {
			starts += a_event == MoveSync::Event::kStart;
			still += a_event == MoveSync::Event::kStillMoving;
			if (MoveSync::Starts(a_event) == walking) {
				return false;
			}
			walking = MoveSync::Starts(a_event);
			return true;
		});
		moving = step.moving;
		next = step.nextResync;
	}
	CHECK(walking && moving);
	CHECK(starts == 1);
	CHECK(still >= 3 && still <= 4);  // every 500 ms after the start
}
