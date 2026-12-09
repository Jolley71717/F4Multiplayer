#include "Test.h"
#include "game/KillMoves.h"

using namespace std::chrono_literals;
using KillMoves::Clock;
using KillMoves::Decide;
using KillMoves::Next;
using KillMoves::Report;
using KillMoves::Step;

namespace
{
	constexpr std::uint32_t VICTIM = 0x0001A2B3;
	const Clock::time_point T0{ std::chrono::seconds(100) };

	KillMoves::Start Ours()
	{
		return { .attackerIsPlayer = true, .victimSessionId = VICTIM, .idleFromPlugin = true };
	}
}

TEST("kill moves: our player's and our NPCs' are reported, a copy's never")
{
	CHECK(Decide(Ours()) == Report::kPlayer);

	auto npc = Ours();
	npc.attackerIsPlayer = false;
	npc.attackerRunHere = true;
	CHECK(Decide(npc) == Report::kNpc);

	// An NPC our game doesn't run (nobody's, or one we only see): not ours to tell.
	npc.attackerRunHere = false;
	CHECK(Decide(npc) == Report::kNotShared);

	// A friend's stand-in or an NPC mirrored from another game: our replay of their kill move, never sent back.
	auto copy = Ours();
	copy.attackerIsPlayer = false;
	copy.attackerIsCopy = true;
	CHECK(Decide(copy) == Report::kReplay);
	copy.victimSessionId = 0;
	CHECK(Decide(copy) == Report::kReplay);
}

TEST("kill moves: a victim the session can't name, or an idle made at run time, isn't sent")
{
	auto noVictim = Ours();
	noVictim.victimSessionId = 0;  // a player, a stand-in, a runtime NPC of ours never shared
	CHECK(Decide(noVictim) == Report::kNotShared);

	auto runtimeIdle = Ours();
	runtimeIdle.idleFromPlugin = false;
	CHECK(Decide(runtimeIdle) == Report::kNotShared);
}

TEST("kill moves: a replay holds until its mark comes and goes")
{
	KillMoves::Replay replay{ T0 };
	CHECK(Next(replay, false, T0 + 100ms) == Step::kWait);  // the start takes a frame or so
	CHECK(Next(replay, true, T0 + 200ms) == Step::kWait);
	CHECK(replay.seen);
	CHECK(Next(replay, true, T0 + 3s) == Step::kWait);  // a long kill move, still playing
	CHECK(Next(replay, false, T0 + 3500ms) == Step::kEnded);
}

TEST("kill moves: a replay that never starts is let go")
{
	KillMoves::Replay replay{ T0 };
	CHECK(Next(replay, false, T0 + KillMoves::START_WAIT) == Step::kWait);
	CHECK(Next(replay, false, T0 + KillMoves::START_WAIT + 1ms) == Step::kNoStart);
}

TEST("kill moves: a replay still marked past its longest run is let go")
{
	KillMoves::Replay replay{ T0 };
	CHECK(Next(replay, true, T0 + 1s) == Step::kWait);
	CHECK(Next(replay, true, T0 + KillMoves::MAX_RUN) == Step::kWait);
	CHECK(Next(replay, true, T0 + KillMoves::MAX_RUN + 1ms) == Step::kTooLong);
}

TEST("kill moves: a friend's move is played on free copies, taken over on a pair already playing")
{
	using KillMoves::Arrival;
	using KillMoves::Arrive;
	CHECK(Arrive(false, false, 0s) == Arrival::kPlay);
	CHECK(Arrive(true, true, 0s) == Arrival::kAdopt);  // the engine paired our copies before the message came
	CHECK(Arrive(true, true, KillMoves::START_WAIT + 1s) == Arrival::kAdopt);
}

TEST("kill moves: a friend's move waits a little for one copy's synced animation to end, then plays past a stale one")
{
	using KillMoves::Arrival;
	using KillMoves::Arrive;
	CHECK(Arrive(true, false, 0s) == Arrival::kWait);
	CHECK(Arrive(false, true, KillMoves::START_WAIT - 1ms) == Arrival::kWait);
	CHECK(Arrive(false, false, KillMoves::START_WAIT - 1ms) == Arrival::kPlay);  // it ended: played late
	// Round 4: a victim copy kept a mark no start of ours set.
	CHECK(Arrive(false, true, KillMoves::START_WAIT) == Arrival::kPlayStale);
	CHECK(Arrive(true, false, KillMoves::START_WAIT + 1s) == Arrival::kPlayStale);
}

TEST("kill moves: a replay past a stale mark reads its start and end on the clear copy")
{
	// The victim's stale mark is left out (Watched): the replay starts only once the attacker is marked, and ends with it.
	KillMoves::Replay replay{ T0 };
	CHECK(Next(replay, KillMoves::Watched(false, true, true, false), T0 + 100ms) == Step::kWait);
	CHECK(!replay.seen);
	CHECK(Next(replay, KillMoves::Watched(true, true, true, false), T0 + 200ms) == Step::kWait);
	CHECK(Next(replay, KillMoves::Watched(false, true, true, false), T0 + 3s) == Step::kEnded);

	KillMoves::Replay never{ T0 };
	CHECK(Next(never, KillMoves::Watched(false, true, true, false), T0 + KillMoves::START_WAIT + 1ms) == Step::kNoStart);
	// Both watched (a plain play, an adopted pair): either mark counts.
	CHECK(KillMoves::Watched(false, true, true, true));
	CHECK(!KillMoves::Watched(false, false, true, true));
}

TEST("kill moves: a victim's death waits only while its replay plays, and not for long")
{
	CHECK(KillMoves::HoldsDeath(true, 0s));
	CHECK(KillMoves::HoldsDeath(true, KillMoves::DEATH_HOLD - 1ms));
	CHECK(!KillMoves::HoldsDeath(true, KillMoves::DEATH_HOLD));
	CHECK(!KillMoves::HoldsDeath(false, 0s));
}
