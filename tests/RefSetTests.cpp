// References remembered by ID and handle (src/game/RefSet.h), and what the workshop remembers so: an ID freed by a scrapped
// piece, a wire taken off or a load names another piece later, which is none of those.

#include "Test.h"

#include "game/RefSet.h"
#include "game/SharedWorkshop.h"
#include "game/WorkshopPower.h"

#include <map>
#include <vector>

namespace
{
	constexpr std::uint32_t WIRE = 0xFF001003;
	constexpr std::uint32_t PIECE = 0xFF001001;
	constexpr std::uint32_t FIRST = 0x00100007;
	constexpr std::uint32_t SECOND = 0x00200007;
}

TEST("ref set: another reference with a remembered one's ID is not it")
{
	RefSet set;
	set.Add(WIRE, FIRST);
	CHECK(set.Has(WIRE, FIRST));
	CHECK(!set.Has(WIRE, SECOND));
	CHECK(!set.Has(WIRE, 0));
	CHECK(!set.Has(PIECE, FIRST));
	set.Add(WIRE, SECOND);  // remembered in its turn
	CHECK(set.Has(WIRE, SECOND));
	CHECK(!set.Has(WIRE, FIRST));
	set.Forget(WIRE);
	CHECK(set.Empty());
}

// One player's game in a session of any size: its own generator, built after a wire to a friend's piece was taken off, has
// the wire's ID. The stray audit runs every few seconds, and took it off its own grid.
TEST("shared workshop: a generator built with a removed wire's ID keeps its power")
{
	RefSet                             made;
	std::map<std::uint32_t, std::uint32_t> world;  // ID -> handle
	const auto                         handleOf = [&](std::uint32_t a_id) { const auto it = world.find(a_id); return it != world.end() ? it->second : 0u; };
	WorkshopPower::Grid grid;
	grid.nodes = { WIRE, PIECE };
	const std::vector<WorkshopPower::Grid> grids{ grid };

	world[WIRE] = FIRST;
	made.Add(WIRE, FIRST);
	CHECK(SharedWorkshop::Strays(grids, made.Ids(handleOf)) == std::vector<std::uint32_t>{ WIRE });  // on its way out, and still named
	world.erase(WIRE);
	CHECK(SharedWorkshop::Strays(grids, made.Ids(handleOf)) == std::vector<std::uint32_t>{ WIRE });  // gone, and named by a grid: said
	world[WIRE] = SECOND;  // the generator
	CHECK(SharedWorkshop::Strays(grids, made.Ids(handleOf)).empty());
	CHECK(made.Empty());
}

TEST("shared workshop: a piece kept as ours and scrapped is gone, though a new one has its ID")
{
	const SharedWorkshop::KeptAs kept{ .handle = FIRST };
	CHECK(SharedWorkshop::StillThat(kept, FIRST));
	CHECK(!SharedWorkshop::StillThat(kept, SECOND));
	CHECK(!SharedWorkshop::StillThat(kept, 0));
	CHECK(!SharedWorkshop::StillThat({}, 0));
}
