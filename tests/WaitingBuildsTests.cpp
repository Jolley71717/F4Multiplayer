// What friends ask for at the host's settlements while the host is away (common/WaitingBuilds.h): the list alone, then a
// real server between three games: the host's, a builder's and another friend's.

#include "Test.h"

#include "ServerFixture.h"
#include "SessionFile.h"
#include "WaitingBuilds.h"

#include <algorithm>
#include <map>
#include <set>

using namespace std::chrono_literals;
using namespace TestServer;

namespace
{
	using Protocol::WaitingPiece;
	using Protocol::WorkshopAnswer;
	using Protocol::WorkshopItem;
	using Protocol::WorkshopRequest;
	using WaitingBuilds::Asker;
	using WaitingBuilds::Book;
	using WaitingBuilds::Out;
	using WaitingBuilds::Piece;
	using WaitingBuilds::Taken;
	using Why = WorkshopAnswer::Why;
	namespace Op = Protocol::WorkshopRequestOp;
	using Time = WaitingBuilds::Clock::time_point;

	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t OTHER_BENCH = 0x0001F0A5;
	constexpr std::uint32_t LAMP = 0x000560DF;
	constexpr std::uint32_t POST = 0x0001D971;
	constexpr std::uint32_t BEN = 2, CAT = 3;
	constexpr std::uint32_t RUN = 0xFF000000;
	constexpr std::uint64_t WORLD = 0xBE;

	WorkshopRequest Build(std::uint32_t a_seq, std::uint32_t a_own, float a_x = 0.0f, std::uint32_t a_base = LAMP, std::uint32_t a_bench = BENCH)
	{
		return { .seq = a_seq, .op = Op::kBuild, .workshop = a_bench, .base = a_base, .position = { a_x, 0.0f, 0.0f }, .target = a_own };
	}

	WorkshopRequest Edit(std::uint32_t a_seq, std::uint8_t a_op, std::uint32_t a_target, std::uint32_t a_builder = 0, float a_x = 0.0f)
	{
		return { .seq = a_seq, .op = a_op, .workshop = BENCH, .position = { a_op == Op::kMove ? a_x : 0.0f, 0.0f, 0.0f }, .target = a_target, .builder = a_builder };
	}

	WorkshopRequest Wire(std::uint32_t a_seq, std::uint32_t a_from, std::uint32_t a_fromBuilder, std::uint32_t a_to, std::uint32_t a_toBuilder)
	{
		return { .seq = a_seq, .op = Op::kWire, .workshop = BENCH, .wireFrom = a_from, .wireTo = a_to, .builder = a_fromBuilder, .toBuilder = a_toBuilder };
	}

	// The list, asked as the server asks it.
	struct List
	{
		Book book;
		Time now{ 1h };
		Out  out;  // of the last call

		Taken Ask(std::uint32_t a_player, WorkshopRequest a_request)
		{
			out = {};
			const Piece from{ a_request.builder, a_request.op == Op::kWire ? a_request.wireFrom : a_request.op == Op::kBuild ? 0 : a_request.target, a_request.builder ? WORLD : 0 };
			const Piece to{ a_request.toBuilder, a_request.wireTo, a_request.toBuilder ? WORLD : 0 };
			return book.Take(a_request, a_request, { a_player, a_player, a_request.seq }, { a_player, a_request.op == Op::kBuild ? a_request.target : 0, WORLD }, from, to, now, out);
		}

		std::vector<WorkshopRequest> Next() { return book.Next(now, out); }

		void Answer(std::uint32_t a_number, Why a_why, std::uint32_t a_ref = 0, bool a_near = false)
		{
			out = {};
			book.Answered(a_number, a_why, a_ref, a_near, now, out);
			now += WaitingBuilds::PACE;
		}

		// What the last call told the asker, or nothing.
		std::optional<Why> Told(std::uint32_t a_player, std::uint32_t a_seq) const
		{
			std::optional<Why> why;
			for (const auto& tell : out.tells) {
				if (tell.asker.player == a_player && tell.asker.seq == a_seq) {
					why = tell.why;
				}
			}
			return why;
		}
	};
}

// ---- the list ----------------------------------------------------------------------------------------
TEST("waiting builds: asked in the order they came, one at a time, each once, under numbers of the server's own")
{
	List list;
	for (std::uint32_t i = 1; i <= 3; ++i) {
		CHECK(list.Ask(BEN, Build(i, RUN + i)) == Taken::kWaits);
		CHECK(list.Told(BEN, i) == Why::kWaits);
	}
	std::set<std::uint32_t> numbers;
	for (std::uint32_t i = 1; i <= 3; ++i) {
		const auto next = list.Next();
		REQUIRE(next.size() == 1);
		CHECK(next[0].target == RUN + i);
		CHECK(next[0].playerId == BEN);
		CHECK(next[0].seq >= Protocol::WAITING_SEQ);
		CHECK(numbers.insert(next[0].seq).second);
		CHECK(list.Next().empty());  // not another before its answer
		list.Answer(next[0].seq, Why::kApplied, RUN + 0x100 + i);
		CHECK(list.Told(BEN, i) == Why::kApplied);
		REQUIRE(list.out.owed.size() == 1);
		CHECK(list.out.owed[0].made == RUN + 0x100 + i);
		const auto was = list.out;
		list.Answer(next[0].seq, Why::kApplied, RUN + 0x200);  // the same answer again: nothing
		CHECK(list.out.tells.empty());
		CHECK(list.out.owed.empty());
	}
	CHECK(list.book.Entries().empty());
	// Another settlement doesn't wait for this one.
	list.Ask(BEN, Build(4, RUN + 4));
	list.Ask(BEN, Build(5, RUN + 5, 0.0f, LAMP, OTHER_BENCH));
	CHECK(list.Next().size() == 2);
}

TEST("waiting builds: asked again every few seconds while the host is away, and never given up for that")
{
	List list;
	list.Ask(BEN, Build(1, RUN + 1));
	int asked = 0;
	for (const auto end = list.now + 10min; list.now < end; list.now += 250ms) {
		for (const auto& request : list.Next()) {
			++asked;
			list.Answer(request.seq, Why::kBenchNotLoaded);
		}
	}
	CHECK(asked >= 40);
	CHECK(asked <= 60);
	CHECK(list.book.Entries().size() == 1);
}

TEST("waiting builds: a piece whose 3D never comes lets the others by, and is refused after ten rounds with the host there")
{
	List list;
	constexpr std::uint32_t STUCK = RUN + 0x50;
	list.Ask(CAT, Edit(1, Op::kScrap, STUCK));
	for (std::uint32_t i = 1; i <= 5; ++i) {
		list.Ask(BEN, Build(i, RUN + i));
	}
	int  stuckAsked = 0;
	auto buildsDone = list.now;
	int  built = 0;
	for (const auto end = list.now + 10min; list.now < end; list.now += 250ms) {
		for (const auto& request : list.Next()) {
			if (request.op == Op::kScrap) {
				++stuckAsked;
				list.Answer(request.seq, Why::kBenchNotLoaded, 0, true);
				if (const auto told = list.Told(CAT, 1)) {
					CHECK(*told == Why::kBenchNotLoaded);
				}
			} else {
				++built;
				buildsDone = list.now;
				list.Answer(request.seq, Why::kApplied, RUN + 0x100 + request.target);
			}
		}
	}
	CHECK(built == 5);
	CHECK(buildsDone - Time{ 1h } < 30s);
	CHECK(stuckAsked == WaitingBuilds::MAX_MISSES);
	CHECK(list.book.Entries().empty());

	// The host's place not known: others taken at that settlement say as well that it is loaded.
	List blind;
	blind.Ask(CAT, Edit(1, Op::kScrap, STUCK));
	stuckAsked = 0;
	for (std::uint32_t i = 1; i <= 200 && !blind.book.Entries().empty(); ++i) {
		blind.Ask(BEN, Build(i, RUN + i));
		for (int frame = 0; frame < 60; ++frame, blind.now += 250ms) {
			for (const auto& request : blind.Next()) {
				stuckAsked += request.op == Op::kScrap;
				blind.Answer(request.seq, request.op == Op::kScrap ? Why::kBenchNotLoaded : Why::kApplied, request.op == Op::kScrap ? 0 : RUN + 0x100 + i);
			}
		}
	}
	CHECK(blind.book.Entries().empty());
	CHECK(stuckAsked > WaitingBuilds::MAX_MISSES);
	CHECK(stuckAsked <= 3 * WaitingBuilds::MAX_MISSES);
}

