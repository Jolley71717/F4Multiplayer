#pragma once

#include <chrono>
#include <cstdint>

// A kill move (a melee or gun-bash kill animation the engine plays on two actors at once: the attacker and the victim) is
// started by the game that runs the attacker, and nothing else in a session showed it: a friend saw the victim fall where
// it stood. SyncAnimProbe's hook on the engine's two-actor start sees each one begin (the attacker, the victim, and the
// paired idle at the start's request +48; the rig, 2026-12-08). The game that runs the attacker (its player, or an NPC it
// runs) reports it (Protocol::KillMove); the others play the same idle on their copies of the two (AIProcess::PlayIdle on
// the attacker with the victim as its target) and hold both still meanwhile, and hold the victim's death until the
// replay ends, so the kill lands at the end of the animation and doesn't cut it.
//
// The replay's end is read from the engine: both actors carry the start's mark (ActorState +0C bit 21) from the start
// until the pair is over. PlayIdle's own answer isn't trusted (it said "refused" once for a kill move that played and
// killed: SyncAnimProbe.h), so a replay counts as started only once the mark is seen.
//
// Not covered: a kill move on a player (an NPC's on our player, or another player's), which needs real hits on players.
namespace KillMoves
{
	using Clock = std::chrono::steady_clock;

	// A replay whose mark hasn't come by then didn't start (the copies too far apart, the idle refused): let go.
	inline constexpr auto START_WAIT = std::chrono::milliseconds(1500);
	// The longest any kill move runs, with room: a replay still marked past it is let go all the same.
	inline constexpr auto MAX_RUN = std::chrono::seconds(10);
	// A victim's death that comes while its replay runs waits at most this long after it came.
	inline constexpr auto DEATH_HOLD = std::chrono::seconds(8);
	// The copies are put side by side by the engine's own alignment; further apart than this, one of them is out of step
	// with its runner (or not where the kill happened), and nothing is played.
	inline constexpr float MAX_APART = 1024.0f;
	// The engine's kill of a replay's victim can come as the replay is let go (a gun bash kills at its very end): its XP
	// is held back this long after (KillMoveSync's XP hook).
	inline constexpr auto XP_GRACE = std::chrono::seconds(3);

	enum class Step
	{
		kWait,     // not started yet, or running: keep holding
		kEnded,    // it started and the mark is off both: let go
		kNoStart,  // the mark never came: let go
		kTooLong,  // still marked past MAX_RUN: let go
	};

	struct Replay
	{
		Clock::time_point since{};  // when it was played
		bool              seen = false;  // the mark was on either actor at some step
	};

	// One frame of a replay: whether either actor carries the paired-animation mark now.
	[[nodiscard]] inline Step Next(Replay& a_replay, bool a_marked, Clock::time_point a_now)
	{
		const auto age = a_now - a_replay.since;
		if (a_marked) {
			a_replay.seen = true;
			return age > MAX_RUN ? Step::kTooLong : Step::kWait;
		}
		if (a_replay.seen) {
			return Step::kEnded;
		}
		return age > START_WAIT ? Step::kNoStart : Step::kWait;
	}

	// What a friend's kill move that reaches us does, by the synced-animation mark on our copies as it comes. Both marked:
	// they play a pair here already, taken as the replay (held, the death waits). Two marks only say each copy is in some
	// synchronized scene, not the same one; beside each other (MAX_APART) as a friend's kill move begins, they are taken to
	// be. One marked: it may be ending something else, so the move waits for it a little, as long as a replay waits for its
	// start, and the victim's death waits with it. Still marked after that, the move is dropped: the start refuses an
	// actor already marked (+811939), so played past it nothing started (round 5), and the death lands at once instead of
	// after a replay that never comes. A copy's mark no start of this run explains is cleared before this (StaleMark).
	enum class Arrival
	{
		kPlay,    // neither marked: play it
		kAdopt,   // both marked: playing together here already
		kWait,    // one marked: try again next frame
		kRefuse,  // one still marked after START_WAIT: a stale mark, dropped
	};

	[[nodiscard]] constexpr Arrival Arrive(bool a_attackerMarked, bool a_victimMarked, Clock::duration a_waited)
	{
		if (a_attackerMarked && a_victimMarked) {
			return Arrival::kAdopt;
		}
		if (!a_attackerMarked && !a_victimMarked) {
			return Arrival::kPlay;
		}
		return a_waited < START_WAIT ? Arrival::kWait : Arrival::kRefuse;
	}

	// Whether a copy's synced-animation mark is a leftover, cleared before a friend's kill move is judged (Arrive). In
	// 1.11.240 the mark is set only by the two-actor start (+811977, +811986: its two callers are SyncAnimProbe's hooks)
	// and by a save's load restoring its synchronized scenes (+80CB73, reached only from the load's global data); the
	// add-an-actor setter (+81017A) has no caller. A start clears it again when it fails (+811B1B) and the scene's end
	// does when it ends. So a mark on a copy with no start of ours on it in the last MAX_RUN came with a save, from a
	// scene that never runs again, and stays for good: round 9 (2026-12-09) found the joiner's stand-in marked from its
	// first kill move on, with no start seen all session, and all four of the joiner's moves were dropped or adopted to no
	// end. Copies only: a stand-in or a mirrored NPC, which a friend's game drives, not one of ours.
	[[nodiscard]] constexpr bool StaleMark(bool a_marked, bool a_startedLately, bool a_copy)
	{
		return a_marked && a_copy && !a_startedLately;
	}

	// Whether a death of the victim that came a_sinceHeard ago waits: only while its replay runs, and never past DEATH_HOLD.
	[[nodiscard]] constexpr bool HoldsDeath(bool a_replaying, Clock::duration a_sinceHeard)
	{
		return a_replaying && a_sinceHeard < DEATH_HOLD;
	}

	// Who a start our game saw is reported for. A start whose attacker is our player or an NPC our game runs is ours to
	// report; one whose attacker is a copy (a friend's stand-in, an NPC another game runs) is a replay of a friend's, never
	// sent again. A victim that is a player or a stand-in isn't covered (see above), nor one the session has no id for.
	enum class Report
	{
		kPlayer,     // ours: our player's
		kNpc,        // ours: an NPC our game runs
		kReplay,     // a friend's, played here
		kNotShared,  // nothing to send
	};

	struct Start
	{
		bool          attackerIsPlayer = false;  // our player
		bool          attackerRunHere = false;   // an NPC our game runs (NpcSync::RunsLocally of its session id)
		bool          attackerIsCopy = false;    // a stand-in or an NPC mirrored from another game
		std::uint32_t victimSessionId = 0;       // 0: the session doesn't know it (the player, a stand-in, our own runtime NPC)
		bool          idleFromPlugin = false;    // the idle is a plugin file's record (Protocol::IsDataFileForm)
	};

	[[nodiscard]] constexpr Report Decide(const Start& a_start)
	{
		if (a_start.attackerIsCopy) {
			return Report::kReplay;
		}
		if (a_start.victimSessionId == 0 || !a_start.idleFromPlugin) {
			return Report::kNotShared;
		}
		if (a_start.attackerIsPlayer) {
			return Report::kPlayer;
		}
		return a_start.attackerRunHere ? Report::kNpc : Report::kNotShared;
	}
}
