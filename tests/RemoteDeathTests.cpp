#include "Test.h"

#include "game/RemoteDeath.h"

using RemoteDeath::Kill;

TEST("remote death: one that goes down and gets up isn't dead")
{
	CHECK(RemoteDeath::GetsUp(true, false, false));   // bleeding out, unconscious
	CHECK(RemoteDeath::GetsUp(true, true, false));    // Dogmeat, down
	CHECK(RemoteDeath::GetsUp(false, true, false));   // essential, called dead while not dying
	CHECK(!RemoteDeath::GetsUp(false, true, true));   // essential, killed by a quest's script: that death is real
	CHECK(!RemoteDeath::GetsUp(false, false, true));  // a raider
}

TEST("remote death: a death heard of for one essential here waits, and applies once it isn't")
{
	// Essential here: not killed, and not forgotten either (the death stays pending).
	CHECK(RemoteDeath::Decide(false, true, true) == Kill::kHold);
	CHECK(RemoteDeath::Decide(false, true, false) == Kill::kHold);
	CHECK(!RemoteDeath::Settled(Kill::kHold));

	// The quest made it killable: it dies here too.
	CHECK(RemoteDeath::Decide(false, false, true) == Kill::kNow);
	CHECK(RemoteDeath::Settled(Kill::kNow));
}

TEST("remote death: one not loaded waits, one already dead is done")
{
	CHECK(RemoteDeath::Decide(false, false, false) == Kill::kLater);
	CHECK(!RemoteDeath::Settled(Kill::kLater));
	CHECK(RemoteDeath::Decide(true, true, true) == Kill::kDone);
	CHECK(RemoteDeath::Decide(true, false, false) == Kill::kDone);
	CHECK(RemoteDeath::Settled(Kill::kDone));
}
