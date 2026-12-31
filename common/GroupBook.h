#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// The whole group down (docs/DESIGN.md, "The whole group down"): the server's book. A player brought down waits for a
// friend's help; with everybody down nobody can help, and each would die and load an old save of their own. The book sees
// that, and says where each one starts again: no death, no load, no save.
//
// - Down here is waiting for help by the server's own record (PlayerStatus::downed) with a word on where they lie and the
//   safe spot their game knows (kGroupDown). One who is down with no such word has used up their new starts: they count as
//   able to help, so nothing happens for anybody and each game ends its own down (DownRules::Self).
// - All must be down for HOLD: a help or a get-up may be on its way. Not once one of them has LAST left: they would die
//   meanwhile, and the others start again without them.
// - The dead cannot help either: a real death, its game's own load to come. They are not started again; once that load runs
//   they are on a loading screen (below), and their first word after it has them up.
// - Somebody up who is in a menu, on a loading screen or still coming in may yet help. They are waited for until a downed
//   player has LAST left; then the downed ones start again, and the others are left alone.
// - Two players at least must be in the world: one who plays alone dies as the game has it.
// - Nobody is taken out of the interior or the worldspace they fell in, nor far: another's spot counts only within ANOTHERS of
//   where a player lies, as it was found safe in the other's game alone. Those near each other share one; a spot on the
//   inner side of something that shut behind its player (shut) goes before any other, as whoever is moved there can go on
//   from it, and one who has such a spot of their own is moved to another's only when it is near theirs.
//
// - A start names the down it is for (GroupDown::number, as their game's offer did), so one that comes late never touches
//   the next down.
//
// Free of the game and of the transports: tests/GroupDownTests.cpp. SkyrimCoop's GroupBook, with our own statuses.
class GroupBook
{
public:
	using Clock = std::chrono::steady_clock;
	using Word = Protocol::GroupDown;

	static constexpr auto        HOLD = std::chrono::seconds(3);
	static constexpr auto        LAST = std::chrono::seconds(5);
	static constexpr std::size_t LEAST = 2;       // players in the world
	static constexpr float       FAR_ENOUGH = 3000.0f;  // from where anybody lies: further is no better
	static constexpr float       ANOTHERS = 2 * FAR_ENOUGH;  // another's spot this far from where a player lies is none for them
	static constexpr float       SAME_ROOM = 4000.0f;   // two spots behind shut gates this near are taken for one place

	// A player as the server knows them now.
	struct Seen
	{
		std::uint32_t player = 0;
		bool          inWorld = false;  // has been in the world since they came in
		bool          away = false;     // in a menu that stops their game, on a loading screen, or not in the world yet
		bool          dead = false;     // and no load of theirs runs yet
		bool          waiting = false;  // down, waiting for help
		std::chrono::seconds left{};    // of that wait
	};

	struct Start
	{
		std::uint32_t player = 0;
		Word          word;  // kStart
		bool operator==(const Start&) const = default;
	};

	// Their game's word (kOffer). The newest counts, and only while they wait for help: it may come before the status that
	// says they are down.
	void Offer(std::uint32_t a_player, const Word& a_word) { offers[a_player] = a_word; }
	// Up, getting up, gone, or in a load.
	void Up(std::uint32_t a_player) { offers.erase(a_player); }
	void Clear()
	{
		offers.clear();
		since.reset();
	}

	// Once a loop: who starts again now, and where.
	[[nodiscard]] std::vector<Start> Tick(const std::vector<Seen>& a_players, Clock::time_point a_now)
	{
		std::vector<const Seen*> down;
		std::size_t              inWorld = 0;
		bool                     able = false;
		bool                     away = false;
		bool                     last = false;
		for (const auto& one : a_players) {
			inWorld += one.inWorld || one.waiting ? 1 : 0;
			if (one.waiting && offers.contains(one.player)) {
				down.push_back(&one);
				last = last || one.left <= LAST;
			} else if (one.dead && !one.waiting) {
				continue;
			} else if (one.away && !one.waiting) {
				away = true;
			} else {
				able = true;
			}
		}
		if (able || down.empty() || inWorld < LEAST) {
			since.reset();
			return {};
		}
		if (!since) {
			since = a_now;
		}
		if ((a_now - *since < HOLD || away) && !last) {
			return {};
		}
		since.reset();
		std::vector<Start> starts;
		for (const auto* one : down) {
			starts.push_back({ one->player, SpotFor(one->player, down) });
		}
		for (const auto& start : starts) {
			offers.erase(start.player);
		}
		return starts;
	}

private:
	static bool SamePlace(const Word& a_a, const Word& a_b) { return a_a.cell == a_b.cell && a_a.worldspace == a_b.worldspace; }

	static float Between(const Protocol::GroupPoint& a_a, const Protocol::GroupPoint& a_b)
	{
		return std::hypot(a_a.x - a_b.x, a_a.y - a_b.y, a_a.z - a_b.z);
	}

	[[nodiscard]] Word SpotFor(std::uint32_t a_player, const std::vector<const Seen*>& a_down) const
	{
		const auto& own = offers.at(a_player);
		const Word* best = nullptr;
		float       bestAway = 0.0f;
		// A place the session has no name for (both 0) is nobody else's.
		const bool shared = own.cell != 0 || own.worldspace != 0;
		for (const auto* one : a_down) {
			const auto& offer = offers.at(one->player);
			if (!offer.spot || (one->player != a_player && !(shared && SamePlace(own, offer) && Between(offer.at, own.lies) <= ANOTHERS))) {
				continue;
			}
			float away = FAR_ENOUGH;
			for (const auto* other : a_down) {
				if (const auto& lies = offers.at(other->player); shared && SamePlace(own, lies)) {
					away = (std::min)(away, Between(offer.at, lies.lies));
				}
			}
			if (!best || (offer.shut != best->shut ? offer.shut : away > bestAway)) {
				best = &offer;
				bestAway = away;
			}
		}
		// Behind a shut gate of their own: another's spot only when it is by theirs.
		if (own.shut && best != &own) {
			if (!own.spot) {
				best = best && best->shut && Between(best->at, own.lies) <= SAME_ROOM ? best : nullptr;
			} else if (!best->shut || Between(best->at, own.at) > SAME_ROOM) {
				best = &own;
			}
		}
		Word word{ .kind = Word::kStart, .number = own.number, .cell = own.cell, .worldspace = own.worldspace };
		if (best) {
			word.spot = true;
			word.at = best->at;
			word.heading = best->heading;
		}
		return word;
	}

	std::map<std::uint32_t, Word>    offers;
	std::optional<Clock::time_point> since;  // nobody able to help
};
