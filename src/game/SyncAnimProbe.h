#pragma once

#include <string>

// A probe of the engine's paired (two-actor) synced animations: kill moves, VATS sync kills, paired furniture enters.
// Nothing shares them yet; this only logs each one that starts in our game, to learn what a kill move looks like before
// it is sent: who the two actors are, the idle each process says it is playing, and whether the engine marks a kill
// move. It changes nothing in the game.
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
	// At plugin load (one shared trampoline stub), with the dev channel on only: a probe, not for players. False when
	// 1.11.240's calls aren't where they should be.
	bool Install();

	// Main thread, each frame: each start's two actors are logged again 150 and 700 ms after it, once the idle start
	// has set what the start alone hasn't yet (the process's idle, the kill-move mark), with every idle their process
	// data points at, by offset.
	void Frame();

	// The counts and the last few starts, for the syncanims dev command.
	[[nodiscard]] std::string Describe();

	// Plays an idle on an actor with a target through the AI process (AIProcess::PlayIdle), the way a friend's kill move
	// would be replayed: for the pairidle dev command. Main thread.
	std::string PlayPaired(RE::Actor* a_actor, RE::TESIdleForm* a_idle, RE::TESObjectREFR* a_target);
}
