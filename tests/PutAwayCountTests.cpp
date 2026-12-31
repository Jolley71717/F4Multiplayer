#include "Test.h"
#include "game/PutAway.h"
#include "game/PutAwayCount.h"

#include <algorithm>
#include <set>
#include <vector>

// Our own settlers put away at the host's settlements still count in our own world (src/game/PutAwayCount.h).
namespace
{
	using PutAwayCount::Adds;
	using PutAwayCount::Due;
	using PutAwayCount::Facts;

	constexpr std::uint32_t SANCTUARY = 0x000250FE;
	constexpr std::uint32_t CASTLE = 0x00066EB6;

	constexpr Facts PutAwayOne()
	{
		return { .ours = true, .linked = true, .disabledBefore = true, .disabledAfter = true };
	}

	// Our own world's side of a settlement: who is linked to the workbench, and whose disabled flag is on.
	struct World
	{
		std::vector<std::uint32_t> linked;
		std::set<std::uint32_t>    off;
		PutAway::Settlers          away;

		// The recount: the game's own (it skips the disabled), then ours, if a_ours.
		std::size_t Population(bool a_ours) const
		{
			std::size_t count = 0;
			for (const auto one : linked) {
				const bool disabled = off.contains(one);
				count += disabled ? 0 : 1;
				count += a_ours && Adds({ .ours = away.Ours(one), .linked = true, .disabledBefore = disabled, .disabledAfter = disabled }) ? 1 : 0;
			}
			return count;
		}

		// Our look there: each is put away, and our disable lands.
		void Look()
		{
			for (int look = 0; look < 2; ++look) {
				away.Begin();
				for (const auto one : linked) {
					away.Judge(one, SANCTUARY, off.contains(one), false);
				}
				off.insert(linked.begin(), linked.end());
			}
		}

		// WorkshopScript's daily update with the beacon on, its roll won each day: one more while there is room.
		std::size_t Days(int a_days, std::size_t a_cap, bool a_ours)
		{
			for (int day = 0; day < a_days; ++day) {
				if (Population(a_ours) < a_cap) {
					linked.push_back(0xFF000100 + static_cast<std::uint32_t>(linked.size()));
				}
				Look();
			}
			return linked.size();
		}
	};
}

TEST("put away count: twenty days of a beacon with everyone put away never go over the cap")
{
	constexpr std::size_t CAP = 12;  // 10 and a charisma of 2
	World                 world;
	CHECK(world.Days(20, CAP, true) == CAP);
	CHECK(world.off.size() == CAP);  // everyone is put away all along
	World before;
	CHECK(before.Days(20, CAP, false) == 20);  // what the game's count alone comes to: one more every day
}

TEST("put away count: the population is the same before the session, during it and after")
{
	World world;
	world.linked = { 0xFF000101, 0xFF000102, 0xFF000103 };
	CHECK(world.Population(true) == 3);
	world.Look();
	CHECK(world.Population(true) == 3);
	CHECK(world.Population(false) == 0);
	for (const auto& one : world.away.All()) {
		CHECK(one.enable);
		world.off.erase(one.ref);
	}
	CHECK(world.Population(true) == 3);
}

TEST("put away count: only one the game left out for a disable of ours is added, so none counts twice")
{
	static_assert(Adds(PutAwayOne()));
	const auto with = [](auto a_change) {
		auto facts = PutAwayOne();
		a_change(facts);
		return Adds(facts);
	};
	CHECK(!with([](Facts& a_one) { a_one.ours = false; }));            // its own game disabled it
	CHECK(!with([](Facts& a_one) { a_one.linked = false; }));          // moved to another settlement
	CHECK(!with([](Facts& a_one) { a_one.disabledBefore = false; }));  // our disable landed as the game counted
	CHECK(!with([](Facts& a_one) { a_one.disabledAfter = false; }));   // a save cleared its flag as the game counted
	CHECK(!with([](Facts& a_one) { a_one.deleted = true; }));
	CHECK(!Adds(Facts{}));
}

TEST("put away count: the book names those put away at that workbench by a disable of ours, and no others")
{
	PutAway::Settlers away;
	away.Begin();
	away.Judge(0xFF000103, SANCTUARY, false, false);
	away.Judge(0xFF000101, SANCTUARY, false, false);
	away.Judge(0xFF000102, SANCTUARY, false, false);
	away.Judge(0xFF000104, CASTLE, false, false);
	CHECK(away.GameDisabled(0xFF000102));
	CHECK((away.OursAt(SANCTUARY) == std::vector<std::uint32_t>{ 0xFF000101, 0xFF000103 }));
	CHECK(away.OursAt(CASTLE) == std::vector<std::uint32_t>{ 0xFF000104 });
	CHECK(away.OursAt(0).empty());
}

TEST("put away count: one its own game disabled since counts for nothing, as in a game alone")
{
	World world;
	world.linked = { 0xFF000101, 0xFF000102 };
	world.Look();
	CHECK(world.away.GameDisabled(0xFF000102));
	CHECK(world.Population(true) == 1);
}

TEST("put away count: the values the game's count goes through")
{
	CHECK(PutAwayCount::CountsValue(9, 0));
	CHECK(PutAwayCount::CountsValue(9, 1u << 4));
	CHECK(!PutAwayCount::CountsValue(9, 1u << 1));  // out of use
	CHECK(!PutAwayCount::CountsValue(8, 0));
}

TEST("put away count: a workbench is recounted once, when what was done there last has had time to land")
{
	Due due;
	due.Ask(0, 1000);  // no workbench
	CHECK(due.Empty());
	due.Ask(SANCTUARY, 1000);
	due.Ask(CASTLE, 1500);
	due.Ask(SANCTUARY, 2000);
	CHECK(due.Take(1000 + Due::AFTER_MS).empty());
	CHECK(due.Take(1500 + Due::AFTER_MS) == std::vector<std::uint32_t>{ CASTLE });
	CHECK(due.Take(2000 + Due::AFTER_MS) == std::vector<std::uint32_t>{ SANCTUARY });
	CHECK(due.Empty());
	due.Ask(SANCTUARY, 1000);
	due.Clear();  // a load
	CHECK(due.Take(100000).empty());
}
