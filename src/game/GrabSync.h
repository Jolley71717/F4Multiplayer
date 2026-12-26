#pragma once

#include "Protocol.h"

#include <cstdint>
#include <string>
#include <vector>

// Creatures' grabs and throws on players, shared (PlayerGrabs.h has the rules and the why). Main thread only.
namespace GrabSync
{
	// A pair our game started (KillMoveSync takes the starts): ours to share when an NPC we run grabs a friend's stand-in
	// or our own player.
	void OnStart(RE::Actor* a_attacker, RE::Actor* a_victim, std::uint32_t a_idle);

	// Begins and ends to send (kReportPlayerGrab). a_localId: our own player's session id.
	[[nodiscard]] std::vector<Protocol::PlayerGrab> TakeReports(std::uint32_t a_localId);

	// At plugin load: hears a pair's clip say that it is over ("PairedStop"), which tells an end from a cut.
	void Install();

	// Another game's (kPlayerGrab): a friend's word that they refuse our creature's kill move, or a grab to be played on our copy of the attacker and our own player, or the victim's stand-in.
	void Apply(const Protocol::PlayerGrab& a_grab, std::uint32_t a_localId);

	// Takes an actor out of its paired animation as the engine does for one that dies, for the pairstop dev command. False: it was in none.
	bool TakeOut(RE::Actor* a_actor);

	// Every frame: grabs followed to their end.
	void Frame();

	// Whether this actor is in a shared grab here: a replayed attack or action would break it off (WeaponFire).
	[[nodiscard]] bool InGrab(const RE::Actor* a_actor);
	// The same for anyone else who asks: InGrab counts each yes as an attack left out.
	[[nodiscard]] bool Has(const RE::Actor* a_actor);

	// Whether a reported hit by this creature (its session id) on our player is left out: its kill move plays on them now.
	[[nodiscard]] bool LeavesOut(std::uint32_t a_attacker);

	// Before a save, a load, and as the session ends: every grab ends, nobody stays held.
	void BeforeSaveOrLoad(bool a_save);

	// For `net status`.
	[[nodiscard]] std::string Describe();
}