TEST("waiting builds: what depends on a piece that isn't loaded waits behind it, in its order")
{
	List list;
	list.Ask(BEN, Build(1, RUN + 1));
	list.Ask(BEN, Build(2, RUN + 2));
	list.Ask(BEN, Wire(3, RUN + 1, BEN, RUN + 2, BEN));
	list.Ask(BEN, Build(4, RUN + 4));
	auto next = list.Next();
	REQUIRE(next.size() == 1);
	CHECK(next[0].target == RUN + 1);
	list.Answer(next[0].seq, Why::kBenchNotLoaded, 0, true);
	list.now += WaitingBuilds::PROBE;
	std::vector<std::uint32_t> order;
	for (int i = 0; i < 400; ++i, list.now += 250ms) {
		for (const auto& request : list.Next()) {
			order.push_back(request.op == Op::kWire ? 3 : request.target - RUN);
			if (request.op == Op::kWire) {
				CHECK(request.wireFrom == RUN + 0x101);  // named by the host's own pieces by now
				CHECK(request.wireTo == RUN + 0x102);
				CHECK(request.builder == 0);
				CHECK(request.toBuilder == 0);
				CHECK(IsValid(request));
			}
			list.Answer(request.seq, Why::kApplied, request.op == Op::kWire ? RUN + 0x300 : request.target + 0x100);
		}
	}
	CHECK((order == std::vector<std::uint32_t>{ 2, 4, 1, 3 }));
}

TEST("waiting builds: a wire whose ends became the same piece is refused, and what else waits stays as it was")
{
	constexpr std::uint32_t HOSTS = RUN + 0x70;
	for (const bool fromEnd : { true, false }) {
		List list;
		list.Ask(BEN, Build(1, RUN + 1));
		list.Ask(BEN, Build(2, RUN + 2));
		list.Ask(CAT, fromEnd ? Wire(1, RUN + 1, BEN, HOSTS, 0) : Wire(1, HOSTS, 0, RUN + 1, BEN));
		list.Ask(CAT, Wire(2, RUN + 1, BEN, RUN + 2, BEN));
		list.Ask(CAT, Edit(3, Op::kMove, HOSTS + 1, 0, 10.0f));
		const auto second = list.book.Entries()[1].request;
		const auto move = list.book.Entries()[4].request;
		list.Answer(list.Next().at(0).seq, Why::kApplied, HOSTS);
		CHECK(list.Told(BEN, 1) == Why::kApplied);
		CHECK(list.Told(CAT, 1) == Why::kNoSuchPiece);
		CHECK(!list.Told(CAT, 2));
		CHECK(!list.Told(CAT, 3));
		CHECK(list.out.shown.empty());
		REQUIRE(list.book.Entries().size() == 3);
		CHECK(list.book.Entries()[0].request == second);
		CHECK(list.book.Entries()[1].request.wireFrom == HOSTS);
		CHECK(list.book.Entries()[1].request.wireTo == RUN + 2);
		CHECK(list.book.Entries()[2].request == move);
	}
}

TEST("waiting builds: what is no request is never asked of the host's game, and what comes after it is")
{
	List list;
	list.Ask(BEN, Wire(1, RUN + 0x70, 0, RUN + 0x71, 0));
	list.Ask(BEN, Build(2, RUN + 2));
	std::vector<WaitingBuilds::Entry> kept(list.book.Entries().begin(), list.book.Entries().end());
	kept[0].request.wireTo = kept[0].request.wireFrom;
	List again;
	again.book.Restore(list.book.LastNumber(), kept, {});
	const auto next = again.Next();
	REQUIRE(next.size() == 1);
	CHECK(next[0].op == Op::kBuild);
	CHECK(again.Told(BEN, 1) == Why::kNoSuchPiece);
	CHECK(again.book.Entries().size() == 1);
}

TEST("waiting builds: a builder's own scrap takes the build and its wires out; their own move is where it is built")
{
	List list;
	list.Ask(BEN, Build(1, RUN + 1));
	list.Ask(BEN, Build(2, RUN + 2));
	list.Ask(CAT, Wire(1, RUN + 1, BEN, RUN + 2, BEN));
	list.book.Moved({ BEN, RUN + 2, WORLD }, LAMP, { 70.0f, 0.0f, 0.0f }, {}, 50.0f, list.now, list.out);
	list.book.Moved({ BEN, RUN + 1, WORLD }, POST, { 90.0f, 0.0f, 0.0f }, {}, 1.0f, list.now, list.out);   // another piece under that reference
	list.book.Moved({ BEN, RUN + 1, 0xAA }, LAMP, { 90.0f, 0.0f, 0.0f }, {}, 1.0f, list.now, list.out);    // another character's
	CHECK(list.book.Entries()[0].request.position[0] == 0.0f);
	list.out = {};
	CHECK(!list.book.Lost({ BEN, RUN + 1, 0xAA }, list.now, list.out));
	CHECK(!list.book.Lost({ CAT, RUN + 1, WORLD }, list.now, list.out));
	CHECK(list.book.Lost({ BEN, RUN + 1, WORLD }, list.now, list.out));
	CHECK(list.Told(CAT, 1) == Why::kNoSuchPiece);
	REQUIRE(list.book.Entries().size() == 1);
	const auto next = list.Next();
	REQUIRE(next.size() == 1);
	CHECK(next[0].position[0] == 70.0f);
	CHECK(IsValid(next[0]));  // a scale no request may have is brought within what one may
}

TEST("waiting builds: another friend's scrap of a waiting build: gone for everybody now, made and scrapped by the host's game later")
{
	List list;
	list.Ask(BEN, Build(1, RUN + 1));
	list.Ask(BEN, Build(2, RUN + 2));
	list.Ask(BEN, Wire(3, RUN + 1, BEN, RUN + 2, BEN));
	CHECK(list.Ask(CAT, Edit(9, Op::kScrap, RUN + 1, BEN)) == Taken::kWaits);
	CHECK(list.Told(BEN, 1) == Why::kNoSuchPiece);  // the builder's own piece goes
	CHECK(list.Told(BEN, 3) == Why::kNoSuchPiece);  // and the wire
	CHECK(list.Told(CAT, 9) == Why::kWaits);
	REQUIRE(list.out.withdrawn.size() == 1);
	REQUIRE(list.out.owed.size() == 1);
	CHECK(list.out.owed[0].gone);
	CHECK(list.Ask(CAT, Edit(10, Op::kMove, RUN + 1, BEN, 5.0f)) == Taken::kRefused);  // nothing more is done to it
	list.out = {};
	CHECK(!list.book.Lost({ BEN, RUN + 1, WORLD }, list.now, list.out));  // their game reports it gone: it is made and scrapped all the same
	std::vector<std::pair<std::uint8_t, std::uint32_t>> order;
	for (int i = 0; i < 8; ++i, list.now += 250ms) {
		for (const auto& request : list.Next()) {
			order.emplace_back(request.op, request.target);
			list.Answer(request.seq, Why::kApplied, request.op == Op::kBuild ? request.target + 0x100 : request.target);
			CHECK(!list.Told(BEN, 1));  // told once
		}
	}
	REQUIRE(order.size() == 3);
	CHECK((order[0] == std::pair<std::uint8_t, std::uint32_t>{ Op::kBuild, RUN + 1 }));
	CHECK((order[2] == std::pair<std::uint8_t, std::uint32_t>{ Op::kScrap, RUN + 0x101 }));

	// Refused in the end: the scrap is done with it.
	List refused;
	refused.Ask(BEN, Build(1, RUN + 1));
	refused.Ask(CAT, Edit(9, Op::kStore, RUN + 1, BEN));
	refused.Answer(refused.Next().at(0).seq, Why::kOverBudget);
	CHECK(refused.Told(CAT, 9) == Why::kApplied);
	CHECK(refused.book.Entries().empty());
}

