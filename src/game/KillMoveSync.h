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
	// end (WorldSync's kill, a spawn copy's). False once it may land: the victim, kept from the replay's own kill, is
	// made killable again then (Puppets::EndSpare), so the caller's kill must follow. Main thread.
	[[nodiscard]] bool HoldsDeath(std::uint32_t a_formId, std::chrono::steady_clock::duration a_sinceHeard);

	// A save or a load is coming, or the session ended: every replay is let go and every spared victim put back, so none
	// is saved, or left, essential.
	void BeforeSaveOrLoad();

	// For net status: reported, played, not played (copies missing or apart), let go without a start, deaths held.
	[[nodiscard]] std::string Describe();
}
