// The raids underway and their dead (common/RaidBook.h).

#include "Test.h"

#include "RaidBook.h"

#include <cstdint>
#include <numeric>
#include <vector>

namespace
{
	using RaidBook::Book;
	using RaidBook::Dead;
	using RaidBook::Raid;
	using Ids = std::vector<std::uint32_t>;

	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t OTHER_BENCH = 0x000250FF;
	constexpr std::uint32_t ANNA = 0x00010001;
	constexpr std::uint32_t BORIS = 0x00010002;
	constexpr std::uint32_t CLEO = 0x00010003;
	constexpr std::uint32_t HOST = 1;
	constexpr std::uint32_t BOB = 2;
	constexpr std::uint32_t CAROL = 3;
}

TEST("raid book: a raid's settlers only grow while it runs, and it goes as it is over or its player leaves")
{
	Book book;
	CHECK(book.Report(HOST, { { BENCH, 0, { BORIS, ANNA, ANNA, 0 } } }));
	CHECK((book.Raids() == std::vector<Raid>{ { BENCH, HOST, { ANNA, BORIS } } }));
	CHECK(!book.Report(HOST, { { BENCH, 0, { ANNA, BORIS } } }));  // no news
	CHECK(!book.Report(HOST, { { BENCH, 0, { BORIS } } }));        // Anna died there, and stays known
	CHECK(book.Report(HOST, { { BENCH, 0, { CLEO } } }));
	CHECK((book.Raids().front().settlers == Ids{ ANNA, BORIS, CLEO }));
	CHECK(book.Report(HOST, {}));
	CHECK(book.Raids().empty());
	CHECK(book.Report(HOST, { { BENCH, 0, { CLEO } } }));  // another raid there: from the start
	CHECK((book.Raids().front().settlers == Ids{ CLEO }));
	CHECK(book.Left(HOST));
	CHECK(book.Raids().empty());
	CHECK(!book.Left(HOST));
}

TEST("raid book: whose raid it is comes from who told it, and one player's word leaves another's raid alone")
{
	Book book;
	book.Report(BOB, { { BENCH, HOST, { ANNA } } });
	CHECK(book.Raids().front().raider == BOB);
	book.Report(HOST, { { OTHER_BENCH, 0, { BORIS } } });
	book.Report(HOST, {});
	CHECK((book.Raids() == std::vector<Raid>{ { BENCH, BOB, { ANNA } } }));
}

TEST("raid book: a settler who dies in a raid is the raid's dead, known after it is over, and anyone else's death is an ordinary one")
{
	Book book;
	book.Report(HOST, { { BENCH, 0, { ANNA, BORIS } } });
	CHECK((book.Die(ANNA) == Dead{ ANNA, { HOST } }));
	CHECK(!book.Die(ANNA));  // told already
	CHECK(!book.Die(CLEO));
	CHECK(!book.Has(CLEO));
	book.Report(HOST, {});
	CHECK(book.Has(ANNA));
	CHECK((book.AllDead() == std::vector<Dead>{ { ANNA, { HOST } } }));
	CHECK(!book.Die(BORIS));  // the raid is over
	CHECK(!book.Has(BORIS));
}

TEST("raid book: the death is real only for the raider")
{
	CHECK(RaidBook::RealFor({ HOST }, HOST));
	CHECK(!RaidBook::RealFor({ HOST }, BOB));
	CHECK(!RaidBook::RealFor({ BOB }, HOST));  // the host's save is kept too
	CHECK(RaidBook::RealFor({}, BOB));         // no raid's: everybody's
	CHECK(RaidBook::RealFor({ HOST, BOB }, BOB));
	CHECK(!RaidBook::RealFor({ HOST, BOB }, CAROL));
}

TEST("raid book: a settler is spared in every world but the raider's own")
{
	const std::vector<Raid> raids{ { BENCH, HOST, { ANNA, BORIS } }, { BENCH, BOB, { BORIS } } };
	CHECK(!RaidBook::Spares(raids, ANNA, HOST));
	CHECK(RaidBook::Spares(raids, ANNA, BOB));
	CHECK(!RaidBook::Spares(raids, BORIS, BOB));  // in Bob's raid too
	CHECK(RaidBook::Spares(raids, BORIS, CAROL));
	CHECK(!RaidBook::Spares(raids, CLEO, CAROL));
	CHECK(!RaidBook::Spares({}, ANNA, CAROL));
}

TEST("raid book: only a raider's own game brings the dead back, and with two raids it takes both")
{
	Book book;
	book.Report(HOST, { { BENCH, 0, { ANNA } } });
	book.Report(BOB, { { BENCH, 0, { ANNA } } });
	CHECK((book.Die(ANNA) == Dead{ ANNA, { HOST, BOB } }));
	CHECK(!book.Alive(ANNA, CAROL));
	CHECK((book.DeadFor(ANNA) == Ids{ HOST, BOB }));
	CHECK(!book.Alive(ANNA, HOST));  // still dead in Bob's
	CHECK((book.DeadFor(ANNA) == Ids{ BOB }));
	CHECK(book.Alive(ANNA, BOB));
	CHECK(!book.Has(ANNA));
	CHECK(!book.Alive(ANNA, BOB));
}

TEST("raid book: one already a raid's dead who dies in a second player's raid is told again with both")
{
	Book book;
	book.Report(HOST, { { BENCH, 0, { ANNA } } });
	book.Die(ANNA);
	book.Report(HOST, {});
	book.Report(BOB, { { BENCH, 0, { ANNA } } });
	CHECK((book.Die(ANNA) == Dead{ ANNA, { HOST, BOB } }));
}

