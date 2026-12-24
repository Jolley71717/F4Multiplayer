#pragma once

#include "Protocol.h"

#include <cstdint>
#include <string>
#include <vector>

// Creatures' grabs and throws on players, shared (PlayerGrabs.h has the rules and the why). Main thread only.
namespace GrabSync
{
	// A pair our game started (KillMoveSync takes the starts): ours to share when an NPC we run grabs a friend's stand-in.
	void OnStart(RE::Actor* a_attacker, RE::Actor* a_victim, std::uint32_t a_idle);

	// Begins and ends to send (kReportPlayerGrab).
	[[nodiscard]] std::vector<Protocol::PlayerGrab> TakeReports();

	// Another game's (kPlayerGrab): played on our copy of the attacker and our own player, or the victim's stand-in.
	void Apply(const Protocol::PlayerGrab& a_grab, std::uint32_t a_localId);

	// Every frame: grabs followed to their end.
	void Frame();

	// Whether this actor is in a shared grab here: a replayed attack or action would break it off (WeaponFire).
	[[nodiscard]] bool InGrab(const RE::Actor* a_actor);

	// Before a save, a load, and as the session ends: every grab ends, nobody stays held.
	void BeforeSaveOrLoad();

	// For `net status`.
	[[nodiscard]] std::string Describe();
}