TEST("waiting builds: the last move of a piece counts; a scrap of the host's piece ends what waited for it, and a refused edit is undone")
{
	List list;
	constexpr std::uint32_t HOSTS = RUN + 0x70;
	list.Ask(BEN, Edit(1, Op::kMove, HOSTS, 0, 10.0f));
	REQUIRE(list.out.shown.size() == 1);
	list.Ask(CAT, Edit(1, Op::kMove, HOSTS, 0, 20.0f));
	CHECK(list.Told(BEN, 1) == Why::kApplied);
	CHECK(list.Told(CAT, 1) == Why::kWaits);
	REQUIRE(list.book.Entries().size() == 1);
	CHECK(list.book.ShownOf(HOSTS)->position[0] == 20.0f);
	auto next = list.Next();
	REQUIRE(next.size() == 1);
	CHECK(next[0].position[0] == 20.0f);
	CHECK(next[0].playerId == CAT);
	list.Answer(next[0].seq, Why::kPieceWired);
	REQUIRE(list.out.shown.size() == 1);
	CHECK(list.out.shown[0].undone);
	CHECK(list.Told(CAT, 1) == Why::kPieceWired);

	list.Ask(BEN, Edit(2, Op::kMove, HOSTS, 0, 30.0f));
	list.Ask(BEN, Edit(3, Op::kScrap, HOSTS));
	CHECK(list.Told(BEN, 2) == Why::kNoSuchPiece);
	CHECK(list.Ask(CAT, Edit(4, Op::kStore, HOSTS)) == Taken::kRefused);  // it goes once
	REQUIRE(list.book.Entries().size() == 1);
	CHECK(list.book.ShownOf(HOSTS)->op == Op::kScrap);
}

TEST("waiting builds: a host who drops, loads or crashes is asked again under the same number, and what may have run already isn't refused or changed")
{
	List list;
	list.Ask(BEN, Build(1, RUN + 1));
	const auto first = list.Next().at(0);
	list.book.HostGone();
	const auto again = list.Next().at(0);
	CHECK(again == first);
	// Its answer was lost: asked otherwise under its number, the host's game would make it twice.
	list.book.HostGone();
	list.book.Moved({ BEN, RUN + 1, WORLD }, LAMP, { 70.0f, 0.0f, 0.0f }, {}, 1.0f, list.now, list.out);
	list.Ask(CAT, Edit(1, Op::kMove, RUN + 1, BEN, 80.0f));
	CHECK(list.Next().at(0) == first);
	list.Answer(first.seq, Why::kApplied, RUN + 0x101);
	const auto move = list.Next().at(0);
	CHECK(move.op == Op::kMove);
	CHECK(move.target == RUN + 0x101);
	CHECK(move.position[0] == 80.0f);  // the last of the two
	list.Answer(move.seq, Why::kApplied, RUN + 0x101);

	// No answer at all: asked again after a while, not before.
	list.Ask(BEN, Edit(5, Op::kScrap, RUN + 0x101));
	const auto scrap = list.Next().at(0);
	list.now += WaitingBuilds::ANSWER_WAIT - 1s;
	CHECK(list.Next().empty());
	list.now += 2s;
	CHECK(list.Next().empty());  // behind the others first
	list.now += WaitingBuilds::RETRY;
	CHECK(list.Next().at(0) == scrap);
	list.Answer(scrap.seq, Why::kNoSuchPiece);  // it ran the first time
	CHECK(list.Told(BEN, 5) == Why::kApplied);

	// One refused the first time it is asked is refused.
	list.Ask(BEN, Edit(6, Op::kScrap, RUN + 0x500));
	list.Answer(list.Next().at(0).seq, Why::kNoSuchPiece);
	CHECK(list.Told(BEN, 6) == Why::kNoSuchPiece);
}

TEST("waiting builds: what a builder does to their own piece while the host's game has it is done there afterwards")
{
	List list;
	list.Ask(BEN, Build(1, RUN + 1, 10.0f));
	const auto build = list.Next().at(0);
	CHECK(!list.book.Moved({ BEN, RUN + 1, WORLD }, LAMP, { 10.0f, 0.0f, 0.0f }, {}, 1.0f, list.now, list.out));  // where it stood
	CHECK(list.book.Moved({ BEN, RUN + 1, WORLD }, LAMP, { 50.0f, 0.0f, 0.0f }, {}, 1.0f, list.now, list.out));
	CHECK(list.book.Moved({ BEN, RUN + 1, WORLD }, LAMP, { 60.0f, 0.0f, 0.0f }, {}, 1.0f, list.now, list.out));
	CHECK(list.book.Entries().size() == 2);
	list.Answer(build.seq, Why::kApplied, RUN + 0x101);
	const auto move = list.Next().at(0);
	CHECK(IsValid(move));
	CHECK(move.op == Op::kMove);
	CHECK(move.target == RUN + 0x101);
	CHECK(move.position[0] == 60.0f);
	list.Answer(move.seq, Why::kApplied, RUN + 0x101);

	list.Ask(BEN, Build(2, RUN + 2, 10.0f));
	const auto second = list.Next().at(0);
	list.out = {};
	CHECK(list.book.Lost({ BEN, RUN + 2, WORLD }, list.now, list.out));
	CHECK(list.out.owed.empty());
	list.Answer(second.seq, Why::kApplied, RUN + 0x102);
	CHECK(list.out.owed.empty());
	const auto scrap = list.Next().at(0);
	CHECK(IsValid(scrap));
	CHECK(scrap.op == Op::kScrap);
	CHECK(scrap.target == RUN + 0x102);
}

TEST("waiting builds: a piece made before the server started again is still known by its builder's name for it")
{
	List list;
	list.book.Restore(5, {}, { { { BEN, RUN + 1, WORLD }, BENCH, LAMP, {}, {}, RUN + 0x101 } });
	CHECK(list.Ask(CAT, Edit(1, Op::kScrap, RUN + 1, BEN)) == Taken::kWaits);
	CHECK(list.book.Entries().at(0).from.player == 0);
	CHECK(list.book.Entries().at(0).from.ref == RUN + 0x101);
	CHECK(list.book.LastNumber() == 6);

	// Its builder's game, which never heard, asks for it again: answered with the piece there is, not built twice.
	List again;
	again.book.Restore(5, {}, { { { BEN, RUN + 1, WORLD }, BENCH, LAMP, { 10.0f, 0.0f, 0.0f }, {}, RUN + 0x101 } });
	CHECK(again.Ask(BEN, Build(3, RUN + 1, 10.0f)) == Taken::kWaits);
	CHECK(again.Told(BEN, 3) == Why::kApplied);
	CHECK(again.out.tells.at(0).ref == RUN + 0x101);
	CHECK(again.book.Entries().empty());
	CHECK(again.book.AllOwed().size() == 1);  // until their game says it took it over
	CHECK(again.Ask(BEN, Build(4, RUN + 1, 900.0f)) == Taken::kWaits);  // elsewhere: a new piece
	CHECK(again.Told(BEN, 4) == Why::kWaits);
	CHECK(again.book.Entries().size() == 1);
}

