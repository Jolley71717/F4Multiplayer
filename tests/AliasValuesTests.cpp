#include "Test.h"

#include "game/AliasValues.h"

#include <map>
#include <set>

// The value a script sets beside the alias of a built piece, in a friend's game that holds only a copy (src/game/AliasValues.h).
// The quest and the pieces are made up.

namespace
{
	using namespace AliasValues;

	using Ours = std::map<Alias, std::uint32_t>;

	constexpr std::uint32_t COPY = 0xFF00A001, OTHER_COPY = 0xFF00A002, OWN = 0xFF00B001;
	const Alias             DESK{ 0x0700080C, 3 }, BIKE{ 0x07004A7E, 2 };

	struct Game
	{
		std::set<Alias>                ready{ DESK };
		std::map<Alias, std::uint32_t> holds{ { DESK, COPY } };
		std::map<Alias, bool>          value;
		bool                           bound = true;  // the scripts are

		bool Ready(const Alias& a_alias) { return ready.contains(a_alias); }
		bool Set(const Alias& a_alias, bool a_on)
		{
			if (bound) {
				value[a_alias] = a_on;
			}
			return bound;
		}
		bool Others(const Alias& a_alias, std::uint32_t a_copy) { return holds[a_alias] != 0 && holds[a_alias] != a_copy; }
	};
}

TEST("alias values: on while the alias holds our copy, and back with it")
{
	Game game;
	Book book;
	book.Look(game, Ours{ { DESK, COPY } });
	CHECK(game.value[DESK]);
	game.holds[DESK] = 0;
	book.Look(game, Ours{});
	CHECK(!game.value[DESK]);
	CHECK(book.Idle());
}

TEST("alias values: a machine's waits for the stage of its being built, and an alias no row names has none")
{
	Game game;
	Book book;
	book.Look(game, Ours{ { BIKE, COPY } });
	CHECK(!game.value.contains(BIKE));
	CHECK(book.Idle());
	game.ready.insert(BIKE);
	book.Look(game, Ours{ { BIKE, COPY } });
	CHECK(game.value[BIKE]);
}

TEST("alias values: no save holds one, also when the alias keeps our copy through it, and it is on again after")
{
	Game       game;
	Book       book;
	const Ours ours{ { DESK, COPY } };
	book.Look(game, ours);
	book.BeforeSave(game);
	CHECK(!game.value[DESK]);
	book.Look(game, ours);
	CHECK(game.value[DESK]);
}

TEST("alias values: what a script of this game put in the alias keeps the value it set")
{
	Game game;
	Book book;
	book.Look(game, Ours{ { DESK, COPY } });
	game.holds[DESK] = OWN;
	book.Look(game, Ours{});
	CHECK(game.value[DESK]);
	CHECK(book.Idle());

	// The host's piece made anew: another copy, still ours.
	game.holds[DESK] = COPY;
	book.Look(game, Ours{ { DESK, COPY } });
	game.holds[DESK] = OTHER_COPY;
	book.Look(game, Ours{ { DESK, OTHER_COPY } });
	game.holds[DESK] = 0;
	book.Look(game, Ours{});
	CHECK(!game.value[DESK]);
}

TEST("alias values: one that can't be taken back now is asked again, and a load forgets them")
{
	Game game;
	Book book;
	book.Look(game, Ours{ { DESK, COPY } });
	game.holds[DESK] = 0;
	game.bound = false;
	book.Look(game, Ours{});
	CHECK(game.value[DESK]);
	CHECK(!book.Idle());
	game.bound = true;
	book.Look(game, Ours{});
	CHECK(!game.value[DESK]);

	book.Look(game, Ours{ { DESK, COPY } });
	book.Loaded();
	CHECK(book.Idle());
}
