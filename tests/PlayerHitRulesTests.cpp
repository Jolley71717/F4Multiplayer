// A hit on our stand-in in a friend's game (kPlayerDamaged) is taken when the NPC that struck it is here to see, and
// otherwise when the friend who reported it is near us (PlayerHits). Each test names what the players would see go
// wrong if it failed: an enemy a friend's game runs that can't hurt us at all.

#include "Test.h"

#include "net/PlayerHitRules.h"

#include <chrono>
#include <optional>
#include <string_view>

using PlayerHits::Attacker;
using PlayerHits::Facts;
using PlayerHits::Judge;
using PlayerHits::Verdict;

TEST("player hits: a hit by an NPC here to see, or by a friend themselves, is taken")
{
	CHECK(Judge({ .byPlayer = false, .attacker = Attacker::kHere }) == Verdict::kTake);
	CHECK(Judge({ .byPlayer = false, .attacker = Attacker::kHere, .reporterApart = 50000.0f }) == Verdict::kTake);
	// Friendly fire names no NPC: taken wherever the friend is (they shot us from across the map).
	CHECK(Judge({ .byPlayer = true, .attacker = Attacker::kUnnamed }) == Verdict::kTake);
	CHECK(Judge({ .byPlayer = true, .attacker = Attacker::kUnnamed, .reporterApart = 50000.0f }) == Verdict::kTake);
}

TEST("player hits: a hit by an NPC not to be seen here is taken when the friend who reported it is near")
{
	// Our copy is a corpse (the session had it dead; the host's game brought it back with a cell reset): before, the
	// enemy the host saw fighting us never hurt us.
	CHECK(Judge({ .attacker = Attacker::kDead, .reporterApart = 800.0f }) == Verdict::kTakeUnseen);
	// Our copy stayed outside while the friend and the enemy went through a door, and we followed.
	CHECK(Judge({ .attacker = Attacker::kElsewhere, .reporterApart = 800.0f }) == Verdict::kTakeUnseen);
	// An NPC of a plugin our game lacks: the hit names nothing (FormTranslate).
	CHECK(Judge({ .attacker = Attacker::kUnnamed, .reporterApart = 800.0f }) == Verdict::kTakeUnseen);
	CHECK(Judge({ .attacker = Attacker::kNotHere, .reporterApart = PlayerHits::REPORTER_RANGE - 1.0f }) == Verdict::kTakeUnseen);
	CHECK(Judge({ .attacker = Attacker::kFar, .reporterApart = 100.0f }) == Verdict::kTakeUnseen);
}

TEST("player hits: a hit by an NPC not to be seen here is ignored when the friend is nowhere near")
{
	// Their enemy fights a stand-in nowhere near our player: damage from nowhere.
	CHECK(Judge({ .attacker = Attacker::kDead }) == Verdict::kIgnore);  // not in our cell or worldspace
	CHECK(Judge({ .attacker = Attacker::kNotHere, .reporterApart = PlayerHits::REPORTER_RANGE }) == Verdict::kIgnore);
	CHECK(Judge({ .attacker = Attacker::kUnnamed, .reporterApart = 100000.0f }) == Verdict::kIgnore);
	CHECK(Judge({ .attacker = Attacker::kElsewhere }) == Verdict::kIgnore);
}

TEST("player hits: every state of the attacker has a name for the log")
{
	for (const auto attacker : { Attacker::kUnnamed, Attacker::kNotHere, Attacker::kDead, Attacker::kElsewhere, Attacker::kFar, Attacker::kHere, Attacker::kActsHere }) {
		CHECK(std::string_view{ PlayerHits::Name(attacker) } != "?");
	}
}

// specs/tla/NpcAttack.tla: an NPC hurts each player once, from one game's copy of it. Each test names the double the
// players would take if it failed (the TLA+ trace it stands for).
TEST("player hits: a friend's report of an NPC whose copy acts here is ignored: it hurts us itself")
{
	// NpcAttack_Nobody: nobody runs the raider yet, both copies fight; ours hit us here, theirs hit our stand-in there.
	CHECK(Judge({ .attacker = Attacker::kActsHere }) == Verdict::kIgnore);
	// The friend beside us changes nothing: our own copy's blows are the ones we take.
	CHECK(Judge({ .attacker = Attacker::kActsHere, .reporterApart = 100.0f }) == Verdict::kIgnore);
	// Friendly fire is the friend's own, never an NPC's.
	CHECK(Judge({ .byPlayer = true, .attacker = Attacker::kUnnamed }) == Verdict::kTake);
	CHECK(std::string_view{ PlayerHits::Name(Attacker::kActsHere) }.starts_with("here on its own AI"));
}

TEST("player hits: our copy acts while it is no puppet, and for a moment after it became one")
{
	using namespace std::chrono_literals;
	CHECK(PlayerHits::ActsHere(false, std::nullopt));  // ours to run, nobody's, or let go to its own AI (the runner silent)
	CHECK(PlayerHits::ActsHere(false, 5s));
	// NpcAttack_Stall: the link stalled, our copy fought us on its own AI, the states came back with the friend's backlog of
	// blows on our stand-in behind them: those were made while ours hurt us.
	CHECK(PlayerHits::ActsHere(true, 0ms));
	CHECK(PlayerHits::ActsHere(true, PlayerHits::ACTED_GRACE - 1ms));
	CHECK(!PlayerHits::ActsHere(true, PlayerHits::ACTED_GRACE));
	CHECK(!PlayerHits::ActsHere(true, std::nullopt));  // a puppet since before we knew: the friend's blows are the ones that count
}

TEST("player hits: a blow on a friend's stand-in is passed on only from an NPC our game runs")
{
	// NpcAttack_Nobody: nobody runs it (owner 0): their own copy hurts them there.
	CHECK(!PlayerHits::Forward(false, false, 0, 1));
	// NpcAttack_Stall, NpcAttack_Takeover: the friend's game runs it (our copy let go to its own AI, or our table behind).
	CHECK(!PlayerHits::Forward(false, false, 2, 1));
	CHECK(PlayerHits::Forward(false, false, 1, 1));
	CHECK(!PlayerHits::Forward(false, false, 0, 0));  // not in a session's table at all
	CHECK(PlayerHits::Forward(false, true, 0, 1));    // a spawn of our own: theirs is a copy of it
	CHECK(PlayerHits::Forward(true, false, 2, 1));    // our player's own (friendly fire)
}

TEST("player hits: the server passes on an NPC's blow only from its runner's game")
{
	CHECK(PlayerHits::FromRunner(false, 1, 1));
	CHECK(!PlayerHits::FromRunner(false, 2, 1));  // a takeover crossed it: the new runner's NPC hurts them now
	CHECK(!PlayerHits::FromRunner(false, 0, 1));  // nobody runs it: every game's own copy hurts its own player
	CHECK(PlayerHits::FromRunner(true, 0, 1));    // friendly fire
}
