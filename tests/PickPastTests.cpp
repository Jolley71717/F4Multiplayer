#include "Test.h"

#include "game/PickPast.h"

#include <optional>
#include <vector>

// The crosshair on a friend in front of something (src/game/PickPast.h): when to look behind them, and what wins there.
namespace
{
	using PickPast::Found;
	using PickPast::Friend;
	using PickPast::Look;
	using PickPast::Looks;
	using PickPast::Wins;
}

TEST("pick past: a friend on their feet is looked past")
{
	CHECK(Looks(Friend{ .standIn = true }));
}

TEST("pick past: a pick on anything but a friend stays as the game made it")
{
	CHECK(!Looks(Friend{}));
}

TEST("pick past: a downed friend comes first, whatever lies behind them")
{
	CHECK(!Looks(Friend{ .standIn = true, .downed = true }));
}

TEST("pick past: a friend in a vehicle, and our player building or in VATS, leave the pick alone")
{
	CHECK(!Looks(Friend{ .standIn = true, .rides = true }));
	CHECK(!Looks(Friend{ .standIn = true, .building = true }));
	CHECK(!Looks(Friend{ .standIn = true, .targeting = true }));
}

TEST("pick past: a container, an item, a workbench, a door and a body behind a friend win")
{
	CHECK(Wins(Found{ .something = true, .container = true }));
	CHECK(Wins(Found{ .something = true, .item = true }));
	CHECK(Wins(Found{ .something = true, .workbench = true }));
	CHECK(Wins(Found{ .something = true, .door = true }));
	CHECK(Wins(Found{ .something = true, .actor = true, .dead = true }));
}

TEST("pick past: nothing, a seat or a button, and a living person behind a friend don't")
{
	CHECK(!Wins(Found{}));
	CHECK(!Wins(Found{ .something = true }));
	CHECK(!Wins(Found{ .something = true, .actor = true }));
}

// The picker as the game runs it: what its cast met, nearest first. It takes the first that counts, and stores one result.
namespace
{
	constexpr int WALL = 0;
	constexpr int CHEST = 100;

	struct Met
	{
		int  what = WALL;  // WALL, CHEST or a friend's number
		bool up = true;
	};

	struct Game
	{
		std::vector<Met> met;
		std::vector<int> stored;  // what the game hears of

		static bool IsFriend(int a_what) { return a_what != WALL && a_what != CHEST; }

		int Picks(bool a_past) const
		{
			for (const auto& one : met) {
				if (a_past && Looks(Friend{ .standIn = IsFriend(one.what), .downed = !one.up })) {
					continue;
				}
				return one.what;
			}
			return WALL;
		}

		void Frame()
		{
			Look<int> look;
			look.Keep(Picks(false));
			bool wins = false;
			if (IsFriend(*look.Front()) && met.front().up) {
				look.LookBehind();
				look.Keep(Picks(look.LooksBehind()));
				wins = Wins(Found{ .something = *look.Behind() != WALL, .container = *look.Behind() == CHEST, .actor = IsFriend(*look.Behind()) });
			}
			stored.push_back(*look.Choose(wins));
		}
	};
}

TEST("pick past: the chest behind a friend, and behind two friends in a row")
{
	Game one{ { { 1 }, { CHEST } }, {} };
	one.Frame();
	CHECK(one.stored == std::vector{ CHEST });
	Game two{ { { 1 }, { 2 }, { CHEST } }, {} };
	two.Frame();
	CHECK(two.stored == std::vector{ CHEST });
}

TEST("pick past: a friend before a wall with the chest behind it stays, and so does one with nothing behind")
{
	Game wall{ { { 1 }, { WALL }, { CHEST } }, {} };
	wall.Frame();
	CHECK(wall.stored == std::vector{ 1 });
	Game open{ { { 1 } }, {} };
	open.Frame();
	CHECK(open.stored == std::vector{ 1 });
}

TEST("pick past: a downed friend is never looked past, in front or behind another")
{
	Game front{ { { 1, false }, { CHEST } }, {} };
	front.Frame();
	CHECK(front.stored == std::vector{ 1 });
	Game behind{ { { 1 }, { 2, false }, { CHEST } }, {} };
	behind.Frame();
	CHECK(behind.stored == std::vector{ 1 });
}

TEST("pick past: a second run that ends early leaves the first one's result")
{
	Look<int> look;
	look.Keep(1);
	look.LookBehind();
	CHECK(!look.Behind().has_value());
	CHECK(look.Choose(true) == std::optional{ 1 });  // it stored nothing at all
	look.Keep(WALL);
	CHECK(look.Choose(false) == std::optional{ 1 });  // or nothing it met
	CHECK(look.Front() == std::optional{ 1 });
	CHECK(!Look<int>{}.Choose(false).has_value());  // a picker that stored nothing: nothing of ours goes out
}
