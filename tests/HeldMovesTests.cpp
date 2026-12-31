#include "Test.h"

#include "game/HeldMoves.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <optional>
#include <vector>

using namespace std::chrono_literals;
using HeldMoves::Clock;
using HeldMoves::Place;
using StageRules::Verdict;

namespace
{
	constexpr std::uint64_t KEY = 0x000E9914ull << 16 | 5;  // DN070 5, into the treasure's cave
	constexpr std::uint32_t CAVE = 0x000BEEF1, OTHER_CAVE = 0x000BEEF2, COMMONWEALTH = 0x3C;
	constexpr auto          POLL = 500ms;

	Place Inside(std::uint32_t a_cell) { return { a_cell, 0, 0, 0 }; }
	Place Outside(float a_x) { return { 0, COMMONWEALTH, a_x, 0 }; }

	// The session: who is in it and where, none while they load.
	using Friends = std::map<std::uint32_t, std::optional<Place>>;

	// One player's game, as QuestSync runs a stage that waits: each poll the held moves are ticked, the live stages aged, and
	// the stage judged, unless the game is paused (a menu, a loading screen), when the queue judges nothing.
	struct Game
	{
		StageRules::Rule                 rule{ 0, 0x0E9914, 5, StageRules::kMoves, 20 };
		HeldMoves::Book                  moves;
		std::optional<Clock::time_point> liveAt;
		std::optional<Clock::time_point> offered;
		std::optional<Clock::time_point> warned;
		std::uint32_t                    doer = 0;
		bool                             waits = false;
		std::vector<Verdict>             said;  // each verdict once, as it changes

		void Comes(std::uint32_t a_doer, bool a_live, Clock::time_point a_now)
		{
			waits = true;
			doer = a_doer;
			if (a_live) {
				liveAt = a_now;
				moves.Came(KEY, a_doer, a_now);
			}
		}
		void Load()
		{
			waits = false;
			liveAt.reset();
			offered.reset();
			moves.Clear();
		}
		void Poll(Clock::time_point a_now, const Friends& a_friends, StageRules::Situation a_here, bool a_paused = false)
		{
			moves.Tick(
				a_now, [&](std::uint64_t) { return waits; },
				[&](std::uint32_t a_id) {
					const auto it = a_friends.find(a_id);
					return HeldMoves::Friend{ it != a_friends.end(), it != a_friends.end() ? it->second : std::nullopt };
				},
				[&](std::uint64_t, std::uint32_t) { liveAt = a_now; }, [&](std::uint64_t, std::uint32_t) { liveAt = a_now - StageRules::LIVE_FOR; });
			if (liveAt && a_now - *liveAt >= StageRules::LIVE_FOR) {
				liveAt.reset();
			}
			if (!waits || a_paused) {
				return;
			}
			a_here.live = liveAt.has_value();
			a_here.followable = (liveAt || offered) && a_friends.contains(doer);
			if (offered) {
				a_here.offered = a_now - *offered;
			}
			if (warned) {
				a_here.warned = a_now - *warned;
			}
			const auto verdict = StageRules::Judge(&rule, a_here);
			if (said.empty() || said.back() != verdict) {
				said.push_back(verdict);
			}
			if (verdict == Verdict::kOffer) {
				if (!offered) {
					offered = a_now;
					moves.Offered(KEY);
				}
				return;
			}
			offered.reset();
			if (verdict == Verdict::kWarn) {
				warned = a_now;
			}
			waits = verdict != Verdict::kSet && verdict != Verdict::kSkip && verdict != Verdict::kHostileOnly;
		}
		[[nodiscard]] bool Offers() const { return std::ranges::contains(said, Verdict::kOffer); }
	};

	const Clock::time_point START = Clock::time_point{} + 1h;
}

TEST("held moves: a friend's move held past 30 s by a menu, a memory, the opening, a trap, a faction near or a lock is still offered")
{
	struct Hold
	{
		StageRules::Situation here;
		bool                  paused;
		Verdict               waits;
	};
	const Hold holds[] = {
		{ {}, true, Verdict::kLater },  // the Pip-Boy, a menu, a loading screen: nothing is judged
		{ { .inMemory = true }, false, Verdict::kMemoryWaits },
		{ { .opening = true }, false, Verdict::kOpeningWaits },
		{ { .trapped = true }, false, Verdict::kTrapWaits },
		{ { .factionNear = true }, false, Verdict::kHostileWaits },
		{ { .releaseComing = false }, false, Verdict::kQuestWaits },
	};
	for (const auto& hold : holds) {
		for (const auto heldFor : { 5s, 29s, 31s, 40s, 600s }) {
			Game game;
			if (hold.here.factionNear) {
				game.rule.flags |= StageRules::kHostile;
			}
			const Friends friends{ { 1, Inside(CAVE) } };
			game.Comes(1, true, START);
			for (auto now = START; now < START + heldFor; now += POLL) {
				game.Poll(now, friends, hold.here, hold.paused);
			}
			CHECK(!game.Offers());
			if (!hold.paused) {
				CHECK(game.said == std::vector{ hold.waits });
			}
			game.Poll(START + heldFor, friends, {});
			CHECK(game.said.back() == Verdict::kOffer);
			// Taken up: set beside the friend, as if they had been there all along.
			game.Poll(START + heldFor + 20s, friends, { .nearFriend = true });
			CHECK(game.said.back() == Verdict::kSet);
		}
	}
}

