#include "Test.h"

#include "game/WorkshopResend.h"

using namespace WorkshopResend;
using namespace std::chrono_literals;

namespace
{
	constexpr std::uint32_t HOST = 1, US = 2, OTHER_FRIEND = 3;
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t BED = 0x0001A2B3;     // a piece of the world: every game's
	constexpr std::uint32_t BUILT = 0xFF000A01;   // one made at runtime
	const auto              T0 = Clock::time_point{} + 1h;

	Protocol::WorkshopItem Item(std::uint32_t a_player, std::uint32_t a_ref, float a_x, std::uint8_t a_op = Protocol::WorkshopOp::kPlaced, std::uint32_t a_base = 0x00020001)
	{
		Protocol::WorkshopItem item;
		item.playerId = a_player;
		item.refId = a_ref;
		item.op = a_op;
		item.base = a_base;
		item.workshop = BENCH;
		item.position[0] = a_x;
		return item;
	}

	Report Ours(std::uint32_t a_ref, float a_x, std::uint8_t a_op = Protocol::WorkshopOp::kPlaced, std::uint32_t a_handle = 7)
	{
		return { Item(0, a_ref, a_x, a_op), UsedIds::Of(a_ref, a_handle) };
	}

	// The session's word on a piece, as the game takes it (WorkshopSync::Apply).
	Newer Hear(Heard& a_heard, Reports& a_reports, const Protocol::WorkshopItem& a_item)
	{
		const auto known = a_heard.Of(a_item.playerId, a_item.refId);
		a_heard.Note(a_item);
		return a_reports.Arrived(a_item, known);
	}
}

TEST("workshop resend: a move sent into a failing link, and a scrap made while it is down, go again; what went long before does not")
{
	Reports reports;
	reports.Sent(Ours(BUILT, 1), T0);
	reports.Sent(Ours(BED, 5), T0 + 50s);
	reports.LinkLost(T0 + RESEND_WINDOW + 1s);
	reports.Keep(Ours(BED + 1, 9, Protocol::WorkshopOp::kScrapped));
	const auto again = reports.Take();
	REQUIRE(again.size() == 2);
	CHECK(again[0].item.refId == BED);
	CHECK(again[0].item.position[0] == 5);
	CHECK(again[1].item.op == Protocol::WorkshopOp::kScrapped);
	CHECK(reports.Take().empty());  // once
}

TEST("workshop resend: only the last word on each piece goes, in order; another piece under the same ID keeps its own")
{
	Reports reports;
	reports.Sent(Ours(BED, 1), T0);
	reports.LinkLost(T0 + 1s);
	reports.Keep(Ours(BED, 2));
	reports.Keep(Ours(BUILT, 0, Protocol::WorkshopOp::kScrapped, 7));
	reports.Keep(Ours(BUILT, 3, Protocol::WorkshopOp::kPlaced, 8));  // built since: it took the ID
	const auto again = reports.Take();
	REQUIRE(again.size() == 3);
	CHECK(again[0].item.position[0] == 2);
	CHECK(again[1].item.op == Protocol::WorkshopOp::kScrapped);
	CHECK(again[2].item.op == Protocol::WorkshopOp::kPlaced);
}

TEST("workshop resend: a piece moved again after the welcome is not sent back to where it stood before")
{
	Reports reports;
	reports.Keep(Ours(BED, 2));
	reports.Sent(Ours(BED, 3), T0);
	CHECK(reports.Kept() == 0);
	reports.LinkLost(T0 + 1s);
	const auto again = reports.Take();
	REQUIRE(again.size() == 1);
	CHECK(again[0].item.position[0] == 3);
}

TEST("workshop resend: the session's older move of the piece is not taken over ours, and ours goes")
{
	Heard   heard;
	Reports reports;
	CHECK(Hear(heard, reports, Item(HOST, BED, 1)) == Newer::kNone);
	reports.Sent(Ours(BED, 5), T0);
	reports.LinkLost(T0 + 20s);
	heard.Again();
	CHECK(Hear(heard, reports, Item(HOST, BED, 1)) == Newer::kOurs);  // the welcome's building: as we knew it
	CHECK(reports.Take().size() == 1);
}

