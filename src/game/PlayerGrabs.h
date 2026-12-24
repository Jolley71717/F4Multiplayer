#pragma once

#include "game/KillMoves.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// A creature's grab or throw on a player: a paired animation whose attacker is an NPC and whose victim is, in the game that
// runs the NPC, a friend's stand-in. The engine picks these by itself (a Deathclaw's grab and throw wants any human that
// isn't the player), so its runner saw the friend grabbed and thrown while the friend, in their own game, only took a hit.
// Now the runner's game says so (Protocol::PlayerGrab), the friend's own game plays the pair on its copy of the attacker and
// the real player, and everyone else on their two copies.
//
// The pair does no damage of its own in the engine: the attacker's clip sends "HitFrame", and that makes an ordinary melee
// swing at its partner (+DFCD90, ID 2235282; +CD5110, ID 2231149). In the runner's game it lands on the stand-in and is
// reported as any hit (RealHits); in the friend's game the copy's swing takes nothing (a copy's damage is multiplied by
// zero) and the reported hit counts. So nothing is dropped and nothing added: a grab that can't be played is a hit as before.
//
// A player in a pair has no control (StuckSyncAnim.h: the mark keeps all input from them), so every way a grab can be left
// over ends it here: the runner's word, the attacker dead, gone or run by someone else, the runner gone or loading, no
// start, too long. The rules only, free of the game, so they are tested; GrabSync.cpp plays them.
namespace PlayerGrabs
{
	using Clock = KillMoves::Clock;

	// The runner's pair ended by itself: the friend's, a moment behind it, may play on this long.
	inline constexpr auto RUN_ON = std::chrono::milliseconds(1500);
	// Our own player is grabbed again only this long after a grab ended, whatever another game says: a changed game must not
	// keep a player from moving.
	inline constexpr auto BETWEEN = std::chrono::seconds(3);

	// How the runner's pair is over, as the message says it.
	enum class Over : std::uint8_t
	{
		kNot,     // it begins
		kItself,  // it played to its end
		kCut,     // it was broken off
	};

	// Whether our own player can be grabbed now; anything on, and the hit counts alone.
	struct Player
	{
		bool inWorld = true;
		bool dead = false;
		bool down = false;
		bool opening = false;     // Vault 111 before Out of Time
		bool paused = false;      // a menu that stops the game
		bool vats = false;
		bool talking = false;
		bool furniture = false;   // sitting, lying, working, or on the way in or out
		bool powerArmor = false;  // its own grabs, not seen in a game yet
		bool killed = false;      // a kill move's kill is waiting, or the down it brings (KillPairs::HeldKill)
		std::optional<Clock::duration> sinceLast;  // since the last grab ended
	};

	[[nodiscard]] constexpr const char* WhyNot(const Player& a_player)
	{
		return !a_player.inWorld                                        ? "we are not in the world" :
		       a_player.dead || a_player.down                           ? "we are down" :
		       a_player.killed                                          ? "a kill move has just been played on us" :
		       a_player.opening                                         ? "we are in the game's opening" :
		       a_player.paused                                          ? "our game is paused" :
		       a_player.vats                                            ? "we are in VATS" :
		       a_player.talking                                         ? "we are in a conversation" :
		       a_player.furniture                                       ? "we use furniture" :
		       a_player.powerArmor                                      ? "we are in power armor" :
		       a_player.sinceLast && *a_player.sinceLast < BETWEEN ? "the last grab just ended" :
		                                                                  nullptr;
	}

	// A friend's grab as it plays here.
	struct Playing
	{
		KillMoves::Replay                replay;
		Over                             over = Over::kNot;  // the runner's word
		std::optional<Clock::time_point> overAt;
	};

	// What this frame shows.
	struct Now
	{
		bool marked = false;          // either of the two carries the pair's mark
		bool attackerThere = true;    // our copy of it is loaded and alive
		bool victimThere = true;
		bool sameRunner = true;       // the game that said so still runs the attacker
		bool runnerThere = true;      // and is in the session, not loading
		bool stopped = false;         // the runner's own pair (Watch): a clip of one of the two has said that it is over
	};

