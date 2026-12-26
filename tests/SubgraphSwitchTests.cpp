// The engine's weapon subgraph step as a puppet's update runs it (game/SubgraphSwitch.h): finished, left open, or taken and
// waiting for a graph that is not ready for a weapon, which is said once and not every update.

#include "Test.h"

#include "game/SubgraphSwitch.h"

using namespace SubgraphSwitch;

TEST("subgraph switch: a loaded one is finished, one that still loads is nothing, one not taken is left open")
{
	CHECK(Judge({ .requested = true }, true, {}) == Then::kFinished);
	CHECK(Judge({ .requested = true }, false, { .requested = true }) == Then::kNothing);
	CHECK(Judge({}, true, {}) == Then::kNothing);
	CHECK(Judge({ .requested = true }, true, { .requested = true }) == Then::kLeftOpen);
	CHECK(Judge({ .retry = true }, false, {}) == Then::kFinished);
	// A newer weapon's subgraph still loads while the last one waits.
	CHECK(Judge({ .requested = true, .retry = true }, false, { .requested = true, .retry = true }) == Then::kNothing);
}

TEST("subgraph switch: a rider given a weapon in the seat waits, said once and once when it is over (1350 lines' worth on the rig)")
{
	Wait wait;
	int  begun = 0;
	int  over = 0;
	const auto update = [&](const Open& a_before, bool a_loaded, const Open& a_after) {
		const auto then = Judge(a_before, a_loaded, a_after);
		CHECK(then != Then::kLeftOpen);
		if (Concerns(wait, then)) {
			const auto say = Note(wait, then, a_after);
			begun += say == Say::kWaits;
			over += say == Say::kOver;
		}
	};
	update({ .requested = true }, true, { .retry = true });
	for (int i = 0; i < 1349; ++i) {
		update({ .retry = true }, true, { .retry = true });
	}
	CHECK(begun == 1);
	CHECK(over == 0);
	CHECK(wait.calls == 1350u);
	// Another weapon on the way: it still waits.
	update({ .requested = true, .retry = true }, false, { .requested = true, .retry = true });
	CHECK(over == 0);
	// Out of the seat.
	update({ .retry = true }, true, {});
	CHECK(begun == 1);
	CHECK(over == 1);
	CHECK(!Concerns(wait, Then::kNothing));
}

TEST("subgraph switch: a wait that another call of the step ended is over, and the next one is said again")
{
	Wait wait;
	CHECK(Note(wait, Then::kWaits, { .retry = true }) == Say::kWaits);
	CHECK(Note(wait, Then::kNothing, {}) == Say::kOver);
	CHECK(Note(wait, Then::kNothing, {}) == Say::kNothing);
	CHECK(Note(wait, Then::kWaits, { .retry = true }) == Say::kWaits);
}