TEST("waiting builds: a request the host's game never answers lets the others by, and is given up once they were done ten times over")
{
	List list;
	constexpr std::uint32_t SILENT = RUN + 0x50;
	list.Ask(CAT, Edit(1, Op::kScrap, SILENT));
	list.Ask(BEN, Build(1, RUN + 1));
	int  silentAsked = 0, built = 0;
	bool told = false;
	std::uint32_t next = 1;
	for (const auto end = list.now + 20min; list.now < end; list.now += 250ms) {
		const auto requests = list.Next();
		told = told || list.Told(CAT, 1) == Why::kBenchNotLoaded;
		for (const auto& request : requests) {
			if (request.op == Op::kScrap) {
				++silentAsked;
			} else {
				++built;
				list.Answer(request.seq, Why::kApplied, request.target + 0x1000);
				++next;
				list.Ask(BEN, Build(next, RUN + 0x100 + next));  // they go on building
			}
		}
		if (built == 1) {
			CHECK(list.now - Time{ 1h } < 45s);
		}
		if (told) {
			break;
		}
	}
	CHECK(built > 10);
	CHECK(told);
	CHECK(silentAsked == WaitingBuilds::MAX_MISSES + 1);  // nothing else had been done there at the first

	// Alone there, it is asked for as long as it takes: the host's game may be loading.
	List alone;
	alone.Ask(CAT, Edit(1, Op::kScrap, SILENT));
	int asked = 0;
	for (const auto end = alone.now + 20min; alone.now < end; alone.now += 250ms) {
		asked += static_cast<int>(alone.Next().size());
	}
	CHECK(asked > 20);
	CHECK(asked < 40);
	CHECK(alone.book.Entries().size() == 1);
}

TEST("waiting builds: a waiting move is checked like any other")
{
	constexpr float TURNS = 1000.0f;
	List            list;
	list.Ask(BEN, Build(1, RUN + 1, 10.0f));
	CHECK(list.book.Moved({ BEN, RUN + 1, WORLD }, LAMP, { 20.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, TURNS }, 1.0f, list.now, list.out));
	const auto build = list.Next().at(0);
	CHECK(IsValid(build));
	CHECK(std::abs(std::sin(build.rotation[2]) - std::sin(TURNS)) < 0.001f);  // the same angle
	list.book.Moved({ BEN, RUN + 1, WORLD }, LAMP, { 30.0f, 0.0f, 0.0f }, { 0.0f, -TURNS, 0.0f }, 1.0f, list.now, list.out);
	REQUIRE(list.book.Entries().size() == 2);
	const auto& move = list.book.Entries()[1];
	CHECK(IsValid(move.request));
	CHECK(IsValid(move.original));
	CHECK(list.out.moved.empty());
}

TEST("waiting builds: an entry of the saved list that can't be read is left out, with what depended on it, and the session stands")
{
	SessionFile::Snapshot snapshot;
	snapshot.contentHash = 1;
	snapshot.nextId = 4;
	snapshot.waitingNumber = 9;
	const auto keep = [&](std::uint32_t a_player, std::uint32_t a_number, WorkshopRequest a_request, std::uint32_t a_from = 0, std::uint32_t a_to = 0) {
		a_request.playerId = a_player;
		auto asked = a_request;
		asked.seq = Protocol::WAITING_SEQ | a_number;
		snapshot.waiting.push_back({ asked, a_request, WORLD, a_from != 0 ? WORLD : 0, a_to != 0 ? WORLD : 0, a_from, a_to, 0 });
	};
	auto bad = Build(1, RUN + 1);
	bad.position[0] = 1.0e30f;
	keep(BEN, 1, bad);
	keep(BEN, 2, Build(2, RUN + 2));
	keep(BEN, 3, Wire(3, RUN + 1, BEN, RUN + 2, BEN), BEN, BEN);
	keep(BEN, 4, Edit(4, Op::kMove, RUN + 0x70, 0, 5.0f));
	snapshot.waitingOwed = { { BEN, WORLD, { RUN + 5, WaitingPiece::State::kMade, BENCH, LAMP, {}, {}, 0 } }, { BEN, WORLD, { RUN + 6, WaitingPiece::State::kMade, BENCH, LAMP, {}, {}, RUN + 0x100 } } };
	const auto back = SessionFile::Decode(SessionFile::Encode(snapshot));
	REQUIRE(back);
	CHECK(back->waitingUnread == 2);
	CHECK(back->waiting.size() == 3);
	CHECK(back->waitingOwed.size() == 1);

	// The wire's one end is gone with it; and a scrapped build without its scrap would come back.
	const auto entry = [](std::uint32_t a_number, WorkshopRequest a_request, Piece a_piece, Piece a_from, Piece a_to, bool a_gone = false) {
		WaitingBuilds::Entry out;
		out.original = a_request;
		out.request = a_request;
		out.request.seq = Protocol::WAITING_SEQ | a_number;
		out.piece = a_piece;
		out.from = a_from;
		out.to = a_to;
		out.gone = a_gone;
		return out;
	};
	const Piece one{ BEN, RUN + 1, WORLD }, two{ BEN, RUN + 2, WORLD }, three{ BEN, RUN + 3, WORLD };
	Book        book;
	CHECK(book.Restore(9, { entry(2, Build(2, RUN + 2), two, {}, {}), entry(3, Wire(3, RUN + 1, BEN, RUN + 2, BEN), {}, one, two), entry(5, Build(5, RUN + 3), three, {}, {}, true) }, {}) == 2);
	REQUIRE(book.Entries().size() == 1);
	CHECK(book.Entries()[0].piece.ref == RUN + 2);
	CHECK(book.Restore(9, { entry(5, Build(5, RUN + 3), three, {}, {}, true), entry(6, Edit(6, Op::kScrap, RUN + 3, BEN), {}, three, {}) }, {}) == 0);
	CHECK(book.Entries().size() == 2);
}

TEST("waiting builds: a request asked again after the friend's link failed is the same one, told where it stands")
{
	List list;
	const auto build = Build(1, RUN + 1);
	list.Ask(BEN, build);
	list.Ask(BEN, build);
	CHECK(list.Told(BEN, 1) == Why::kWaits);
	CHECK(list.book.Entries().size() == 1);
	list.Ask(BEN, Build(1, RUN + 9, 40.0f));  // another run of their game counts from 1 again
	CHECK(list.book.Entries().size() == 2);
	list.Answer(list.Next().at(0).seq, Why::kApplied, RUN + 0x101);
	list.Ask(BEN, build);
	CHECK(list.Told(BEN, 1) == Why::kApplied);
	CHECK(list.out.tells.at(0).ref == RUN + 0x101);
	CHECK(list.book.Entries().size() == 1);
}

TEST("waiting builds: only what touches a waiting piece goes behind the list")
{
	List list;
	constexpr std::uint32_t HOSTS = RUN + 0x70;
	list.Ask(BEN, Build(1, RUN + 1));
	list.Ask(BEN, Edit(2, Op::kMove, HOSTS, 0, 10.0f));
	CHECK(!list.book.MustWait(Op::kBuild, {}, {}));
	CHECK(!list.book.MustWait(Op::kScrap, { 0, HOSTS + 1, 0 }, {}));
	CHECK(list.book.MustWait(Op::kScrap, { 0, HOSTS, 0 }, {}));
	CHECK(list.book.MustWait(Op::kWire, { 0, HOSTS + 1, 0 }, { 0, HOSTS, 0 }));
	CHECK(list.book.MustWait(Op::kRepair, { BEN, RUN + 1, WORLD }, {}));
	CHECK(!list.book.MustWait(Op::kAssign, { 0, HOSTS, 0 }, {}));  // settlers' jobs never wait
	CHECK(!WaitingBuilds::CanWait(Op::kAssign));
	CHECK(!WaitingBuilds::CanWait(Op::kSupplyLine));
	CHECK(WaitingBuilds::CanWait(Op::kRepair));
}

