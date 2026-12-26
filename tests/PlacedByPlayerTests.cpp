#include "Test.h"
#include "game/PlacedByPlayer.h"

// A friend's piece that asks whether a player placed it (src/game/PlacedByPlayer.h; issue 1290).
namespace
{
	using namespace PlacedByPlayer;
	using namespace std::chrono_literals;
}

TEST("placed by player: a friend's plot is told so before its placed event, once")
{
	CHECK(Next({ .carries = true, .bound = true, .value = false }, 0ms) == Do::kSet);
	CHECK(Next({ .carries = true, .bound = true, .value = true }, 0ms) == Do::kNothing);
}

TEST("placed by player: a piece without that property, or without scripts, is left alone at once")
{
	CHECK(Next({ .carries = true, .bound = true }, 0ms) == Do::kNothing);
	CHECK(Next({}, 0ms) == Do::kNothing);
	CHECK(Next({}, 20s) == Do::kNothing);
}

TEST("placed by player: scripts not bound yet are waited for, a late set is told apart, and the wait ends")
{
	const Look unbound{ .carries = true };
	CHECK(Next(unbound, 0ms) == Do::kWait);
	CHECK(Next(unbound, 9s) == Do::kWait);
	CHECK(Next(unbound, 10s) == Do::kGiveUp);
	CHECK(Next({ .carries = true, .bound = true, .value = false }, 500ms) == Do::kSet);
	CHECK(Next({ .carries = true, .bound = true, .value = false }, 501ms) == Do::kSetLate);
}
