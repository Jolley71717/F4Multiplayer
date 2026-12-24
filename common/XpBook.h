#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>

// Shared kill XP on the server: what one player's kill XP reports (kReportXp) may hand the others (kPartyXp).
//
// A game reports the XP its player got for kills (src/game/Party.cpp: XP that came with a kill of theirs, held XP_HOLD
// first), and every other game gives its player a share. The server passes a report on only as far as kills the session
// took from that player cover it: each death the server accepted whose killer is that player (Protocol::KillerOf, a spawn's
// too) is worth up to KILL_CREDIT, kept for CREDIT_LIFE. A report that comes before its kill was accepted (the runner's
// game reported the death a moment later) waits up to PENDING_LIFE for it. On top of that, a player's reports pass on at
// most BUDGET per REFILL_TIME, in at most REPORT_BURST reports (one more each REPORT_INTERVAL).
//
// Kills the session never hears of (a runtime NPC no game shares) give the friends no share. Kept free of the server so it
// can be tested (tests/XpBookTests.cpp).
namespace XpBook
{
	using Clock = std::chrono::steady_clock;

	// One kill's XP at most: a high-level legendary or mythic creature with Survival's bonus and the game's XP perks (Idiot
	// Savant's) stays under it.
	inline constexpr float KILL_CREDIT = 5000.0f;
	// Kills' credit held at once: four big kills' worth (a fight's many small kills each leave most of theirs unused).
	inline constexpr float MAX_CREDIT = 4.0f * KILL_CREDIT;
	// A kill's credit is gone this long after the player's last credited kill: its XP was reported seconds after it.
	inline constexpr auto CREDIT_LIFE = std::chrono::seconds(30);
	// A report's XP not covered yet waits this long for its kill to be accepted, then is dropped.
	inline constexpr auto PENDING_LIFE = std::chrono::seconds(10);
	// XP one player's reports may pass on: a big fight's worth every few seconds.
	inline constexpr float BUDGET = 6000.0f;
	inline constexpr auto  REFILL_TIME = std::chrono::seconds(10);
	inline constexpr float REPORT_BURST = 10.0f;
	inline constexpr auto  REPORT_INTERVAL = std::chrono::milliseconds(500);

	// One player's account, kept for the server's run (a reconnect doesn't renew it).
	class Account
	{
	public:
		// A death the server accepted, with this player as its killer: XP of theirs waiting for it that may go now (0: none).
		[[nodiscard]] float Kill(Clock::time_point a_now)
		{
			Expire(a_now);
			credit = (std::min)(MAX_CREDIT, credit + KILL_CREDIT);
			creditAt = a_now;
			if (pending < 1.0f) {
				return 0.0f;
			}
			Refill(a_now);
			const float out = Spend((std::min)({ pending, credit, budget }));
			pending -= out;  // the rest waits for its other kills (a blast's), as long as it may
			return out;
		}

		// A kill XP report of a_xp: what may go to the others now (0: none). What its kills don't cover yet waits for them.
		[[nodiscard]] float Report(float a_xp, Clock::time_point a_now)
		{
			if (!std::isfinite(a_xp) || a_xp < 1.0f) {
				return 0.0f;
			}
			Expire(a_now);
			Refill(a_now);
			if (reports < 1.0f) {
				dropped += a_xp;
				return 0.0f;
			}
			reports -= 1.0f;
			const float wanted = (std::min)({ a_xp, Protocol::MAX_XP_SHARE, budget });
			dropped += a_xp - wanted;  // past the pace
			const float out = Spend((std::min)(wanted, credit));
			const float rest = wanted - out;
			if (rest >= 1.0f) {
				const float kept = (std::min)(BUDGET - pending, rest);
				dropped += rest - kept;
				pending += kept;
				pendingAt = a_now;
			}
			return out;
		}

		[[nodiscard]] float Credit() const { return credit; }
		[[nodiscard]] float Pending() const { return pending; }
		// XP of theirs never passed on: past the pace, or no kill of theirs came for it in time.
		[[nodiscard]] float Dropped() const { return dropped; }

	private:
		void Expire(Clock::time_point a_now)
		{
			if (credit > 0.0f && a_now - creditAt > CREDIT_LIFE) {
				credit = 0.0f;
			}
			if (pending > 0.0f && a_now - pendingAt > PENDING_LIFE) {
				dropped += pending;
				pending = 0.0f;
			}
		}

		void Refill(Clock::time_point a_now)
		{
			if (refilled == Clock::time_point{}) {
				refilled = a_now;
			}
			if (a_now > refilled) {
				const float elapsed = std::chrono::duration<float>(a_now - refilled).count();
				budget = (std::min)(BUDGET, budget + elapsed * BUDGET / std::chrono::duration<float>(REFILL_TIME).count());
				reports = (std::min)(REPORT_BURST, reports + elapsed / std::chrono::duration<float>(REPORT_INTERVAL).count());
				refilled = a_now;
			}
		}

		float Spend(float a_xp)
		{
			if (a_xp < 1.0f) {
				return 0.0f;
			}
			credit -= a_xp;
			budget -= a_xp;
			return a_xp;
		}

		float             budget = BUDGET;
		float             reports = REPORT_BURST;
		Clock::time_point refilled{};
		float             credit = 0.0f;
		Clock::time_point creditAt{};
		float             pending = 0.0f;
		Clock::time_point pendingAt{};
		float             dropped = 0.0f;
	};
}