TEST("held moves: a bridge held long is offered once, and not taken up it is warned of and set, never offered again")
{
	Game game;
	game.rule.flags |= StageRules::kBridge;
	const Friends friends{ { 1, Inside(CAVE) } };
	game.Comes(1, true, START);
	for (auto now = START; now < START + 5min; now += POLL) {
		game.Poll(now, friends, {}, now < START + 60s);
	}
	CHECK(game.said == (std::vector{ Verdict::kOffer, Verdict::kWarn, Verdict::kLater, Verdict::kSet }));
}

TEST("held moves: no offer for a move that is over, its friend gone on from where it took them or out of the session")
{
	struct Case
	{
		Place there, later;
		bool  offered;
	};
	const Case cases[] = {
		{ Inside(CAVE), Inside(CAVE), true },
		{ Inside(CAVE), Inside(OTHER_CAVE), false },
		{ Inside(CAVE), Outside(0), false },
		{ Outside(0), Outside(HeldMoves::LEFT), true },
		{ Outside(0), Outside(HeldMoves::LEFT + 1), false },
	};
	for (const auto& c : cases) {
		Game game;
		game.Comes(1, true, START);
		// The stage comes first, the move and its loading screen after it: where they stood before is not the place.
		for (auto now = START; now < START + 60s; now += POLL) {
			const auto at = now < START + 5s ? std::optional{ Outside(-90000) } : now < START + 35s ? std::nullopt : std::optional{ c.there };
			game.Poll(now, { { 1, at } }, {}, true);
		}
		game.Poll(START + 60s, { { 1, c.later } }, {});
		CHECK(game.Offers() == c.offered);
		CHECK(game.waits == c.offered);  // over: left out at once, as one caught up
	}
	// Gone on and back again later: over all the same.
	Game back;
	back.Comes(1, true, START);
	for (auto now = START; now < START + 3min; now += POLL) {
		back.Poll(now, { { 1, Inside(now < START + 60s || now > START + 2min ? CAVE : OTHER_CAVE) } }, {}, true);
	}
	back.Poll(START + 3min, { { 1, Inside(CAVE) } }, {});
	CHECK(!back.Offers());
	// Out of the session: a player who joins has an id of their own, so nobody is taken for the friend who left.
	Game left;
	left.Comes(1, true, START);
	for (auto now = START; now < START + 60s; now += POLL) {
		left.Poll(now, now < START + 40s ? Friends{ { 1, Inside(CAVE) } } : Friends{ { 4, Inside(CAVE) } }, {}, true);
	}
	left.Poll(START + 60s, { { 4, Inside(CAVE) } }, {});
	CHECK(!left.Offers());
}

TEST("held moves: with three players the held one and the free one are both offered to go with the one who did it, and one who joins late is not")
{
	Game held, free, late;
	// Player 1 did it. Player 2 is in the Pip-Boy for 40 s, player 3 is free, player 4 joins after 20 s and is told of the
	// stage as history.
	const auto friendsOf = [](std::uint32_t a_self, Clock::time_point a_now) {
		Friends all{ { 1, Inside(CAVE) }, { 2, Outside(0) }, { 3, Outside(500) } };
		if (a_now >= START + 20s) {
			all[4] = Outside(900);
		}
		all.erase(a_self);
		return all;
	};
	held.Comes(1, true, START);
	free.Comes(1, true, START);
	for (auto now = START; now <= START + 45s; now += POLL) {
		if (now == START + 20s) {
			late.Comes(1, false, now);
		}
		held.Poll(now, friendsOf(2, now), {}, now < START + 40s);
		free.Poll(now, friendsOf(3, now), {});
		late.Poll(now, friendsOf(4, now), {});
		CHECK(free.said == std::vector{ Verdict::kOffer });
		CHECK(held.Offers() == (now >= START + 40s));
	}
	CHECK(held.doer == 1);
	CHECK(late.said == std::vector{ Verdict::kSkip });
}

TEST("held moves: a load or a rejoin forgets them, and what comes after it is caught up, never offered")
{
	Game          game;
	const Friends friends{ { 1, Inside(CAVE) } };
	game.Comes(1, true, START);
	for (auto now = START; now < START + 40s; now += POLL) {
		game.Poll(now, friends, {}, true);
	}
	game.Load();
	game.Comes(1, false, START + 50s);
	game.Poll(START + 50s, friends, {});
	CHECK(game.said == std::vector{ Verdict::kSkip });
}
