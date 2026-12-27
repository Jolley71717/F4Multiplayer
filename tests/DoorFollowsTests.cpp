// Doors that stand open once a quest's stage is done (src/game/DoorFollows.h): Vault 81's gear door, open for the host after the
// intercom talk and shut for the friend, with the stage that opens it done.
#include "Test.h"

#include "game/DoorFollows.h"
#include "game/StageNeedsRef.h"

namespace
{
	using namespace std::chrono_literals;
	using DoorFollows::Act;
	using DoorFollows::Look;
	using DoorFollows::Pose;
	using DoorFollows::Watch;
	using Clock = DoorFollows::Clock;

	constexpr auto STEP = 250ms;

	// The door in a game, looked at each frame.
	struct Played
	{
		Watch                          watch;
		Look                           look{ .done = true };
		Clock::time_point              now = Clock::time_point{} + 1h;
		std::vector<Act>               acts;
		std::vector<Clock::time_point> at;

		void For(Clock::duration a_time)
		{
			for (const auto end = now + a_time; now < end;) {
				now += STEP;
				if (const auto act = watch.See(0, look, now); act != Act::kNone) {
					acts.push_back(act);
					at.push_back(now);
				}
			}
		}
	};
	const Pose SHUT = DoorFollows::DOORS[0].closed;
	const Pose OPEN = DoorFollows::DOORS[0].open;
}

TEST("door follows: every door here is one its stage waits for, and its two poses can't be taken for each other")
{
	for (const auto& door : DoorFollows::DOORS) {
		const auto row = StageNeedsRef::Find(door.file, door.quest, door.stage);
		REQUIRE(row != nullptr);
		CHECK(row->ref == door.door);
		CHECK(row->acts == door.stage);
		CHECK(DoorFollows::At(door.closed, door.closed));
		CHECK(DoorFollows::At(door.open, door.open));
		CHECK(!DoorFollows::At(door.closed, door.open));
		CHECK(!DoorFollows::At(door.open, door.closed));
		CHECK(!door.opening.empty());
	}
}

TEST("door follows: a door that stands shut with its stage done long ago is opened again, once, and said to be open")
{
	Played game;
	game.For(60s);  // the player is elsewhere
	CHECK(game.acts.empty());
	const auto came = game.now;
	game.look.pose = SHUT;
	game.For(Watch::SETTLE - 1s);
	CHECK(game.acts.empty());  // it may still be setting up
	game.For(2s);
	REQUIRE(game.acts.size() == 1);
	CHECK(game.acts[0] == Act::kPlay);
	CHECK(game.at[0] - came >= Watch::SETTLE);
	game.look.pose = Pose{ 3560, -5350, 360, 790 };  // it moves
	game.For(10s);
	CHECK(game.acts.size() == 1);
	game.look.pose = OPEN;
	game.For(10min);
	CHECK((game.acts == std::vector{ Act::kPlay, Act::kOpened }));
}

TEST("door follows: the opening the stage itself plays is left to finish, and only a door it didn't open is opened again")
{
	Played game;
	game.look = { .done = false, .pose = SHUT };
	game.For(5min);  // the talk
	CHECK(game.acts.empty());
	game.look.done = true;
	const auto done = game.now;
	game.For(20s);  // the klaxons, the door still shut
	CHECK(game.acts.empty());
	auto opened = game;
	opened.look.pose = OPEN;
	opened.For(10min);
	CHECK(opened.acts.empty());
	game.For(30s);  // it never moved
	REQUIRE(game.acts.size() == 1);
	CHECK(game.acts[0] == Act::kPlay);
	CHECK(game.at[0] - done >= Watch::OWN_OPENING);
}

TEST("door follows: a door that won't open is said once, and tried again only when it next loads")
{
	Played game;
	game.look.pose = SHUT;
	game.For(10min);
	CHECK((game.acts == std::vector{ Act::kPlay, Act::kStaysShut }));
	CHECK(game.at[1] - game.at[0] >= Watch::OWN_OPENING);
	game.look.pose.reset();
	game.For(1s);
	game.look.pose = SHUT;
	game.For(Watch::SETTLE + 1s);
	CHECK((game.acts == std::vector{ Act::kPlay, Act::kStaysShut, Act::kPlay }));
}

TEST("door follows: a door that is open, moves, stands otherwise, or whose stage isn't done is left alone")
{
	for (const auto& look : { Look{ .done = true, .pose = OPEN }, Look{ .done = false, .pose = SHUT }, Look{ .done = false }, Look{ .done = true },
			 Look{ .done = true, .pose = Pose{ SHUT.x, SHUT.y, SHUT.z, SHUT.radius + DoorFollows::POSE_NEAR + 1 } },
			 Look{ .done = true, .pose = Pose{ SHUT.x + DoorFollows::POSE_NEAR + 1, SHUT.y, SHUT.z, SHUT.radius } },
			 Look{ .done = true, .pose = Pose{ SHUT.x, SHUT.y - DoorFollows::POSE_NEAR - 1, SHUT.z, SHUT.radius } },
			 Look{ .done = true, .pose = Pose{ SHUT.x, SHUT.y, SHUT.z + DoorFollows::POSE_NEAR + 1, SHUT.radius } } }) {
		Played game;
		game.look = look;
		game.For(10min);
		CHECK(game.acts.empty());
	}
	// One that comes past its closed pose for a moment starts its time over.
	Played game;
	for (int i = 0; i < 20; ++i) {
		game.look.pose = SHUT;
		game.For(Watch::SETTLE - 1s);
		game.look.pose = Pose{ 3560, -5350, 360, 790 };
		game.For(1s);
	}
	CHECK(game.acts.empty());
}

TEST("door follows: a pause or a long gap between two looks isn't time the door stood shut")
{
	Played game;
	game.look.pose = SHUT;
	game.look.paused = true;
	game.For(10min);
	CHECK(game.acts.empty());
	game.look.paused = false;
	game.For(1s);
	game.now += 10min;  // no frame for that long
	game.For(1s);
	CHECK(game.acts.empty());
	game.For(Watch::SETTLE);
	CHECK((game.acts == std::vector{ Act::kPlay }));
}

TEST("door follows: a load judges every door anew, and a door that isn't in the list is nothing")
{
	Played game;
	game.look.pose = SHUT;
	game.For(Watch::SETTLE + 1s);
	CHECK(game.acts.size() == 1);
	game.watch.Clear();
	game.For(Watch::SETTLE + 1s);
	CHECK((game.acts == std::vector{ Act::kPlay, Act::kPlay }));
	CHECK(game.watch.See(DoorFollows::DOORS.size(), game.look, game.now) == Act::kNone);
}
