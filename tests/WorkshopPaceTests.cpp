// The pace and totals of a friend's shared workshop requests (common/WorkshopPace.h): a hand's pace for each kind of request,
// and a friend's totals at a settlement and over the server's run.

#include "Test.h"

#include "WorkshopPace.h"

using namespace std::chrono_literals;
using WorkshopPace::Book;
using WorkshopPace::Over;
namespace Op = Protocol::WorkshopRequestOp;

namespace
{
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t OTHER_BENCH = 0x0001F0A2;
	const auto              T0 = WorkshopPace::Clock::time_point{} + 1h;
}

TEST("workshop pace: a burst of builds at once, then a hand's pace; each kind of request has its own, each friend theirs")
{
	Book       book;
	const auto build = WorkshopPace::PaceOf(WorkshopPace::Kind::kBuild);
	for (std::uint32_t i = 0; i < build.burst; ++i) {
		CHECK(book.Take(0x11, i % 2 == 0 ? Op::kBuild : Op::kWire, BENCH, T0) == Over::kNone);
	}
	CHECK(book.Take(0x11, Op::kBuild, BENCH, T0) == Over::kPace);
	// A scrap, a move and a settler's job are paced on their own; another friend has their own pace.
	CHECK(book.Take(0x11, Op::kScrap, BENCH, T0) == Over::kNone);
	CHECK(book.Take(0x11, Op::kMove, BENCH, T0) == Over::kNone);
	CHECK(book.Take(0x11, Op::kAssign, BENCH, T0) == Over::kNone);
	CHECK(book.Take(0x22, Op::kBuild, BENCH, T0) == Over::kNone);
	// One more each `every`.
	CHECK(book.Take(0x11, Op::kBuild, BENCH, T0 + build.every) == Over::kNone);
	CHECK(book.Take(0x11, Op::kBuild, BENCH, T0 + build.every) == Over::kPace);
	// A refused one costs nothing: a pause gives the burst back.
	CHECK(book.Take(0x11, Op::kBuild, BENCH, T0 + build.every * (build.burst + 1)) == Over::kNone);

	// Building at a steady four a second for ten minutes (a hand's fastest, for much longer than a hand keeps it): never refused.
	Book steady;
	for (int i = 0; i < 4 * 600; ++i) {
		CHECK(steady.Take(0x11, Op::kBuild, BENCH, T0 + i * 250ms) == Over::kNone);
	}
	// Scraps one a second through the confirmation, for ten minutes: never refused; a flood of them is.
	for (int i = 0; i < 600; ++i) {
		CHECK(steady.Take(0x11, Op::kScrap, BENCH, T0 + i * 1s) == Over::kNone);
	}
	std::size_t refused = 0;
	for (int i = 0; i < 1000; ++i) {
		refused += steady.Take(0x33, Op::kScrap, BENCH, T0) != Over::kNone;
	}
	CHECK(refused == 1000 - WorkshopPace::PaceOf(WorkshopPace::Kind::kEdit).burst);
}

TEST("workshop pace: a friend's builds and edits have a total at each settlement and over the run; moves and settlers' jobs don't")
{
	Book book;
	auto now = T0;
	const auto take = [&](std::uint64_t a_who, std::uint8_t a_op, std::uint32_t a_bench) {
		now += 1s;  // well within the pace
		return book.Take(a_who, a_op, a_bench, now);
	};
	for (std::uint32_t i = 0; i < WorkshopPace::MAX_BUILDS_AT; ++i) {
		REQUIRE(take(0x11, Op::kBuild, BENCH) == Over::kNone);
	}
	CHECK(take(0x11, Op::kBuild, BENCH) == Over::kSettlement);
	CHECK(take(0x11, Op::kWire, BENCH) == Over::kSettlement);  // a wire is a new piece too
	CHECK(take(0x11, Op::kBuild, OTHER_BENCH) == Over::kNone);  // another settlement has its own
	CHECK(take(0x11, Op::kScrap, BENCH) == Over::kNone);        // edits are counted apart
	CHECK(take(0x11, Op::kMove, BENCH) == Over::kNone);
	CHECK(take(0x22, Op::kBuild, BENCH) == Over::kNone);        // another friend has their own

	for (std::uint32_t i = 1; i < WorkshopPace::MAX_EDITS_AT; ++i) {
		REQUIRE(take(0x11, i % 2 == 0 ? Op::kScrap : Op::kStore, BENCH) == Over::kNone);
	}
	CHECK(take(0x11, Op::kStore, BENCH) == Over::kSettlement);

	// The run's total, over settlements.
	Book run;
	std::uint32_t bench = 0x00100000;
	std::uint32_t taken = 0;
	for (; taken < WorkshopPace::MAX_BUILDS; ++taken) {
		if (taken % 1000 == 0) {
			++bench;
		}
		now += 1s;
		REQUIRE(run.Take(0x11, Op::kBuild, bench, now) == Over::kNone);
	}
	now += 1s;
	CHECK(run.Take(0x11, Op::kBuild, bench + 1, now) == Over::kRun);
	run.Clear();
	CHECK(run.Askers() == 0);
	CHECK(run.Take(0x11, Op::kBuild, bench + 1, now) == Over::kNone);
}

TEST("workshop pace: the friends kept count of are bounded, those quiet longest forgotten first")
{
	Book book;
	for (std::uint64_t who = 0; who < WorkshopPace::MAX_ASKERS + 10; ++who) {
		CHECK(book.Take(0x1000 + who, Op::kBuild, BENCH, T0 + std::chrono::seconds{ static_cast<int>(who) }) == Over::kNone);
	}
	CHECK(book.Askers() == WorkshopPace::MAX_ASKERS);
}
