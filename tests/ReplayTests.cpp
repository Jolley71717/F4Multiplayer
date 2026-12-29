#include "Test.h"

#include "../bot/Replay.h"

// F4MPBot --replay: a recorded path played back as the bot's own states (bot/Replay.h), for the fast lane's movement
// scenarios (docs/FASTLANE.md).

TEST("replay: a recording reads, short lines keeping the fields before")
{
	const auto p = Replay::Parse(
		"# a short walk\n"
		"0 100 200 300 90 150 41 0 64 -5\r\n"
		"\n"
		"33 110.5 200 300   # moved on x\n"
		"66,120,200,300,95,370,81\n");
	CHECK(p.error.empty());
	CHECK(p.samples.size() == 3);
	CHECK((p.samples[0] == Replay::Sample{ 0, 100, 200, 300, 90, 150, 0x41, 0, 64, -5 }));
	CHECK((p.samples[1] == Replay::Sample{ 33, 110.5f, 200, 300, 90, 150, 0x41, 0, 64, -5 }));
	CHECK((p.samples[2] == Replay::Sample{ 66, 120, 200, 300, 95, 370, 0x81, 0, 64, -5 }));
}

TEST("replay: a wrong line refuses the whole recording, saying where")
{
	CHECK(Replay::Parse("0 1 2\n").error == "line 1: wants <ms> <x> <y> <z> [heading] [speed] [moveMode] [flags] [direction] [pitch]");
	CHECK(Replay::Parse("0 1 2 3\n10 1 two 3\n").error == "line 2: a field is not a number");
	CHECK(Replay::Parse("0 1 2 3\n10 1 2 3\n5 1 2 3\n").error == "line 3: its time is before the line before's");
	CHECK(Replay::Parse("0 1 2 3 0 0 10000\n").error == "line 1: a field is not a number");  // a moveMode past 16 bits
	CHECK(Replay::Parse("0 1 2 3 0 0 0 0 256\n").error == "line 1: a field is not a number");  // a direction past 255
	CHECK(Replay::Parse("# nothing\n\n").error == "no samples");
	CHECK(Replay::Parse("0 1 2 3\n10 1 two 3\n").samples.empty());
}

TEST("replay: the sample sent is the newest whose time has come")
{
	const auto s = Replay::Parse("0 0 0 0\n100 1 0 0\n200 2 0 0\n").samples;
	CHECK(Replay::At(s, 0, false)->x == 0);
	CHECK(Replay::At(s, 99, false)->x == 0);
	CHECK(Replay::At(s, 100, false)->x == 1);
	CHECK(Replay::At(s, 250, false)->x == 2);  // the last holds
	CHECK(Replay::At(s, 5000, false)->x == 2);
	CHECK(Replay::At(s, 201, true)->x == 0);  // looped: starts over after the last sample's time
	CHECK(Replay::At(s, 301, true)->x == 1);
	CHECK(!Replay::At({}, 0, false));
	CHECK(!Replay::Done(s, 199, false));
	CHECK(Replay::Done(s, 200, false));
	CHECK(!Replay::Done(s, 5000, true));  // a loop never ends
}
