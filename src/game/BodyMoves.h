#pragma once

#include "Protocol.h"

#include <cstdint>
#include <string>
#include <vector>

// How corpses lie, shared (GitHub #661). The rules are BodyShare.h (game-free, tested); the server's book of who moves
// which body and where each lies is common/BodyMovers.h.
//
// - A death our game reports (WorldSync's ReportDeaths, its spawns' too): the corpse is watched until it has come to rest
//   after the fall, and how it lies then (the root bone's pose and every other bone's relative to it) is said as a body
//   rest (kDeath), whether a killer is named or not and however far it fell. Every other game lays its copy that way.
// - A corpse our game moved after that (our player dragged it with the grab key or walked through it, or shot or blew it
//   up a moment before): said where it came to rest (kRest), a few at once at most. The server settles two games' claims
//   to one body as for loose objects (the first rest holds a while; the other is answered with it).
// - A friend's rest, or the session's (a catch-up after joining or loading): our copy is laid in that pose by one rigid
//   move of its whole ragdoll that takes our root onto theirs (raised a little), each bone the wire names then put where
//   theirs lies, every velocity zeroed (the probe run's mode a: setpos does nothing to a lying corpse). Within the slack it
//   is left alone; farther than CORPSE_MOVE_RANGE it is not one body. One our game hasn't loaded, or hasn't had dead for a
//   second yet, waits. A death's rest heard after a hand's is dropped: a hand moved it since.
// - Not yet (later changes): a friend's hold (kBodyHeld: counted only) and let-go (kLetGo: its rest follows), and our own
//   player's grab sent live. The seam is OnHeld and the kLetGo case of OnRested.
//
// Never: a living actor, our player, a stand-in, an actor in a power armor frame, a copy held for a friend's quest run
// (Spawns::HeldForRun), a body whose bone bodies are not all in the physics world, nothing during a loading screen.
// Physics is touched on the main thread only; every body is looked up again from the 3D each time, never a pointer kept.
namespace BodyMoves
{
	// Every frame (welcomed: in a session, past the opening).
	void Frame(bool a_welcomed);

	std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// Our game reported a_id's death (a plugin's NPC: a_local itself; a spawn: its id on the wire). Main thread.
	void WatchDeath(std::uint32_t a_local, std::uint32_t a_id);

	// A spawn's corpse here: our reference a_local, placed from a_base (Spawns::ApplyDeath). Main thread.
	void Link(std::uint32_t a_id, std::uint32_t a_local, std::uint32_t a_base);

	// From the server.
	void OnHeld(const Protocol::BodyHold& a_hold);
	void OnRested(const Protocol::BodyRest& a_rest);

	// Our player hit a dead actor (TESHitEvent; any thread): its next move is ours to report.
	void OnHit(std::uint32_t a_local);

	void OnPlayerLeft(std::uint32_t a_playerId);

	// The body is no longer the death the session knew (it lives again, or its spawn id names a new spawn): forgotten.
	void Forget(std::uint32_t a_id);

	// The session ended, or a save loaded.
	void Reset();

	// For `net status`: bodyRests=sent/heard bodyPosed=laid/already/failed bodyWaiting=n ...
	[[nodiscard]] std::string Status();
}