TEST("waiting builds: a build refused for good stays its builder's own, and a wire to it is refused; the list has an end")
{
	List list;
	list.Ask(BEN, Build(1, RUN + 1));
	list.Ask(CAT, Wire(2, RUN + 1, BEN, RUN + 0x70, 0));
	list.Answer(list.Next().at(0).seq, Why::kOverBudget);
	CHECK(list.Told(BEN, 1) == Why::kOverBudget);
	CHECK(list.Told(CAT, 2) == Why::kNoSuchPiece);
	CHECK(list.out.owed.empty());
	CHECK(list.out.withdrawn.empty());
	CHECK(list.book.Entries().empty());

	List full;
	for (std::uint32_t i = 1; i <= WaitingBuilds::MAX_AT_BENCH; ++i) {
		REQUIRE(full.Ask(BEN, Build(i, RUN + i)) == Taken::kWaits);
	}
	CHECK(full.Ask(BEN, Build(5000, RUN + 5000)) == Taken::kFull);
	CHECK(full.Ask(BEN, Build(5000, RUN + 5000, 0.0f, LAMP, OTHER_BENCH)) == Taken::kWaits);
}

TEST("waiting builds: the session file keeps the list, what builders are owed and the last number, in a layout of its own only when needed")
{
	SessionFile::Snapshot snapshot;
	snapshot.contentHash = 1;
	snapshot.nextId = 4;
	const auto layoutOf = [](const std::vector<std::uint8_t>& a_bytes) { return static_cast<int>(a_bytes[4] | (a_bytes[5] << 8)); };
	CHECK(layoutOf(SessionFile::Encode(snapshot)) < SessionFile::WAITING_BUILDS);
	snapshot.waitingNumber = 7;
	CHECK(layoutOf(SessionFile::Encode(snapshot)) == SessionFile::WAITING_BUILDS);
	auto build = Build(3, RUN + 1, 12.0f);
	build.playerId = BEN;
	auto asked = build;
	asked.seq = Protocol::WAITING_SEQ | 6;
	asked.askedWorldspace = 0x3C;
	asked.askedAt = { 1.0f, 2.0f, 3.0f };
	auto wire = Wire(4, RUN + 1, BEN, RUN + 9, 0);
	wire.playerId = CAT;
	auto wireAsked = wire;
	wireAsked.seq = Protocol::WAITING_SEQ | 7;
	snapshot.waiting = { { asked, build, WORLD, 0, 0, 0, 0, Protocol::KeptWaiting::kMayHaveRun }, { wireAsked, wire, 0, WORLD, 0, BEN, 0, 0 } };
	snapshot.waitingOwed = { { BEN, WORLD, { RUN + 2, WaitingPiece::State::kMade, BENCH, LAMP, { 1.0f, 0.0f, 0.0f }, {}, RUN + 0x100 } }, { CAT, WORLD, { RUN + 3, WaitingPiece::State::kGone, BENCH, LAMP } } };
	const auto back = SessionFile::Decode(SessionFile::Encode(snapshot));
	REQUIRE(back);
	CHECK(back->waitingNumber == 7);
	CHECK(back->waiting == snapshot.waiting);
	CHECK(back->waitingOwed == snapshot.waitingOwed);
	// With a trade as well: both in one layout, and each alone in its own.
	Protocol::DroppedItem given;
	given.dropId = 9;
	given.nonce = 11;
	given.ownerId = BEN;
	given.receiverId = CAT;
	given.base = LAMP;
	given.count = 2;
	given.worldspace = 0x3C;
	auto both = snapshot;
	both.drops = { given };
	const auto bytes = SessionFile::Encode(both);
	CHECK(layoutOf(bytes) == SessionFile::TRADES_AND_WAITING);
	const auto together = SessionFile::Decode(bytes);
	REQUIRE(together);
	CHECK(together->drops == both.drops);
	CHECK(together->waitingNumber == 7);
	CHECK(together->waiting == both.waiting);
	CHECK(together->waitingOwed == both.waitingOwed);
	// A plain drop beside what waits doesn't need the trades' layout, and is read as one given to nobody.
	both.drops[0].receiverId = 0;
	const auto plain = SessionFile::Encode(both);
	CHECK(layoutOf(plain) == SessionFile::WAITING_BUILDS);
	const auto plainBack = SessionFile::Decode(plain);
	REQUIRE(plainBack);
	CHECK(plainBack->drops == both.drops);
	CHECK(plainBack->waiting == both.waiting);
	static_assert(SessionFile::HasTrades(SessionFile::TRADES) && !SessionFile::HasWaiting(SessionFile::TRADES));
	static_assert(!SessionFile::HasTrades(SessionFile::WAITING_BUILDS) && SessionFile::HasWaiting(SessionFile::WAITING_BUILDS));
	static_assert(SessionFile::HasTrades(SessionFile::FORMAT) && SessionFile::HasWaiting(SessionFile::FORMAT));
	// Each kept packet cut short anywhere is none.
	const auto waiting = Protocol::EncodeKeptWaiting(snapshot.waiting[0]);
	for (std::size_t length = 0; length < waiting.size(); ++length) {
		CHECK(!Protocol::DecodeKeptWaiting(std::span{ waiting }.first(length)));
	}
	const auto owed = Protocol::EncodeKeptOwed(snapshot.waitingOwed[0]);
	for (std::size_t length = 0; length < owed.size(); ++length) {
		CHECK(!Protocol::DecodeKeptOwed(std::span{ owed }.first(length)));
	}
}

// ---- three games and a real server ---------------------------------------------------------------------
namespace
{
	constexpr PeerId HOST_PEER = 1, BEN_PEER = 2, CAT_PEER = 3;
	constexpr std::uint64_t HOST_ID = 0x4242, BEN_ID = 0xB0B, CAT_ID = 0xCA7;

	// The host's game as WorkshopSync and SharedWorkshop answer: nothing at a settlement it hasn't loaded, each number once.
	struct HostGame
	{
		std::map<std::uint32_t, WorkshopItem>    pieces;  // its own, by reference
		std::set<std::pair<std::uint32_t, std::uint32_t>> wires;
		std::map<std::uint32_t, WorkshopRequest> served;  // by number
		std::map<std::uint32_t, WorkshopAnswer>  answers;
		std::vector<WorkshopRequest>             done;    // in the order done
		std::uint32_t                            nextRef = RUN + 0x1000;
		int                                      scrapped = 0;
		int                                      asked = 0;
		std::map<std::uint32_t, WorkshopRequest> numbers;         // of the server's own numbers, what each was for
		bool                                     reused = false;  // one came for something else
		bool                                     loaded = false;
		bool                                     mute = false;  // does it, and its answer is lost

