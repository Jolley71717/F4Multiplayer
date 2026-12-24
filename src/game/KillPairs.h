#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <optional>
#include <vector>

// A creature's kill move on a player: a paired animation whose idle asks ShouldAttackKill, which wants a blow that kills
// and a victim that may be killed. A player in a session with friends is essential (Downed), and so is a stand-in, so the
// engine never chose one. Now it may, under one rule: the blow would have put the player down anyway.
//
//  1. Each game says what a blow must take to put its player down, and whether a move may play on them now (Protocol::
//     PlayerVitals). The game that runs a creature answers its question for a kill move from that (Board), with the blow
//     the engine itself tries out for the question.
//  2. The pair begins there, and is said as a grab with that blow (Protocol::PlayerGrab::blow). The victim's own game works
//     out what the blow would really take from its player, and refuses the move when they would still be up. A refusal ends
//     it everywhere, the creature's hits count at once, and that pair of the two is left alone for a while (Refusals).
//  3. While the pair really plays on our player, the creature's reported hits are left out: the move is the blow.
//  4. The clip's word for the kill ("KillActor") is kept, not carried out: the kill puts our player down, whose own
//     animation would cut the move in the middle. It is done as the pair ends (HeldKill). A pair cut before that word takes
//     nothing.
//
// The rules only, free of the game, so they are tested; CreatureKills.cpp asks the engine, GrabSync.cpp plays the pairs.
namespace KillPairs
{
	using Clock = std::chrono::steady_clock;

	// Whether a blow that takes this much puts a player with this much health down.
	[[nodiscard]] inline bool PutsDown(float a_takes, float a_health)
	{
		return std::isfinite(a_takes) && a_takes > 0.0f && a_takes >= a_health;
	}

	// ---- Our own player's vitals, as the friends hear them -----------------------------------------------------------
	inline constexpr auto  VITALS_LEAST = std::chrono::milliseconds(250);  // no more often than this
	inline constexpr auto  VITALS_AGAIN = std::chrono::seconds(5);         // and again without a change, for who came since
	inline constexpr auto  VITALS_FRESH = std::chrono::seconds(12);        // one last heard longer ago counts for nothing
	inline constexpr float VITALS_STEP = 1.0f;

	struct Vitals
	{
		float health = 0.0f;
		bool  free = false;
	};

	struct Said
	{
		Vitals            what;
		Clock::time_point at{};
	};

	[[nodiscard]] inline bool SayVitals(const std::optional<Said>& a_last, const Vitals& a_now, Clock::time_point a_at)
	{
		if (!a_last) {
			return true;
		}
		const auto since = a_at - a_last->at;
		const bool changed = a_now.free != a_last->what.free || std::abs(a_now.health - a_last->what.health) >= VITALS_STEP;
		return since >= VITALS_AGAIN || (changed && since >= VITALS_LEAST);
	}

	// ---- The creature's question --------------------------------------------------------------------------------------
	// After a refusal the creature doesn't ask for that player again so soon: it would start the move over and over.
	inline constexpr auto REFUSED_FOR = std::chrono::seconds(5);

	struct Refusal
	{
		std::uint32_t     attacker = 0;  // form ids here
		std::uint32_t     victim = 0;
		Clock::time_point until{};
	};

	struct Victim
	{
		std::uint32_t id = 0;
		float         health = 0.0f;
	};

	// What the question is answered from. The engine asks on its job threads, so this is filled on the main thread and only
	// read by the question, which looks nothing up anywhere else.
	struct Board
	{
		std::vector<std::uint32_t> attackers;  // the creatures our game runs
		std::vector<Victim>        victims;    // the players a move may play on now
		std::vector<Refusal>       refusals;

		// The health a_attacker's blow must take from a_victim, nothing when no move may play on them.
		[[nodiscard]] std::optional<float> Ask(std::uint32_t a_attacker, std::uint32_t a_victim, Clock::time_point a_now) const
		{
			const auto victim = std::ranges::find(victims, a_victim, &Victim::id);
			if (victim == victims.end() || std::ranges::find(attackers, a_attacker) == attackers.end() ||
				std::ranges::any_of(refusals, [&](const Refusal& a_refusal) { return a_refusal.attacker == a_attacker && a_refusal.victim == a_victim && a_now < a_refusal.until; })) {
				return std::nullopt;
			}
			return victim->health;
		}
	};

	// ---- The hits beside the move ------------------------------------------------------------------------------------
	// Whether a creature's reported hit on our player is left out: only for the one whose kill move really plays on them now.
	[[nodiscard]] constexpr bool LeavesOut(bool a_itsKillMove, bool a_playing)
	{
		return a_itsKillMove && a_playing;
	}

	// ---- The kill ----------------------------------------------------------------------------------------------------
	// After the kill is done the engine begins the down in its own time; until then nothing else may take our player.
	inline constexpr auto DOWN_WITHIN = std::chrono::seconds(2);
	// A save that never says it is written holds a kill no longer than this.
	inline constexpr auto SAVE_WITHIN = std::chrono::seconds(10);

	class HeldKill
	{
	public:
		// The clip said "KillActor" for our player. One told twice, or right after the kill was done, is the same kill.
		void Note(Clock::time_point a_now)
		{
			if (!doneAt || a_now - *doneAt >= DOWN_WITHIN) {
				noted = true;
			}
		}

		// Every frame: whether to do the kill now. a_inPair: the pair still has our player. a_down: they are down or dead
		// already, by this kill or another blow, which leaves nothing to do.
		[[nodiscard]] bool Due(bool a_inPair, bool a_down, Clock::time_point a_now)
		{
			if (a_down) {
				noted = false;
				doneAt.reset();
				return false;
			}
			if (savingSince && a_now - *savingSince >= SAVE_WITHIN) {
				savingSince.reset();
			}
			if (!noted || a_inPair || savingSince) {
				return false;
			}
			noted = false;
			doneAt = a_now;
			return true;
		}

		// Between the clip's word and the down: no other pair begins on our player.
		[[nodiscard]] bool Busy(Clock::time_point a_now) const { return noted || (doneAt && a_now - *doneAt < DOWN_WITHIN); }

		// The save has our player standing; the kill is done once it is written.
		void BeforeSave(Clock::time_point a_now) { savingSince = a_now; }
		void AfterSave() { savingSince.reset(); }
		// A load, or the session left: the kill was another world's.
		void Forget() { *this = {}; }

	private:
		bool                             noted = false;
		std::optional<Clock::time_point> doneAt;
		std::optional<Clock::time_point> savingSince;
	};
}