TEST("workshop resend: a piece someone else moved or scrapped while our link was down stays theirs")
{
	for (const auto& theirs : { Item(HOST, BED, 8), Item(OTHER_FRIEND, BED, 1), Item(HOST, BED, 1, Protocol::WorkshopOp::kScrapped) }) {
		Heard   heard;
		Reports reports;
		Hear(heard, reports, Item(HOST, BED, 1));
		reports.Keep(Ours(BED, 5));
		heard.Again();
		CHECK(Hear(heard, reports, theirs) == Newer::kTheirs);
		CHECK(reports.Take().empty());
	}
	{
		// Scrapped before our link went, but still standing here (our game had refused the scrap), and moved since: no older than ours.
		Heard   heard;
		Reports reports;
		Hear(heard, reports, Item(HOST, BED, 1, Protocol::WorkshopOp::kScrapped));
		reports.Keep(Ours(BED, 5));
		heard.Again();
		CHECK(Hear(heard, reports, Item(HOST, BED, 1, Protocol::WorkshopOp::kScrapped)) == Newer::kTheirs);
		CHECK(reports.Kept() == 0);
	}
	// One we had heard nothing of before.
	Heard   heard;
	Reports reports;
	reports.Keep(Ours(BED, 5));
	CHECK(Hear(heard, reports, Item(HOST, BED, 8)) == Newer::kTheirs);
	// Another player's built piece that has the ID of ours is no word on ours.
	reports.Keep(Ours(BUILT, 5));
	CHECK(Hear(heard, reports, Item(HOST, BUILT, 8)) == Newer::kNone);
	CHECK(reports.Kept() == 1);
}

TEST("workshop resend: a request is asked again only of a piece that stands as it did")
{
	Heard heard;
	heard.Note(Item(HOST, BUILT, 1));
	heard.Note(Item(HOST, BUILT + 1, 1));
	heard.Note(Item(HOST, BUILT + 2, 1));
	heard.Note(Item(HOST, BUILT + 3, 1));
	const auto then = [&](std::uint32_t a_ref) { return heard.Of(HOST, a_ref); };
	const auto same = then(BUILT), moved = then(BUILT + 1), gone = then(BUILT + 2), another = then(BUILT + 3);
	heard.Again();
	heard.Note(Item(HOST, BUILT, 1));
	heard.Note(Item(HOST, BUILT + 1, 4));
	heard.Note(Item(HOST, BUILT + 3, 1, Protocol::WorkshopOp::kPlaced, 0x00020002));  // another object under its ID
	CHECK(heard.Unchanged(HOST, BUILT, same));
	CHECK(!heard.Unchanged(HOST, BUILT + 1, moved));
	CHECK(!heard.Unchanged(HOST, BUILT + 2, gone));
	CHECK(!heard.Unchanged(HOST, BUILT + 3, another));
	CHECK(!heard.Unchanged(OTHER_FRIEND, BUILT, same));
	CHECK(!heard.Unchanged(HOST, BUILT, std::nullopt));  // not known then: not asked blindly
	// A piece of the world nobody moved goes unsaid; one scrapped is said.
	CHECK(heard.Unchanged(0, BED, std::nullopt));
	heard.Note(Item(HOST, BED, 0, Protocol::WorkshopOp::kScrapped));
	CHECK(!heard.Unchanged(0, BED, std::nullopt));
	heard.Done();
	CHECK(heard.Size() == 4);  // what the session keeps no longer is forgotten
}

TEST("workshop resend: the session's building is all here once the server's list after it came, or after a quiet while")
{
	CatchUp catchUp;
	CHECK(!catchUp.Done(T0));
	catchUp.Welcomed(T0);
	CHECK(!catchUp.Done(T0 + 1s));
	catchUp.Told();
	CHECK(catchUp.Done(T0 + 1s));
	CHECK(!catchUp.Done(T0 + 1h));  // once a welcome
	catchUp.Welcomed(T0);
	catchUp.Item(T0 + 5s);
	CHECK(!catchUp.Done(T0 + 5s + CATCH_UP_QUIET - 1ms));
	CHECK(catchUp.Done(T0 + 5s + CATCH_UP_QUIET));
	catchUp.Welcomed(T0);
	catchUp.Clear();  // the link failed again
	CHECK(!catchUp.Done(T0 + 1h));
}