		WorkshopAnswer Do(const WorkshopRequest& a_request)
		{
			WorkshopAnswer answer{ a_request.seq, a_request.playerId, a_request.op, Why::kNoSuchPiece, a_request.workshop, 0 };
			if (a_request.seq >= Protocol::WAITING_SEQ) {
				reused |= !(numbers.try_emplace(a_request.seq, a_request).first->second == a_request);
			}
			if (!loaded) {
				answer.why = Why::kBenchNotLoaded;
				return answer;
			}
			if (const auto it = served.find(a_request.seq); it != served.end() && it->second == a_request) {
				return answers.at(a_request.seq);
			}
			const auto applied = [&](std::uint32_t a_ref) {
				answer.why = Why::kApplied;
				answer.refId = a_ref;
				done.push_back(a_request);
			};
			switch (a_request.op) {
			case Op::kBuild: {
				WorkshopItem item{ .refId = nextRef++, .base = a_request.base, .workshop = a_request.workshop };
				std::ranges::copy(a_request.position, item.position);
				pieces[item.refId] = item;
				applied(item.refId);
				break;
			}
			case Op::kWire:
				if (pieces.contains(a_request.wireFrom) && pieces.contains(a_request.wireTo)) {
					wires.emplace(a_request.wireFrom, a_request.wireTo);
					applied(nextRef++);
				}
				break;
			case Op::kMove:
				if (pieces.contains(a_request.target)) {
					std::ranges::copy(a_request.position, pieces[a_request.target].position);
					applied(a_request.target);
				}
				break;
			default:
				if (pieces.erase(a_request.target) != 0) {
					++scrapped;
					applied(a_request.target);
				}
				break;
			}
			if (answer.why == Why::kApplied) {
				served[a_request.seq] = a_request;
				answers[a_request.seq] = answer;
			}
			return answer;
		}
	};

	struct Friend
	{
		PeerId                                peer = 0;
		std::uint32_t                         id = 0;
		std::map<std::uint32_t, WorkshopAnswer> answers;  // the last to each number
		std::vector<Why>                      whys;
		std::map<std::uint32_t, WaitingPiece> word;     // kWaitingPieces, by reference
		std::map<std::pair<std::uint32_t, std::uint32_t>, WorkshopItem> seen;  // others' pieces standing here
	};

	struct Game
	{
		TempSessionFile          file;
		std::optional<Fixture>   f;
		HostGame                 host;
		std::uint32_t            hostId = 0;
		bool                     hostIn = false;
		Friend                   ben{ .peer = BEN_PEER };
		Friend                   cat{ .peer = CAT_PEER };

		Game() { Start(); }

		void Start()
		{
			Server::Options options;
			options.hostIdentity = HOST_ID;
			options.sessionFile = file.path.string();
			f.emplace(options);
			f->fake->SetLocal(HOST_PEER);
		}

		void HostJoins()
		{
			hostId = JoinAs(*f, HOST_PEER, "Host", HOST_ID);
			Record(HOST_PEER, 0x1);
			hostIn = true;
			Settle();
		}

		void Record(PeerId a_peer, std::uint64_t a_world) { f->fake->Deliver(a_peer, Protocol::Encode(Protocol::DropRecord{ .character = a_world })); }

		void Joins(Friend& a_friend, std::uint64_t a_world = WORLD)
		{
			a_friend.answers.clear();
			a_friend.whys.clear();
			a_friend.word.clear();
			a_friend.seen.clear();
			a_friend.id = JoinAs(*f, a_friend.peer, a_friend.peer == BEN_PEER ? "Ben" : "Cat", a_friend.peer == BEN_PEER ? BEN_ID : CAT_ID);
			Read(a_friend);
			Record(a_friend.peer, a_world);
			Read(a_friend);
		}

		void Leaves(Friend& a_friend)
		{
			f->fake->Drop(a_friend.peer);
			Sync(*f, a_friend.peer == BEN_PEER ? CAT_PEER : BEN_PEER);
		}

		void Read(Friend& a_friend)
		{
			for (const auto& packet : Received(*f, a_friend.peer)) {
				const auto type = Protocol::PeekType(packet);
				if (type == MT::kWorkshopAnswer) {
					const auto answer = Protocol::DecodeWorkshopAnswer(packet);
					REQUIRE(answer);
					a_friend.answers[answer->seq] = *answer;
					a_friend.whys.push_back(answer->why);
				} else if (type == MT::kWaitingPieces) {
					const auto word = Protocol::DecodeWaitingPieces(packet);
					REQUIRE(word);
					for (const auto& piece : word->pieces) {
						a_friend.word[piece.refId] = piece;
					}
				} else if (type == MT::kWorkshopItem || type == MT::kWorkshopItems) {
					std::vector<WorkshopItem> items;
					if (type == MT::kWorkshopItem) {
						items.push_back(Protocol::DecodeWorkshopItem(packet).value());
					} else {
						items = Protocol::DecodeWorkshopItems(packet).value();
					}
					for (const auto& item : items) {
						if (item.op == Protocol::WorkshopOp::kPlaced) {
							a_friend.seen[{ item.playerId, item.refId }] = item;
						} else {
							a_friend.seen.erase({ item.playerId, item.refId });
						}
					}
				}
			}
		}

		// Both games of friends read, the host's game does what it is asked, until nothing new is asked.
		void Settle()
		{
			for (int round = 0; round < 50; ++round) {
				bool any = false;
				if (hostIn) {
					for (const auto& request : Decoded(Received(*f, HOST_PEER), MT::kWorkshopRequest, Protocol::DecodeWorkshopRequest)) {
						any = true;
						++host.asked;
						const auto before = host.pieces;
						const auto answer = host.Do(request);
						Report(before);
						if (!host.mute) {
							f->fake->Deliver(HOST_PEER, Protocol::Encode(answer, MT::kReportWorkshopAnswer));
						}
					}
				}
				if (!any) {
					break;
				}
			}
			for (auto* const a_friend : { &ben, &cat }) {
				if (a_friend->id != 0) {
					Read(*a_friend);
				}
			}
		}

		// The host's game reports what changed of its own.
		void Report(const std::map<std::uint32_t, WorkshopItem>& a_before)
		{
			for (const auto& [ref, item] : host.pieces) {
				if (const auto was = a_before.find(ref); was == a_before.end() || !(was->second == item)) {
					f->fake->Deliver(HOST_PEER, Protocol::Encode(item, MT::kReportWorkshopItem));
				}
			}
			for (auto [ref, item] : a_before) {
				if (!host.pieces.contains(ref)) {
					item.op = Protocol::WorkshopOp::kScrapped;
					f->fake->Deliver(HOST_PEER, Protocol::Encode(item, MT::kReportWorkshopItem));
				}
			}
		}

		void Passes(std::chrono::milliseconds a_for)
		{
			for (auto left = a_for; left > 0ms; left -= 1s) {
				f->Advance(1s);
				std::this_thread::sleep_for(60ms);  // a tick of the server's
				Settle();
			}
		}

		void Asks(Friend& a_friend, const WorkshopRequest& a_request)
		{
			REQUIRE(IsValid(a_request));
			f->fake->Deliver(a_friend.peer, Protocol::Encode(a_request, MT::kReportWorkshopRequest));
			Sync(*f, a_friend.peer);
			Settle();
		}

		// A friend's own piece as their game reports it.
		void Reports(Friend& a_friend, std::uint32_t a_ref, float a_x, std::uint8_t a_op = Protocol::WorkshopOp::kPlaced, std::uint32_t a_base = LAMP)
		{
			f->fake->Deliver(a_friend.peer, Protocol::Encode(WorkshopItem{ .refId = a_ref, .op = a_op, .base = a_base, .workshop = BENCH, .position = { a_x, 0.0f, 0.0f } }, MT::kReportWorkshopItem));
			Sync(*f, a_friend.peer);
			Settle();
		}

		// A build of theirs that is told to wait: their game keeps the piece as its own and reports it.
		void Builds(Friend& a_friend, std::uint32_t a_seq, std::uint32_t a_ref, float a_x)
		{
			Asks(a_friend, Build(a_seq, a_ref, a_x));
			CHECK(a_friend.answers.at(a_seq).why == Why::kWaits);
			Reports(a_friend, a_ref, a_x);
		}
	};
}