	enum class Step : std::uint8_t
	{
		kPlay,   // go on
		kLetGo,  // it is over on its own (or never began): the copies go back to their runners
		kBreak,  // end the pair now, on both, then let go
	};

	[[nodiscard]] inline Step Next(Playing& a_grab, const Now& a_now, Clock::time_point a_at)
	{
		const auto step = KillMoves::Next(a_grab.replay, a_now.marked, a_at);
		const bool cut = a_grab.over == Over::kCut || !a_now.attackerThere || !a_now.victimThere || !a_now.sameRunner || !a_now.runnerThere;
		// Broken off before its mark came, too: the engine may be about to start it.
		if (cut) {
			return step == KillMoves::Step::kEnded ? Step::kLetGo : Step::kBreak;
		}
		if (step == KillMoves::Step::kEnded) {
			return Step::kLetGo;
		}
		if (step != KillMoves::Step::kWait) {
			return Step::kBreak;  // never began, or too long
		}
		return a_grab.over == Over::kItself && a_grab.overAt && a_at - *a_grab.overAt >= RUN_ON ? Step::kBreak : Step::kPlay;
	}

	// The runner's own pair on a stand-in: still on, or over and how. Cut when one of the two is no longer there, dead, or no
	// longer ours to run, when it never showed its mark, or ran past any pair's length. The engine also takes the mark off
	// when it finds no paired clip playing on an actor any more, as when something else moved it out of the animation (a
	// Deathclaw let go from its restraint: 150 ms after the start, no blow). Only a pair whose clip said "PairedStop" played
	// to its end; any other is cut, so the friend isn't thrown by a grab that never happened.
	[[nodiscard]] inline Over Watch(KillMoves::Replay& a_replay, const Now& a_now, Clock::time_point a_at)
	{
		const auto step = KillMoves::Next(a_replay, a_now.marked, a_at);
		if (!a_now.attackerThere || !a_now.victimThere || !a_now.sameRunner) {
			return Over::kCut;
		}
		return step == KillMoves::Step::kWait ? Over::kNot : step == KillMoves::Step::kEnded && a_now.stopped ? Over::kItself : Over::kCut;
	}

	// The runner's own player grabbed: the friends' copies play the third-person move. A first-person one has its partner
	// beside it, under the same parent and with the same event but for this one part. Empty for a move that isn't
	// first-person, which the friends play as it is. One without a partner isn't shared: the engine refuses it on a stand-in.
	[[nodiscard]] inline std::string ThirdPersonEvent(std::string_view a_event)
	{
		constexpr std::string_view FIRST = "1stP";
		constexpr std::string_view THIRD = "3rdP";
		const auto                 at = a_event.find(FIRST);
		if (at == std::string_view::npos) {
			return {};
		}
		std::string out{ a_event };
		out.replace(at, FIRST.size(), THIRD);
		return out;
	}

	// After a grab of our own player: the pair's mark, which takes all input from them, must be gone. It may go a frame or two
	// after the end. Seen off once, all is well, and a later mark is another animation's; on without a break until CHECK_FOR
	// has passed, it was left over.
	inline constexpr auto CHECK_FOR = std::chrono::milliseconds(500);

	enum class Left : std::uint8_t
	{
		kFine,
		kWait,
		kStuck,
	};

	[[nodiscard]] constexpr Left After(bool a_marked, Clock::duration a_sinceEnd)
	{
		return !a_marked ? Left::kFine : a_sinceEnd < CHECK_FOR ? Left::kWait : Left::kStuck;
	}

	// Which grab an "over" is for: the runner numbers its grabs, so a late one never ends a newer one.
	struct Name
	{
		std::uint32_t runner = 0;
		std::uint32_t number = 0;
		friend constexpr bool operator==(const Name&, const Name&) = default;
	};
}
