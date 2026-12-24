// Shared kill XP on the server (common/XpBook.h): a player's kill XP reports go to the others only as far as kills the
// session took from them cover them, at a fight's pace.

#include "Test.h"

#include "XpBook.h"

#include <limits>

using namespace std::chrono_literals;
using XpBook::Account;

namespace
{
	const auto T0 = XpBook::Clock::time_point{} + 1h;
}

TEST("xp book: a report with no kill of the reporter's passes nothing on, and its wait runs out")
{
	Account account;
	CHECK(account.Report(200.0f, T0) == 0.0f);
	CHECK(account.Pending() == 200.0f);
	CHECK(account.Kill(T0 + XpBook::PENDING_LIFE + 1s) == 0.0f);  // too late for it
	CHECK(account.Dropped() == 200.0f);
	CHECK(account.Pending() == 0.0f);
}

TEST("xp book: a kill's XP goes once its kill is taken, whichever came first")
{
	Account account;
	CHECK(account.Kill(T0) == 0.0f);
	CHECK(account.Report(80.0f, T0 + 3s) == 80.0f);

	Account later;
	CHECK(later.Report(80.0f, T0) == 0.0f);
	CHECK(later.Kill(T0 + 2s) == 80.0f);
	CHECK(later.Pending() == 0.0f);
	CHECK(later.Dropped() == 0.0f);
}

TEST("xp book: one kill covers at most one kill's XP; a blast's kills cover the blast's XP together")
{
	Account account;
	CHECK(account.Kill(T0) == 0.0f);
	CHECK(account.Report(XpBook::KILL_CREDIT + 800.0f, T0 + 3s) == XpBook::KILL_CREDIT);
	CHECK(account.Credit() == 0.0f);

	// A grenade's three kills, reported as one, the deaths a moment after it.
	Account blast;
	CHECK(blast.Report(900.0f, T0) == 0.0f);
	float passed = 0.0f;
	for (int i = 0; i < 3; ++i) {
		passed += blast.Kill(T0 + 1s);
	}
	CHECK(passed == 900.0f);
	CHECK(blast.Dropped() == 0.0f);
}

TEST("xp book: a kill's credit is gone once it is old")
{
	Account account;
	CHECK(account.Kill(T0) == 0.0f);
	CHECK(account.Report(50.0f, T0 + XpBook::CREDIT_LIFE + 1s) == 0.0f);
}

TEST("xp book: credit is held for a few kills at most")
{
	Account account;
	for (int i = 0; i < 100; ++i) {
		CHECK(account.Kill(T0) == 0.0f);
	}
	CHECK(account.Credit() == XpBook::MAX_CREDIT);
}

TEST("xp book: reports pass on at most the budget, refilled over time, in at most a burst of reports")
{
	Account account;
	for (int i = 0; i < 10; ++i) {
		CHECK(account.Kill(T0) == 0.0f);
	}
	CHECK(account.Report(XpBook::BUDGET, T0) == XpBook::BUDGET);
	CHECK(account.Report(100.0f, T0) == 0.0f);  // the budget is spent
	CHECK(account.Report(XpBook::BUDGET, T0 + 1s) == XpBook::BUDGET / 10.0f);

	Account burst;
	for (int i = 0; i < 10; ++i) {
		CHECK(burst.Kill(T0) == 0.0f);
	}
	int passed = 0;
	for (int i = 0; i < 20; ++i) {
		passed += burst.Report(5.0f, T0) > 0.0f ? 1 : 0;
	}
	CHECK(passed == static_cast<int>(XpBook::REPORT_BURST));
}

TEST("xp book: what isn't a number passes nothing")
{
	Account account;
	CHECK(account.Kill(T0) == 0.0f);
	CHECK(account.Report(std::numeric_limits<float>::quiet_NaN(), T0) == 0.0f);
	CHECK(account.Report(std::numeric_limits<float>::infinity(), T0) == 0.0f);
	CHECK(account.Report(0.5f, T0) == 0.0f);
	CHECK(account.Credit() == XpBook::KILL_CREDIT);
}
