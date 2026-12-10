// The pace and totals of a friend's shared workshop requests (common/WorkshopPace.h): a hand's pace for each kind of request,
// and a friend's totals at a settlement and over the server's run.

#include "Test.h"

#include "WorkshopPace.h"

using namespace std::chrono_literals;
using WorkshopPace::Book;
using WorkshopPace::Over;
using Clock = WorkshopPace::Clock;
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

TEST("workshop pace: a friend's builds and edits have a total at each settlement and in all; moves and settlers' jobs don't")
{
	Book book;
	auto now = T0;
	const auto take = [&](std::uint64_t a_who, std::uint8_t a_op, std::uint32_t a_bench, Clock::duration a_step) {
		now += a_step;  // at the kind's own pace
		return book.Take(a_who, a_op, a_bench, now);
	};
	const auto buildStep = WorkshopPace::PaceOf(WorkshopPace::Kind::kBuild).every;
	const auto editStep = WorkshopPace::PaceOf(WorkshopPace::Kind::kEdit).every;
	// Building at a hand's fastest, the settlement's total is reached a little past MAX_BUILDS_AT (it comes back meanwhile).
	std::uint32_t built = 0;
	Over          over = Over::kNone;
	while ((over = take(0x11, Op::kBuild, BENCH, buildStep)) == Over::kNone && built < 2 * WorkshopPace::MAX_BUILDS_AT) {
		++built;
	}
	CHECK(over == Over::kSettlement);
	CHECK(built >= WorkshopPace::MAX_BUILDS_AT);
	CHECK(built < WorkshopPace::MAX_BUILDS_AT + WorkshopPace::MAX_BUILDS_AT / 10);
	CHECK(take(0x11, Op::kWire, BENCH, buildStep) == Over::kSettlement);  // a wire is a new piece too
	CHECK(take(0x11, Op::kBuild, OTHER_BENCH, buildStep) == Over::kNone);  // another settlement has its own
	CHECK(take(0x11, Op::kScrap, BENCH, editStep) == Over::kNone);         // edits are counted apart
	CHECK(take(0x11, Op::kMove, BENCH, editStep) == Over::kNone);
	CHECK(take(0x22, Op::kBuild, BENCH, buildStep) == Over::kNone);        // another friend has their own
	// The total comes back: a while later a few more, after TOTAL_REFILL all of it.
	CHECK(take(0x11, Op::kBuild, BENCH, WorkshopPace::RefillEach(WorkshopPace::MAX_BUILDS_AT) * 3) == Over::kNone);
	now += WorkshopPace::TOTAL_REFILL;
	for (std::uint32_t i = 0; i < WorkshopPace::MAX_BUILDS_AT / 2; ++i) {
		REQUIRE(take(0x11, Op::kBuild, BENCH, buildStep) == Over::kNone);
	}

	std::uint32_t edited = 0;
	while ((over = take(0x11, edited % 2 == 0 ? Op::kScrap : Op::kStore, OTHER_BENCH, editStep)) == Over::kNone && edited < 2 * WorkshopPace::MAX_EDITS_AT) {
		++edited;
	}
	CHECK(over == Over::kSettlement);
	CHECK(edited >= WorkshopPace::MAX_EDITS_AT);
	CHECK(edited < WorkshopPace::MAX_EDITS_AT + WorkshopPace::MAX_EDITS_AT / 10);

	// The total over all settlements.
	Book          run;
	std::uint32_t bench = 0x00100000;
	std::uint32_t taken = 0;
	for (; taken < 2 * WorkshopPace::MAX_BUILDS; ++taken) {
		if (taken % 1000 == 0) {
			++bench;
		}
		now += buildStep;
		if ((over = run.Take(0x11, Op::kBuild, bench, now)) != Over::kNone) {
			break;
		}
	}
	CHECK(over == Over::kRun);
	CHECK(taken >= WorkshopPace::MAX_BUILDS);
	CHECK(std::int64_t{ taken } <= std::int64_t{ WorkshopPace::MAX_BUILDS } + (buildStep * taken) / WorkshopPace::RefillEach(WorkshopPace::MAX_BUILDS) + 1);  // and what came back meanwhile
	now += WorkshopPace::TOTAL_REFILL;
	CHECK(run.Take(0x11, Op::kBuild, bench + 1, now) == Over::kNone);
	run.Clear();
	CHECK(run.Askers() == 0);
	CHECK(run.Take(0x11, Op::kBuild, bench + 1, now) == Over::kNone);
}

// A dedicated server runs for days: a friend who builds a lot every evening is never stopped for good, though they build far
// more than one total over all of it.
TEST("workshop pace: a server that runs for days never stops an honest builder; the totals come back")
{
	Book          book;
	auto          now = T0;
	const auto    step = 2s;  // a busy builder
	std::uint32_t refused = 0, built = 0;
	for (int day = 0; day < 5; ++day) {
		for (int evening = 0; evening < 2; ++evening) {
			for (int i = 0; i < 3000; ++i) {  // a big build at one settlement and a few more elsewhere
				now += step;
				refused += book.Take(0x11, i % 4 == 0 ? Op::kWire : Op::kBuild, i < 2500 ? BENCH : OTHER_BENCH + static_cast<std::uint32_t>(day), now) != Over::kNone;
				if (i % 3 == 0) {
					refused += book.Take(0x11, Op::kScrap, BENCH, now) != Over::kNone;  // clearing junk as they go
				}
				++built;
			}
			now += WorkshopPace::TOTAL_REFILL;  // the night between
		}
	}
	CHECK(built > WorkshopPace::MAX_BUILDS);
	CHECK(refused == 0);
}

TEST("workshop pace: the friends kept count of are bounded, those quiet longest forgotten first")
{
	Book book;
	for (std::uint64_t who = 0; who < WorkshopPace::MAX_ASKERS + 10; ++who) {
		CHECK(book.Take(0x1000 + who, Op::kBuild, BENCH, T0 + std::chrono::seconds{ static_cast<int>(who) }) == Over::kNone);
	}
	CHECK(book.Askers() == WorkshopPace::MAX_ASKERS);
}
