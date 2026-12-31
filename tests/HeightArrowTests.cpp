// The heights the arrow by a friend's marker goes by, in the game's units (src/game/HeightArrow.h). The rule itself is
// tested in PingGestureTests.cpp.

#include "Test.h"

#include "game/HeightArrow.h"
#include "game/PingGestures.h"

using HeightArrow::Above;
using PingGestures::Level;
using PingGestures::LevelOf;

TEST("height arrow: one floor of the game's lowest kind shows it, a half flight of stairs doesn't")
{
	const float ours = -7300.0f;
	CHECK(LevelOf(Level::kSame, Above(true, ours, ours + 198.0f)) == Level::kAbove);  // a shack's wall
	CHECK(LevelOf(Level::kSame, Above(true, ours, ours - 198.0f)) == Level::kBelow);
	CHECK(LevelOf(Level::kSame, Above(true, ours, ours + 256.0f)) == Level::kAbove);
	CHECK(LevelOf(Level::kSame, Above(true, ours, ours + 128.0f)) == Level::kSame);
	CHECK(LevelOf(Level::kSame, Above(true, ours, ours)) == Level::kSame);
}

TEST("height arrow: none for a friend in another interior or land, however high, and none left over from before")
{
	CHECK(!Above(false, 0.0f, 5000.0f));
	CHECK(LevelOf(Level::kAbove, Above(false, 0.0f, 5000.0f)) == Level::kSame);
}
