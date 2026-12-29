#pragma once

#include "Protocol.h"

#include <cstdint>
#include <optional>
#include <string>

// Creatures' kill moves on players: the engine's side of them (KillPairs.h has the rules and the why). GrabSync plays the
// pairs. Main thread only, but for the hooks.
namespace CreatureKills
{
	// At plugin load: the creature's question for a kill move, the blow the engine tries for it, and the clip's kill.
	void Install();

	// Another player's vitals (kPlayerVitals).
	void OnVitals(const Protocol::PlayerVitals& a_vitals);

	// Every frame. a_withFriends: in a session with somebody else. a_free: a move may play on our player now.
	void Frame(bool a_withFriends, bool a_free);

	// Our own player's vitals, when there is something to say (kReportVitals).
	[[nodiscard]] std::optional<Protocol::PlayerVitals> TakeVitals();

	// The blow the engine tried for the kill move a_attacker just began on a_victim, once; none: it wasn't asked for by us.
	[[nodiscard]] std::optional<Protocol::KillBlow> TakeBlow(const RE::Actor* a_attacker, const RE::Actor* a_victim);

	// Whether a friend's creature's blow would put our player down, by our own armor, perks, difficulty and health.
	[[nodiscard]] bool WouldPutDown(RE::Actor* a_attacker, std::uint32_t a_attackerId, const Protocol::KillBlow& a_blow);

	// The victim's game refused the move, or it could not be played: not again so soon.
	void Refused(std::uint32_t a_attacker, std::uint32_t a_victim);

	// We cut a pair off: the engine keeps nothing to kill our player or a stand-in with. Any other actor is left alone.
	void Cut(RE::Actor* a_actor);

	// A kill is waiting for our player's pair to end, or was just done and the down hasn't begun.
	[[nodiscard]] bool Busy();

	// a_save: a save is coming, which a waiting kill outlasts (AfterSave); else a load, or the session's end, which it doesn't.
	void BeforeSaveOrLoad(bool a_save);
	void AfterSave();

	// For `net status`.
	[[nodiscard]] std::string Describe();
}
