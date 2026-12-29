#pragma once

#include "Protocol.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

// Kill moves shared (KillMoves.h has the rules and why): the starts our game makes are reported, a friend's are played
// on our copies of the two actors, and the victim's death waits for the replay to end.
namespace KillMoveSync
{
	// The kill moves our player or NPCs our game runs began since the last call, to send (kReportKillMove). Main thread,
	// each frame, in a session.
	[[nodiscard]] std::vector<Protocol::KillMove> TakeReports();

	// A friend's kill move (kKillMove): played on our copies of the attacker and the victim if both are here, alive and
	// beside each other. Main thread.
	void Apply(const Protocol::KillMove& a_move);

	// Each frame: the replays playing, let go as they end. Main thread.
	void Frame();

	// Whether a death of our NPC (its form id here) that came a_sinceHeard ago waits for the kill move played on it to
	// end (WorldSync's kill). Main thread.
	[[nodiscard]] bool HoldsDeath(std::uint32_t a_formId, std::chrono::steady_clock::duration a_sinceHeard);

	// A save or a load is coming, or the session ended: every replay is let go (its copies' holds released).
	void BeforeSaveOrLoad();

	// The engine's kill XP for the victim of a friend's kill move replayed here is not given (the friend's kill: the party
	// shares its XP). Once, at load, before any session; false when the call isn't where 1.11.240 has it.
	bool InstallXpHook();

	// Whether the hook is in: every kill's XP is then told as it is given (WorldSync::TakeKillXp), and Party takes kill XP
	// from that alone, not from the timing of death events.
	[[nodiscard]] bool XpHookInstalled();

	// The friends' kill moves playing here now, for a log line: "no friend's kill move playing", or each one's attacker and
	// victim. Main thread.
	[[nodiscard]] std::string DescribePlaying();

	// For net status: reported, played, not played (copies missing or apart), let go without a start, deaths held.
	[[nodiscard]] std::string Describe();
}