TEST("raid book: the dead kept with a session are back, and a broken entry is left out")
{
	Book book;
	book.Restore({ { ANNA, { BOB, HOST, HOST } }, { BORIS, {} }, { 0, { HOST } } });
	CHECK((book.AllDead() == std::vector<Dead>{ { ANNA, { HOST, BOB } } }));
	book.Clear();
	CHECK(book.AllDead().empty());
}

TEST("raid book: no player's word fills the book past its limits, or names a place twice")
{
	Book              book;
	std::vector<Raid> many;
	for (std::uint32_t i = 0; i < 20; ++i) {
		many.push_back({ 0x100 + i, 0, {} });
	}
	for (std::uint32_t player = 1; player <= 10; ++player) {
		book.Report(player, many);
	}
	CHECK(book.Raids().size() == RaidBook::MAX_RAIDS);
	CHECK(std::ranges::count(book.Raids(), 1u, &Raid::raider) == static_cast<std::ptrdiff_t>(RaidBook::MAX_RAIDS_EACH));
	CHECK(!book.Report(1, many));  // the same again, with the book full
	Ids crowd(600);
	std::iota(crowd.begin(), crowd.end(), 1000u);
	Book one;
	one.Report(HOST, { { BENCH, 0, { 5000 } } });
	one.Report(HOST, { { BENCH, 0, crowd }, { BENCH, 0, { ANNA } }, { 0, 0, { ANNA } } });
	REQUIRE(one.Raids().size() == 1);
	CHECK(one.Raids().front().settlers.size() == RaidBook::MAX_RAID_SETTLERS);
	CHECK((one.RaidersOf(5000) == Ids{ HOST }));  // one known already isn't pushed out
	CHECK(one.RaidersOf(ANNA).empty());
}

TEST("raid book: a death its raider's game names as a raid's is one with no raid on the list, before or after it")
{
	Book book;
	CHECK(!book.Die(ANNA, HOST));  // on no raid of theirs
	CHECK(!book.Report(HOST, { { .bench = BENCH, .settlers = { ANNA, BORIS }, .over = true } }));
	CHECK((book.Die(ANNA, HOST) == Dead{ ANNA, { HOST } }));  // the raid was fought with the link down, or before the session
	CHECK(!book.Die(ANNA, HOST));
	book.Report(BOB, { { BENCH, 0, { ANNA, BORIS } } });
	CHECK((book.Die(BORIS, HOST) == Dead{ BORIS, { HOST, BOB } }));
	CHECK(!book.Die(CLEO, 0));
}

TEST("raid book: neither the death ahead of its raid nor the raid ahead of its death kills another player's settler")
{
	const std::vector<Raid> raids{ { BENCH, HOST, { ANNA } } };
	for (const auto& known : { std::vector<Raid>{}, raids }) {
		CHECK(!RaidBook::Kills({ HOST }, known, ANNA, BOB));
		CHECK(!RaidBook::Kills({ HOST }, known, ANNA, CAROL));
	}
	CHECK(RaidBook::Kills({ HOST }, raids, ANNA, HOST));
	CHECK(!RaidBook::Kills({ HOST }, { { BENCH, BOB, { ANNA } } }, ANNA, BOB));  // Bob raids there too, and she fell in the host's alone
	CHECK(!RaidBook::Kills({ HOST }, {}, ANNA, HOST));  // their raid is over: a world of theirs from before it keeps her
	CHECK(!RaidBook::Kills({}, raids, ANNA, BOB));  // told as an ordinary one
	CHECK(RaidBook::Kills({}, raids, ANNA, HOST));
	CHECK(RaidBook::Kills({}, raids, CLEO, BOB));
}

TEST("raid book: a dedicated server's players are all alike, and nobody but the raider loses the settlers")
{
	Book book;  // no host: players 2 and 3 only
	book.Report(BOB, { { BENCH, 0, { ANNA } } });
	const auto death = book.Die(ANNA);
	REQUIRE(death.has_value());
	CHECK(RaidBook::Kills(death->raiders, book.Raids(), ANNA, BOB));
	CHECK(!RaidBook::Kills(death->raiders, book.Raids(), ANNA, CAROL));
	book.Left(BOB);
	CHECK((book.AllDead() == std::vector<Dead>{ { ANNA, { BOB } } }));
}

TEST("raid book: what is over protects nobody, and is judged for its own player alone")
{
	Book book;
	book.Report(BOB, { { .bench = BENCH, .settlers = { ANNA }, .over = true } });
	CHECK(book.Raids().empty());
	CHECK(book.Listed(BOB, ANNA));
	CHECK(!book.Listed(HOST, ANNA));
	CHECK(!book.Listed(BOB, BORIS));
	CHECK(!book.Die(ANNA));        // an ordinary death: no mark
	CHECK(!book.Die(ANNA, HOST));  // a mark of somebody else's
	book.Left(BOB);
	CHECK(!book.Listed(BOB, ANNA));
}

TEST("raid book: a session that goes back with the host's older save forgets the dead of the host's raids since, and nobody else's")
{
	const std::vector<Dead> copy{ { ANNA, { HOST } } };
	const std::vector<Dead> now{ { ANNA, { HOST } }, { BORIS, { HOST } }, { CLEO, { HOST, BOB } } };
	CHECK((RaidBook::WentBack(copy, now, HOST) == std::vector<Dead>{ { ANNA, { HOST } }, { CLEO, { BOB } } }));
	CHECK((RaidBook::WentBack(now, copy, HOST) == std::vector<Dead>{ { ANNA, { HOST } }, { BORIS, { HOST } }, { CLEO, { HOST } } }));
}