TEST("waiting builds: three games: what a friend builds while the host is away stands at the host's when they come back, once each, in order, wired")
{
	Game g;
	g.HostJoins();
	g.host.pieces[RUN + 0x70] = { .refId = RUN + 0x70, .base = POST, .workshop = BENCH };
	g.host.pieces[RUN + 0x71] = { .refId = RUN + 0x71, .base = POST, .workshop = BENCH };
	g.Report({});
	g.Joins(g.ben);
	g.Builds(g.ben, 1, RUN + 1, 10.0f);
	g.Builds(g.ben, 2, RUN + 2, 20.0f);
	g.Asks(g.ben, Wire(3, RUN + 1, g.ben.id, RUN + 2, g.ben.id));
	g.Asks(g.ben, Edit(4, Op::kMove, RUN + 0x70, 0, 99.0f));
	g.Asks(g.ben, Edit(5, Op::kScrap, RUN + 0x71));
	for (std::uint32_t seq = 1; seq <= 5; ++seq) {
		CHECK(g.ben.answers.at(seq).why == Why::kWaits);
	}
	CHECK(g.host.done.empty());
	// Shown to the asker at once, and to one who joins later; the host's own game hears nothing of it yet.
	g.Joins(g.cat);
	for (auto* const who : { &g.ben, &g.cat }) {
		CHECK(who->seen.at({ g.hostId, RUN + 0x70 }).position[0] == 99.0f);
		CHECK(!who->seen.contains({ g.hostId, RUN + 0x71 }));
	}
	CHECK(g.cat.seen.contains({ g.ben.id, RUN + 1 }));
	CHECK(g.host.pieces.at(RUN + 0x70).position[0] == 0.0f);

	g.host.loaded = true;
	g.Passes(20s);
	REQUIRE(g.host.done.size() == 5);
	// The wire behind both of its ends. A request tried before the place was loaded waits a while for its next turn and lets later ones
	// go first, and how many were tried by then goes by how long the lines above took.
	const auto& done = g.host.done;
	const auto  wire = std::ranges::find(done, Op::kWire, &WorkshopRequest::op);
	REQUIRE(wire != done.end());
	CHECK(std::count_if(done.begin(), wire, [](const WorkshopRequest& a_request) { return a_request.op == Op::kBuild && a_request.base == LAMP; }) == 2);
	CHECK(g.host.pieces.size() == 3);
	CHECK(g.host.wires.size() == 1);
	CHECK(g.host.pieces.at(RUN + 0x70).position[0] == 99.0f);
	for (std::uint32_t seq = 1; seq <= 5; ++seq) {
		CHECK(g.ben.answers.at(seq).why == Why::kApplied);
	}
	// The third game sees each piece once: the host's.
	std::map<float, int> at;
	for (const auto& [key, item] : g.cat.seen) {
		CHECK(key.first == g.hostId);
		++at[item.position[0]];
	}
	CHECK((at == std::map<float, int>{ { 10.0f, 1 }, { 20.0f, 1 }, { 99.0f, 1 } }));
	g.Passes(20s);
	CHECK(g.host.done.size() == 5);  // never again
}

TEST("waiting builds: three games: the builder is gone when it is made: told as they are back, until their game says it took it over")
{
	Game g;
	g.HostJoins();
	g.Joins(g.cat);
	g.Joins(g.ben);
	g.Builds(g.ben, 1, RUN + 1, 10.0f);
	g.Builds(g.ben, 2, RUN + 2, 20.0f);
	g.Leaves(g.ben);
	g.ben.id = 0;
	// Back while it waits, in another run of their game: told it waits, so that it isn't put away.
	g.Joins(g.ben);
	REQUIRE(g.ben.word.size() == 2);
	CHECK(g.ben.word.at(RUN + 1).state == WaitingPiece::State::kWaits);
	CHECK(g.ben.word.at(RUN + 1).position[0] == 10.0f);
	CHECK(g.ben.word.at(RUN + 1).base == LAMP);
	const auto benId = g.ben.id;
	g.Leaves(g.ben);
	g.ben.id = 0;

	g.host.loaded = true;
	g.Passes(15s);
	REQUIRE(g.host.pieces.size() == 2);
	CHECK(g.cat.seen.size() == 2);  // the host's, theirs withdrawn
	CHECK(!g.cat.seen.contains({ benId, RUN + 1 }));

	// Their second character's world has nothing of it, though its own pieces may have the same references.
	g.Joins(g.ben, 0x2D);
	CHECK(g.ben.word.empty());
	g.Reports(g.ben, RUN + 1, 500.0f);
	CHECK(g.cat.seen.size() == 3);
	g.Leaves(g.ben);
	g.ben.id = 0;

	g.Joins(g.ben);
	REQUIRE(g.ben.word.size() == 2);
	CHECK(g.ben.word.at(RUN + 1).state == WaitingPiece::State::kMade);
	CHECK(g.host.pieces.contains(g.ben.word.at(RUN + 1).made));
	g.Reports(g.ben, RUN + 1, 10.0f);  // reported before their game heard: not theirs any more
	CHECK(g.cat.seen.size() == 3);
	g.Reports(g.ben, RUN + 1, 10.0f, Protocol::WorkshopOp::kScrapped);  // taken over
	g.Leaves(g.ben);
	g.ben.id = 0;
	g.Joins(g.ben);
	CHECK(g.ben.word.size() == 1);
	CHECK(g.ben.word.contains(RUN + 2));
}

TEST("waiting builds: three games: the server starts again with the list, and the host's game does each thing once although its answer was lost")
{
	Game g;
	g.HostJoins();
	g.Joins(g.ben);
	g.Builds(g.ben, 1, RUN + 1, 10.0f);
	g.Builds(g.ben, 2, RUN + 2, 20.0f);
	g.Asks(g.ben, Wire(3, RUN + 1, g.ben.id, RUN + 2, g.ben.id));
	g.host.loaded = true;
	g.host.mute = true;
	g.Passes(7s);
	REQUIRE(g.host.done.size() == 1);  // made, and nobody heard

	g.f->server.Stop();
	g.f.reset();
	g.host.mute = false;
	g.hostIn = false;
	g.ben.id = 0;
	g.Start();
	g.HostJoins();
	g.Passes(20s);
	CHECK(g.host.pieces.size() == 2);
	CHECK(g.host.wires.size() == 1);
	CHECK(g.host.done.size() == 3);
	g.Joins(g.ben);
	CHECK(g.ben.word.size() == 2);
	// The numbers go on: one used twice would be answered with the first one's piece.
	g.host.loaded = false;
	g.Builds(g.ben, 1, RUN + 11, 110.0f);
	g.host.loaded = true;
	g.Passes(15s);
	CHECK(g.host.pieces.size() == 3);
	CHECK(g.host.done.size() == 4);
	CHECK(!g.host.reused);
}

TEST("waiting builds: three games: a friend back after the server started again is told what was made and what waits")
{
	Game g;
	g.HostJoins();
	g.Joins(g.ben);
	g.Joins(g.cat);
	g.Builds(g.ben, 1, RUN + 1, 10.0f);
	g.Leaves(g.ben);
	g.ben.id = 0;
	g.host.loaded = true;
	g.Passes(15s);
	REQUIRE(g.host.pieces.size() == 1);
	g.Joins(g.ben);
	g.host.loaded = false;
	g.Builds(g.ben, 2, RUN + 2, 20.0f);
	g.f->server.Stop();
	g.f.reset();
	g.hostIn = false;
	g.cat.id = 0;
	g.Start();
	CHECK(!g.f->Join(BEN_PEER, Fixture::MakeHello("Ben", BEN_ID)));  // not before the host: whose pieces those are is known by then
	g.f->fake->Drop(BEN_PEER);
	g.HostJoins();
	g.Joins(g.ben);
	REQUIRE(g.ben.word.size() == 2);
	CHECK(g.ben.word.at(RUN + 1).state == WaitingPiece::State::kMade);
	CHECK(g.ben.word.at(RUN + 1).made == g.host.pieces.begin()->first);
	CHECK(g.ben.word.at(RUN + 2).state == WaitingPiece::State::kWaits);
}

