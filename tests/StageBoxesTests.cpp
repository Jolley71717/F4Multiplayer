// A message box about what a friend did isn't opened here (game/StageBoxes.h, GitHub #1302).
#include "Test.h"

#include "game/StageBoxes.h"

namespace
{
	using namespace std::chrono_literals;
	using StageBoxes::AsksNothing;
	using StageBoxes::Clock;
	using StageBoxes::Marks;

	const Clock::time_point T0 = Clock::time_point{} + 1h;

	constexpr std::uint32_t CONSTITUTION = 0x022A02;
}

TEST("stage boxes: a box with no choice asks nothing, a choice and a line in the corner are left alone")
{
	CHECK(AsksNothing(1, 0));   // the cables' box: the engine gives it its own OK
	CHECK(AsksNothing(1, 1));
	CHECK(AsksNothing(3, 0));   // a box shown after a delay
	CHECK(!AsksNothing(1, 2));  // the player's to answer
	CHECK(!AsksNothing(1, 3));  // the power relay's: do nothing, install, repair
	CHECK(!AsksNothing(0, 0));  // a line in the corner stops nobody
	CHECK(!AsksNothing(2, 0));
}

TEST("stage boxes: only the stage a friend did, and only for a while")
{
	Marks marks;
	CHECK(!marks.Friends(CONSTITUTION, 522, T0));  // our own: its box is shown
	marks.Set(CONSTITUTION, 522, T0);
	CHECK(marks.Friends(CONSTITUTION, 522, T0 + 1s));
	CHECK(!marks.Friends(CONSTITUTION, 524, T0 + 1s));  // the next cable, fixed by our player
	CHECK(!marks.Friends(0x022A08, 522, T0 + 1s));
	CHECK(marks.Friends(CONSTITUTION, 522, T0 + StageBoxes::MARK_FOR - 1s));
	CHECK(!marks.Friends(CONSTITUTION, 522, T0 + StageBoxes::MARK_FOR));
}

TEST("stage boxes: set again counts from then, old ones are dropped, and a load forgets them all")
{
	Marks marks;
	marks.Set(CONSTITUTION, 522, T0);
	marks.Set(CONSTITUTION, 522, T0 + 4min);
	CHECK(marks.Size() == 1);
	CHECK(marks.Friends(CONSTITUTION, 522, T0 + 8min));
	marks.Set(CONSTITUTION, 524, T0 + 10min);
	CHECK(marks.Size() == 1);
	marks.Clear();
	CHECK(!marks.Friends(CONSTITUTION, 524, T0 + 10min));
}
