#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

// The engine's paired (two-actor) synced animations: kill moves, VATS sync kills, paired furniture enters. Each one that
// starts in our game is seen here (its two actors and the paired idle) for KillMoveSync, which shares the kill moves
// (KillMoves.h); with the dev channel on each is logged too, with what the two actors' processes say then and a little
// later (the probe it began as). The hook only reads: it changes nothing in the game.
//
// Fallout4.exe 1.11.240: 0x140811860 (id 2214431) starts a two-actor synced animation from a request (+08 the first
// actor, +10 the second, both ACHR; +28 and +30 each one's part, handed to 0x14080C1A0, id 2214402, which adds an actor
// to the new instance), refusing it if either actor is already marked as in one (ActorState flags2 bit 21). It is called
// from 0x140CE97A0+DB (id 2231428, the actor's idle start, which the AI process's idle code calls from 13 places) and
// from 0x140CE9A70+3D (id 2231432, a sibling reached through a pointer). Both calls are hooked; the original runs first
// and the hook only reads.
//
// What the rig found (2026-12-08, host alone, three kill moves played by pairidle): the request holds the idle at +48
// (the TESIdleForm, e.g. 001EF20D PairedKillPistolBash), and both actors carry the bit at ActorState +0C bit 21 from the
// start. The process data never points at the idle (not at the start, 150 or 700 ms later: CommonLib's currentIdle and
// lastIdlePlayed and a scan of all of MiddleHighProcessData read none), and Actor's kIsInKillMove stays false. So a kill
// move is known by the request alone: its idle and its two actors. AIProcess::PlayIdle answered "refused" once for a kill
// move that did start and kill (00047FBE), so its answer isn't what tells a start; this hook is.
namespace SyncAnimProbe
{
	// At plugin load (one shared trampoline stub). False when
	// 1.11.240's calls aren't where they should be.
	bool Install();

	// Main thread, each frame, dev channel only: each start's two actors are logged again 150 and 700 ms after it, once the idle start
	// has set what the start alone hasn't yet (the process's idle, the kill-move mark), with every idle their process
	// data points at, by offset.
	void Frame();

	// A start seen: the two actors as the start names them (the first plays the idle: a kill move's attacker) and the idle.
	struct Start
	{
		std::uint32_t first = 0;
		std::uint32_t second = 0;
		std::uint32_t idle = 0;
	};

	// The starts seen since the last call, oldest first (a few at most). Main thread.
	[[nodiscard]] std::vector<Start> TakeStarts();

	// Whether the actor is in a paired animation now: the mark the start sets on both actors (ActorState +0C bit 21), on
	// from the start until the pair is over.
	[[nodiscard]] bool InPair(RE::Actor* a_actor);

	// Whether a start we saw named the actor (either of its two) within a_within. Any thread.
	[[nodiscard]] bool StartedLately(std::uint32_t a_actor, std::chrono::steady_clock::duration a_within);
	// Clears the actor's synced-animation mark (KillMoves::StaleMark: a leftover no start of this run set). Main thread.
	void ClearMark(RE::Actor* a_actor);
	// The counts and the last few starts, for the syncanims dev command.
	[[nodiscard]] std::string Describe();

	// Plays an idle on an actor with a target through the AI process (AIProcess::PlayIdle), the way a friend's kill move
	// would be replayed: for the pairidle dev command. Main thread.
	std::string PlayPaired(RE::Actor* a_actor, RE::TESIdleForm* a_idle, RE::TESObjectREFR* a_target);
}
