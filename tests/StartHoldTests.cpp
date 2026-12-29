// An NPC killed in a friend's game and needed alive here by a quest that starts at its place (src/game/StartHold.h): Quincy's
// Clint, whose gun only the quest gives him.

#include "Test.h"

#include "game/RemoteEdits.h"
#include "game/StartHold.h"

#include <chrono>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	using StartHold::Verdict;

	constexpr std::uint32_t QUINCY = 0x001D5BD8;  // DN109
	constexpr std::uint32_t CLINT = 0x0008AC7A;
	constexpr std::uint32_t CLINT_FLAGS = 0x280;  // Allow Disabled, Allow Reserved
	constexpr auto          LOOK = 100ms;

	// One player's game near Quincy. Its quest starts `startsAfter` in the place, if he stands as it does.
	struct Game
	{
		StartHold::Book                     book;
		std::chrono::steady_clock::duration startsAfter = 1s;
		std::chrono::steady_clock::duration inside{};
		bool                                willStart = true;
		bool                                loaded = false;
		bool                                inQuincy = false;
		bool                                told = false;   // the session has him dead
		bool                                alive = true;
		bool                                still = false;
		bool                                ran = false;
		bool                                hasGun = false;
		int                                 kills = 0;

		void Kill()
		{
			if (!alive || book.Holds(CLINT)) {
				return;
			}
			if (!book.GaveUp(CLINT) && RemoteEdits::KillWaitsForStart({ .flags = CLINT_FLAGS, .running = ran })) {
				book.Hold(CLINT, QUINCY);
				still = true;
				return;
			}
			alive = false;
			++kills;
		}

		void Look()
		{
			inside = inQuincy ? inside + LOOK : 0ms;
			if (willStart && !ran && alive && inside >= startsAfter) {
				ran = hasGun = true;
			}
			if (!told || !loaded) {
				if (book.Holds(CLINT)) {
					still = book.Judge(CLINT, { .here = loaded, .wanted = told }, LOOK) == Verdict::kHold;
				}
				return;
			}
			if (!book.Holds(CLINT)) {
				Kill();
				return;
			}
			const auto verdict = book.Judge(CLINT, { .here = alive, .wanted = told, .started = ran, .taken = ran, .inPlace = inQuincy }, LOOK);
			still = verdict == Verdict::kHold;
			if (verdict == Verdict::kStarted || verdict == Verdict::kNotStarted) {
				Kill();
			}
		}

		void Run(std::chrono::steady_clock::duration a_time)
		{
			for (auto t = 0ms; t < a_time; t += LOOK) {
				Look();
			}
		}
	};
}

TEST("start hold: Clint, killed in one game, still brings his quest and his gun to two, three and four, one joining late")
{
	for (std::size_t players = 2; players <= 4; ++players) {
		std::vector<Game> friends(players - 1);
		for (std::size_t i = 0; i < friends.size(); ++i) {
			auto&      game = friends[i];
			const bool late = i + 1 == friends.size();
			game.told = !late;  // the last one joins standing at the edge, and is told then
			game.loaded = true;
			game.Run(30s);  // near enough to load him, not yet in Quincy
			CHECK(game.alive);
			CHECK(game.still == !late);
			game.told = true;
			game.Run(1s);
			CHECK(game.still);
			game.inQuincy = true;
			game.Run(10s);
			CHECK(game.ran);
			CHECK(game.hasGun);
			CHECK(!game.alive);
			CHECK(!game.still);
			CHECK(game.kills == 1);
			game.Run(30s);
			CHECK(game.kills == 1);
		}
	}
}

TEST("start hold: fast travel puts the player in the place as he loads, and the quest still comes first")
{
	Game game;
	game.told = game.loaded = game.inQuincy = true;
	game.startsAfter = 3s;
	game.Run(2s);
	CHECK(game.still);
	game.Run(10s);
	CHECK(game.hasGun);
	CHECK(game.kills == 1);
}

TEST("start hold: a quest that doesn't start holds him ten seconds in the place, and not again")
{
	Game game;
	game.told = game.loaded = true;
	game.willStart = false;
	game.Run(60s);
	CHECK(game.still);
	game.inQuincy = true;
	game.Run(9s);
	CHECK(game.still);
	game.Run(2s);
	CHECK(!game.still);
	CHECK(game.kills == 1);
	CHECK(game.book.GaveUp(CLINT));
}

TEST("start hold: a player who leaves lets him go as he was, and he is held again as they come back")
{
	Game game;
	game.told = game.loaded = true;
	game.Run(5s);
	CHECK(game.still);
	game.loaded = false;
	game.Run(1s);
	CHECK(!game.still);
	CHECK(game.alive);
	game.loaded = true;
	game.Run(1s);
	CHECK(game.still);
	CHECK(game.kills == 0);
}

TEST("start hold: a pause is no time in the place, and one a quest never takes is killed after a while")
{
	StartHold::Book        book;
	const StartHold::Facts inside{ .here = true, .wanted = true, .inPlace = true };
	book.Hold(CLINT, QUINCY);
	CHECK(book.Judge(CLINT, inside, 10min) == Verdict::kHold);  // a menu open ten minutes
	CHECK(book.QuestOf(CLINT) == QUINCY);
	auto verdict = Verdict::kHold;
	auto time = 0ms;
	while (verdict == Verdict::kHold && time < 1min) {
		verdict = book.Judge(CLINT, { .here = true, .wanted = true, .started = true, .inPlace = true }, LOOK);
		time += LOOK;
	}
	CHECK(verdict == Verdict::kNotStarted);
	CHECK(time == StartHold::TAKE_WAIT);
	book.Clear();
	CHECK(!book.GaveUp(CLINT));
	// he is not to die here after all (our own story's character)
	book.Hold(CLINT, QUINCY);
	CHECK(book.Judge(CLINT, { .here = true, .inPlace = true }, LOOK) == Verdict::kLetGo);
	CHECK(book.Empty());
}

TEST("start hold: only what we changed on him is put back")
{
	const auto fresh = StartHold::ToStill(true, false, 2.0f);
	CHECK(fresh.aiOff && fresh.ghost);
	CHECK(2.0f - fresh.aggression == StartHold::NOT_HOSTILE);
	const auto already = StartHold::ToStill(false, true, StartHold::NOT_HOSTILE);
	CHECK(!already.Any());
}
