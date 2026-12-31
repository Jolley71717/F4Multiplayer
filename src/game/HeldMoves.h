#pragma once

#include "game/StageRules.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>

// A friend's stage that moves the player counts as just done for StageRules::LIVE_FOR after it came, and only then are they
// offered to go along (StageRules::Verdict::kOffer). One that waits here first (a menu, a loading screen, a memory, the
// opening, a trap's cell, a faction near, a lock's release still to come) could pass that time unjudged, and was then left
// out without a word. Such a stage stays live for as long as it waits, while the move isn't over.
//
// The move is over once the friend who did it has left the place it took them to: the offer goes to where they are, and the
// stage's script would then take the player away from them, back to a step they are done with. No time limit: beside a friend
// who is still there the stage does what it did for them, however late, and its quest's later stages wait behind it. It is
// over too once the offer was made (it is made once) and once the friend has left the session (a player's id is never given
// out again). A load, a rejoin and a session's end forget them all: what comes after those is caught up, never live.
namespace HeldMoves
{
	using Clock = std::chrono::steady_clock;

	struct Place
	{
		std::uint32_t cell = 0;        // interior, 0 outside
		std::uint32_t worldspace = 0;  // 0 inside
		float         x = 0, y = 0;
	};

	// Outside, further than this from where the move took them is another place: two and a half cells, half of what the game
	// has loaded around a player (5 by 5 cells of 4096).
	inline constexpr float LEFT = 10240.0f;

	constexpr bool Same(const Place& a_one, const Place& a_two)
	{
		if (a_one.cell != a_two.cell || a_one.worldspace != a_two.worldspace) {
			return false;
		}
		const float dx = a_one.x - a_two.x;
		const float dy = a_one.y - a_two.y;
		return a_one.cell != 0 || dx * dx + dy * dy <= LEFT * LEFT;
	}

	struct Friend
	{
		bool                 here = true;  // in the session
		std::optional<Place> at;           // where they are, none while nothing is heard of them (their loading screen)
	};

	class Book
	{
	public:
		// A friend's live stage came, by quest << 16 | stage.
		void Came(std::uint64_t a_key, std::uint32_t a_playerId, Clock::time_point a_now) { moves[a_key] = { a_playerId, a_now, {}, false }; }
		// Offered, so what is left of it is the offer's own time.
		void Offered(std::uint64_t a_key) { moves.erase(a_key); }
		void Clear() { moves.clear(); }

		// Each poll, before any stage is judged. a_waits(key): it is still to be set here. a_friend(playerId) -> Friend.
		// a_stays(key, playerId): it is as live as when it came. a_over(key, playerId): it isn't from here on.
		// The place a move took its friend to is where they are LIVE_FOR after it came (the move, and their loading screen,
		// come after the stage does), or where they are first heard of after that.
		template <class Waits, class FriendOf, class Stays, class Over>
		void Tick(Clock::time_point a_now, Waits&& a_waits, FriendOf&& a_friend, Stays&& a_stays, Over&& a_over)
		{
			for (auto it = moves.begin(); it != moves.end();) {
				auto& [key, move] = *it;
				if (!a_waits(key)) {
					it = moves.erase(it);
					continue;
				}
				const Friend by = a_friend(move.playerId);
				if (!by.here || (move.settled && by.at && !Same(*move.place, *by.at))) {
					a_over(key, move.playerId);
					it = moves.erase(it);
					continue;
				}
				if (!move.settled && by.at) {
					move.place = by.at;
					move.settled = a_now - move.at >= StageRules::LIVE_FOR;
				}
				a_stays(key, move.playerId);
				++it;
			}
		}

	private:
		struct Move
		{
			std::uint32_t        playerId = 0;
			Clock::time_point    at{};
			std::optional<Place> place;
			bool                 settled = false;  // place is where the move took them
		};
		std::map<std::uint64_t, Move> moves;
	};
}
