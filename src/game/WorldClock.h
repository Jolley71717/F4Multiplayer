#pragma once

#include "Protocol.h"

// Shared time of day and weather. Every player reports theirs; the server passes on only the
// first player's (the host's), and everyone else follows it. Main thread only.
namespace WorldClock
{
	// Reports our time and weather every few seconds. Call every frame while in a session.
	void Frame();

	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	void Apply(const Protocol::WorldTime& a_time);

	// A save was loaded: our calendar no longer lines up with the host's the way it did.
	void Rebaseline();

	void Reset();

	// The host's day count (GameDaysPassed) from its last report, while that is recent: it reports every few seconds, and
	// we keep it whether or not our clock follows it (bSyncTime). Nothing for the clock's owner (the server never sends it
	// its own) or before a report. Leveled items' respawn epochs are counted on the session's days (ItemRollHook::Frame).
	[[nodiscard]] std::optional<double> HostDays();

	// Our own game's day count; nothing out of the world.
	[[nodiscard]] std::optional<double> OwnDays();

	[[nodiscard]] std::string Describe();
}
