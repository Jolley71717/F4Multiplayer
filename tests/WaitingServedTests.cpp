// The host's game asked for what friends did while the host was away (src/game/WaitingServed.h).

#include "Test.h"

#include "game/SharedWorkshop.h"
#include "game/WaitingServed.h"

using namespace std::chrono_literals;
using namespace WaitingServed;

namespace
{
	namespace Op = Protocol::WorkshopRequestOp;
	constexpr std::uint32_t WORLD = 0x3C, CELL = 0x1234;
	constexpr std::uint32_t PIECE = 0xFF000100;

	Protocol::WorkshopRequest Asked(std::uint32_t a_number, std::uint8_t a_op = Op::kBuild, std::uint32_t a_player = 2)
	{
		Protocol::WorkshopRequest request{ .seq = Protocol::WAITING_SEQ + a_number, .op = a_op, .workshop = 0x250FE };
		request.playerId = a_player;
		return request;
	}
}

TEST("waiting served: a request that waited is known by the server's number, and only those pass an edit rule turned off since")
{
	auto live = Asked(0);
	live.seq = Protocol::WAITING_SEQ - 1;
	CHECK(!Waited(live));
	CHECK(Waited(Asked(0)));
	CHECK(MayEdit(live, true));
	CHECK(!MayEdit(live, false));
	CHECK(MayEdit(Asked(1), false));
}

TEST("waiting served: the friend is judged by where they stood as they asked: the workbench's own cell or worldspace")
{
	auto outside = Asked(1);
	outside.askedWorldspace = WORLD;
	outside.askedAt = { 100.0f, 200.0f, 300.0f };
	REQUIRE(AskedFrom(outside, 0, WORLD));
	CHECK((*AskedFrom(outside, 0, WORLD))[1] == 200.0f);
	CHECK(SharedWorkshop::AskerNear(AskedFrom(outside, 0, WORLD), { 0.0f, 0.0f, 0.0f }));
	CHECK(!AskedFrom(outside, 0, WORLD + 1));
	CHECK(!AskedFrom(outside, CELL, WORLD));  // the workbench is indoors, they were not
	CHECK(!AskedFrom(outside, CELL, 0));

	auto inside = outside;
	inside.askedCell = CELL;
	CHECK(AskedFrom(inside, CELL, 0));
	CHECK(!AskedFrom(inside, CELL + 1, 0));
	CHECK(!AskedFrom(inside, 0, WORLD));  // the workbench is outside, they were indoors

	CHECK(!AskedFrom(Asked(1), 0, 0));  // nowhere known, on either side
	outside.askedAt[0] = 1.0e6f;
	CHECK(!SharedWorkshop::AskerNear(AskedFrom(outside, 0, WORLD), { 0.0f, 0.0f, 0.0f }));
}

TEST("waiting served: a refusal that comes again every few seconds is said once, another one is said")
{
	Refusals refusals;
	CHECK(!refusals.Said(Asked(1), Why::kBenchNotLoaded));
	refusals.Note(Asked(1), Why::kBenchNotLoaded);
	CHECK(refusals.Said(Asked(1), Why::kBenchNotLoaded));
	CHECK(!refusals.Said(Asked(2), Why::kBenchNotLoaded));
	CHECK(!refusals.Said(Asked(1), Why::kBenchUnopened));
	refusals.Note(Asked(1), Why::kBenchUnopened);
	CHECK(!refusals.Said(Asked(1), Why::kBenchNotLoaded));
	refusals.Note(Asked(1), Why::kApplied);
	CHECK(!refusals.Said(Asked(1), Why::kBenchUnopened));

	auto live = Asked(0);
	live.seq = 7;
	refusals.Note(live, Why::kHostBusy);
	CHECK(!refusals.Said(live, Why::kHostBusy));  // each request of a friend who is there is said

	for (std::uint32_t i = 1; i <= Refusals::MAX_KEPT + 1; ++i) {
		refusals.Note(Asked(i), Why::kBenchNotLoaded);
	}
	CHECK(!refusals.Said(Asked(1), Why::kBenchNotLoaded));
	CHECK(refusals.Said(Asked(2), Why::kBenchNotLoaded));
}

TEST("waiting served: what each friend built is said once, when the last of it stands, without what was scrapped again")
{
	Built                   built;
	Built::Clock::time_point now{ 1h };
	CHECK(built.Say(now).empty());
	for (std::uint32_t i = 0; i < 14; ++i, now += 5s) {
		built.Done(Asked(i), PIECE + i, now);
		CHECK(built.Say(now + 5s).empty());
	}
	built.Done(Asked(20, Op::kBuild, 3), PIECE + 50, now);
	built.Done(Asked(21, Op::kBuild, 4), PIECE + 60, now);
	built.Done(Asked(22, Op::kScrap, 3), PIECE + 60, now);  // another friend's scrap of it, done right after
	built.Done(Asked(23, Op::kMove, 3), PIECE + 1, now);
	built.Done(Asked(24, Op::kWire, 3), PIECE + 70, now);
	auto live = Asked(0);
	live.seq = 7;
	built.Done(live, PIECE + 80, now);
	CHECK(built.Say(now + 7s).empty());
	const auto lines = built.Say(now + 8s);
	REQUIRE(lines.size() == 2);
	CHECK(lines[0].player == 2);
	CHECK(lines[0].pieces == 14);
	CHECK(lines[1].player == 3);
	CHECK(lines[1].pieces == 1);
	CHECK(built.Say(now + 1h).empty());
}