TEST("waiting builds: three games: a scrap of a piece made meanwhile, asked twice, still waits")
{
	Game g;
	g.HostJoins();
	g.Joins(g.ben);
	g.Joins(g.cat);
	g.Builds(g.ben, 1, RUN + 1, 10.0f);
	g.host.loaded = true;
	g.Passes(15s);
	REQUIRE(g.host.pieces.size() == 1);
	g.host.loaded = false;
	const auto scrap = Edit(1, Op::kScrap, RUN + 1, g.ben.id);  // by the name their game still has for it
	for (int i = 0; i < 2; ++i) {
		g.Asks(g.cat, scrap);
		CHECK(g.cat.answers.at(1).why == Why::kWaits);
	}
	CHECK(std::ranges::count(g.cat.whys, Why::kNoSuchPiece) == 0);
	g.host.loaded = true;
	g.Passes(15s);
	CHECK(g.host.pieces.empty());
	CHECK(g.host.scrapped == 1);
	g.Asks(g.cat, scrap);  // the answer lost: told again
	CHECK(g.cat.answers.at(1).why == Why::kApplied);
}

TEST("waiting builds: three games: the host drops in the middle, and a friend beside a host who is back doesn't feel the list")
{
	Game g;
	g.HostJoins();
	g.Joins(g.ben);
	g.Joins(g.cat);
	for (std::uint32_t i = 1; i <= 6; ++i) {
		g.Builds(g.ben, i, RUN + i, 10.0f * static_cast<float>(i));
	}
	g.host.loaded = true;
	for (int i = 0; i < 100 && g.host.done.size() < 2; ++i) {
		g.Passes(1s);
	}
	// It drops with a request it never got to: asked again as it is back, not once the wait for an answer is over.
	const auto unread = g.host.done.size();
	bool       inFlight = false;
	for (int i = 0; i < 100 && !inFlight; ++i) {
		g.f->Advance(1s);
		std::this_thread::sleep_for(60ms);
		inFlight = Count(Received(*g.f, HOST_PEER), MT::kWorkshopRequest) != 0;
	}
	REQUIRE(inFlight);
	g.f->fake->Drop(HOST_PEER);
	g.hostIn = false;
	Sync(*g.f, BEN_PEER);
	g.Passes(1s);
	g.HostJoins();
	g.Passes(3s);
	CHECK(g.host.done.size() > unread);
	// A build of a friend's passes what waits.
	const auto before = g.host.done.size();
	g.Asks(g.cat, Build(1, RUN + 0x30, 700.0f, POST));
	CHECK(g.cat.answers.at(1).why == Why::kApplied);
	CHECK(g.host.done.size() <= before + 2);
	g.Passes(20s);
	CHECK(g.host.pieces.size() == 7);
	CHECK(g.host.done.size() == 7);
	std::set<float> at;
	for (const auto& [ref, item] : g.host.pieces) {
		at.insert(item.position[0]);
	}
	CHECK((at == std::set<float>{ 10.0f, 20.0f, 30.0f, 40.0f, 50.0f, 60.0f, 700.0f }));
}

TEST("waiting builds: three games: another friend tidies up a waiting piece, the builder takes one back, and moves count where they end")
{
	Game g;
	g.HostJoins();
	g.Joins(g.ben);
	g.Joins(g.cat);
	for (std::uint32_t i = 1; i <= 4; ++i) {
		g.Builds(g.ben, i, RUN + i, 10.0f * static_cast<float>(i));
	}
	g.Asks(g.cat, Edit(1, Op::kScrap, RUN + 1, g.ben.id));
	CHECK(g.cat.answers.at(1).why == Why::kWaits);
	CHECK(g.ben.answers.at(1).why == Why::kNoSuchPiece);
	CHECK(!g.cat.seen.contains({ g.ben.id, RUN + 1 }));
	g.Reports(g.ben, RUN + 1, 10.0f, Protocol::WorkshopOp::kScrapped);  // their game took it away
	g.Reports(g.ben, RUN + 2, 20.0f, Protocol::WorkshopOp::kScrapped);  // their own scrap: refunded there
	g.Reports(g.ben, RUN + 3, 333.0f);                                  // their own move
	g.Asks(g.cat, Edit(2, Op::kMove, RUN + 4, g.ben.id, 444.0f));       // another friend's
	CHECK(g.cat.answers.at(2).why == Why::kApplied);
	CHECK(g.cat.seen.at({ g.ben.id, RUN + 4 }).position[0] == 444.0f);
	CHECK(g.ben.word.at(RUN + 4).position[0] == 444.0f);
	g.host.loaded = true;
	g.Passes(20s);
	CHECK(g.host.scrapped == 1);  // the first one, made and scrapped there: its worth is the host's workbench's
	REQUIRE(g.host.pieces.size() == 2);
	std::set<float> at;
	for (const auto& [ref, item] : g.host.pieces) {
		at.insert(item.position[0]);
	}
	CHECK((at == std::set<float>{ 333.0f, 444.0f }));
	CHECK(g.cat.answers.at(1).why == Why::kApplied);
}

TEST("waiting builds: a friend can't use the server's numbers, say where they stood, or wait at all without the right or with edits off")
{
	{
		Game g;
		g.HostJoins();
		g.Joins(g.ben);
		auto forged = Build(Protocol::WAITING_SEQ | 1, RUN + 1);
		const auto asked = g.host.asked;
		g.Asks(g.ben, forged);
		CHECK(g.host.asked == asked);
		CHECK(g.ben.answers.empty());
		auto lies = Build(1, RUN + 1);
		lies.askedWorldspace = 0x3C;
		lies.askedAt = { 9.0f, 9.0f, 9.0f };
		Clear(*g.f, { HOST_PEER });
		g.f->fake->Deliver(BEN_PEER, Protocol::Encode(lies, MT::kReportWorkshopRequest));
		Sync(*g.f, BEN_PEER);
		const auto sent = Decoded(Received(*g.f, HOST_PEER), MT::kWorkshopRequest, Protocol::DecodeWorkshopRequest);
		REQUIRE(sent.size() == 1);
		CHECK(sent[0].askedWorldspace == 0);
		CHECK(sent[0].askedAt[0] == 0.0f);
		// A piece nobody has waiting.
		g.Asks(g.ben, Edit(2, Op::kScrap, RUN + 0x44, 77));
		CHECK(g.ben.answers.at(2).why == Why::kNoSuchPiece);
		// Only the host's game says what became of one.
		g.f->fake->Deliver(BEN_PEER, Protocol::Encode(WorkshopAnswer{ Protocol::WAITING_SEQ | 1, g.ben.id, Op::kBuild, Why::kApplied, BENCH, RUN + 5 }, MT::kReportWorkshopAnswer));
		Sync(*g.f, BEN_PEER);
	}
	Server::Options options;
	options.hostIdentity = HOST_ID;
	options.rules.sharedWorkshopEdit = false;
	Fixture f{ options };
	f.fake->SetLocal(HOST_PEER);
	JoinAs(f, HOST_PEER, "Host", HOST_ID);
	const auto ben = JoinAs(f, BEN_PEER, "Ben", BEN_ID);
	Clear(f, { HOST_PEER, BEN_PEER });
	f.fake->Deliver(BEN_PEER, Protocol::Encode(Edit(1, Op::kScrap, RUN + 0x70), MT::kReportWorkshopRequest));
	Sync(f, BEN_PEER);
	f.fake->Deliver(HOST_PEER, Protocol::Encode(WorkshopAnswer{ 1, ben, Op::kScrap, Why::kBenchNotLoaded, BENCH, 0 }, MT::kReportWorkshopAnswer));
	Sync(f, HOST_PEER);
	const auto answers = Decoded(Received(f, BEN_PEER), MT::kWorkshopAnswer, Protocol::DecodeWorkshopAnswer);
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kBenchNotLoaded);
}
