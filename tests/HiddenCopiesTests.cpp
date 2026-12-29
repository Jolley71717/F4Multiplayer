#include "Test.h"
#include "game/HiddenCopies.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

// Pieces the host's game took over, switched off here by a mod that hears they were scrapped (src/game/HiddenCopies.h).
namespace
{
	using namespace std::chrono_literals;
	using HiddenCopies::Clock;
	using HiddenCopies::Seen;

	struct World
	{
		std::map<std::uint32_t, Seen> pieces;
		std::vector<std::uint32_t>    shown;
		std::size_t                   looks = 0;

		Seen LookAt(const UsedIds::Reference& a_ref)
		{
			++looks;
			const auto it = pieces.find(a_ref.id);
			return it != pieces.end() ? it->second : Seen::kGone;
		}

		void Show(const UsedIds::Reference& a_ref)
		{
			shown.push_back(a_ref.id);
			pieces[a_ref.id] = Seen::kStands;
		}
	};

	constexpr UsedIds::Reference BED{ 0xFF001234, 11 };
	constexpr UsedIds::Reference WALL{ 0xFF005678, 12 };
	const Clock::time_point      START{ 1000s };
}

TEST("hidden copies: a piece a mod switches off after the handover is switched back on, one it leaves alone isn't touched")
{
	World               world{ .pieces = { { BED.id, Seen::kStands }, { WALL.id, Seen::kStands } } };
	HiddenCopies::Watch watch;
	watch.Told(BED, START);
	watch.Told(WALL, START);
	CHECK(watch.Frame(world, START) == 0);
	world.pieces[BED.id] = Seen::kHidden;  // the script's turn came, seconds later
	CHECK(watch.Frame(world, START + 8s) == 0);  // the script may not be done with it
	CHECK(watch.Frame(world, START + 8s + 250ms) == 1);
	CHECK((world.shown == std::vector<std::uint32_t>{ BED.id }));
	CHECK(watch.Size() == 1);  // the wall is still looked at
	world.pieces[WALL.id] = Seen::kHidden;
	CHECK(watch.Frame(world, START + 9s) == 0);
	CHECK(watch.Frame(world, START + 10s) == 1);
	CHECK((world.shown == std::vector<std::uint32_t>{ BED.id, WALL.id }));
}

TEST("hidden copies: only the second look in a row that finds it off switches it back on")
{
	World               world{ .pieces = { { BED.id, Seen::kHidden } } };
	HiddenCopies::Watch watch;
	watch.Told(BED, START);
	CHECK(watch.Frame(world, START) == 0);
	world.pieces[BED.id] = Seen::kStands;  // the script switched it on again to read its layer
	CHECK(watch.Frame(world, START + 1s) == 0);
	world.pieces[BED.id] = Seen::kHidden;
	CHECK(watch.Frame(world, START + 2s) == 0);  // counted from the start again
	CHECK(world.shown.empty());
	CHECK(watch.Frame(world, START + 3s) == 1);
}

TEST("hidden copies: first found off at the minute's end, it still gets its second look")
{
	World               world{ .pieces = { { BED.id, Seen::kHidden } } };
	HiddenCopies::Watch watch;
	watch.Told(BED, START);
	CHECK(watch.Frame(world, START + HiddenCopies::WATCHED_FOR) == 0);
	CHECK(watch.Frame(world, START + HiddenCopies::WATCHED_FOR + 250ms) == 1);
}

TEST("hidden copies: switched back on once, so a layer the player hides after that stays hidden")
{
	World               world{ .pieces = { { BED.id, Seen::kHidden } } };
	HiddenCopies::Watch watch;
	watch.Told(BED, START);
	watch.Frame(world, START);
	CHECK(watch.Frame(world, START + 1s) == 1);
	world.pieces[BED.id] = Seen::kHidden;
	watch.Frame(world, START + 2s);
	CHECK(watch.Frame(world, START + 3s) == 0);
	CHECK(watch.Size() == 0);
	watch.Told(BED, START + 4s);  // moved by our player since: told of again, so watched again
	watch.Frame(world, START + 4s);
	CHECK(watch.Frame(world, START + 5s) == 1);
}

TEST("hidden copies: what we switched off ourselves stays off, and a piece gone is watched no more")
{
	World               world{ .pieces = { { BED.id, Seen::kOurs } } };
	HiddenCopies::Watch watch;
	watch.Told(BED, START);
	watch.Told(WALL, START);  // gone by the first look
	CHECK(watch.Frame(world, START) == 0);
	CHECK(world.shown.empty());
	CHECK(watch.Size() == 1);
	world.pieces[BED.id] = Seen::kHidden;  // back on by its repair, then switched off by a mod
	watch.Frame(world, START + 1s);
	CHECK(watch.Frame(world, START + 2s) == 1);
}

TEST("hidden copies: looked at four times a second, for a minute, and a piece told of twice waits once")
{
	World               world{ .pieces = { { BED.id, Seen::kStands } } };
	HiddenCopies::Watch watch;
	watch.Told(BED, START);
	watch.Told(BED, START + 10s);
	CHECK(watch.Size() == 1);
	watch.Frame(world, START + 10s);
	watch.Frame(world, START + 10s + 100ms);
	CHECK(world.looks == 1);
	watch.Frame(world, START + 10s + 250ms);
	CHECK(world.looks == 2);
	watch.Frame(world, START + 69s);
	CHECK(watch.Size() == 1);  // the minute counts from the last time it was told of
	watch.Frame(world, START + 70s);
	CHECK(watch.Size() == 0);
	world.pieces[BED.id] = Seen::kHidden;
	CHECK(watch.Frame(world, START + 71s) == 0);
}

TEST("hidden copies: past the cap the oldest goes unwatched, and leaving the session lets all go")
{
	World               world;
	HiddenCopies::Watch watch;
	for (std::uint32_t i = 0; i <= HiddenCopies::MAX_WATCHED; ++i) {
		world.pieces[0xFF000000 + i] = Seen::kHidden;
		watch.Told({ 0xFF000000 + i, i + 1 }, START);
	}
	CHECK(watch.Size() == HiddenCopies::MAX_WATCHED);
	watch.Frame(world, START);
	CHECK(watch.Frame(world, START + 1s) == HiddenCopies::MAX_WATCHED);
	CHECK(world.shown.front() == 0xFF000001);
	watch.Told(BED, START);
	watch.Clear();
	CHECK(watch.Size() == 0);
}
