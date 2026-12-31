#include "Test.h"

#include "AliasPieces.h"
#include "game/AliasFills.h"

#include <map>
#include <set>
#include <vector>

// The host's built pieces in a quest's aliases, as the host's game tells them (common/AliasPieces.h) and as a friend's game
// follows with its own copies (src/game/AliasFills.h). The quests and pieces are made up.

namespace
{
	using namespace AliasFills;
	using Protocol::AliasPiece;

	constexpr std::uint32_t QUEST = 0x07000800, ALIAS = 5, HOST = 1, BIKE = 0xFF000801, OTHER_BIKE = 0xFF000802, COPY = 0xFF00A001, OTHER_COPY = 0xFF00A002, OWN = 0xFF00B001;
	const Alias             AT{ QUEST, ALIAS };
	const AliasPiece        TOLD{ QUEST, ALIAS, HOST, BIKE };

	struct Game
	{
		std::map<Alias, Holds>         aliases{ { AT, { Holds::What::kNothing, 0, true } } };
		std::map<Piece, std::uint32_t> copies{ { { HOST, BIKE }, COPY } };
		std::set<std::uint32_t>        standing{ COPY };
		bool                           open = true;  // the quest neither starts nor stops
		int                            fills = 0, empties = 0;

		Holds Look(const Alias& a_alias)
		{
			const auto it = aliases.find(a_alias);
			return it == aliases.end() ? Holds{} : it->second;
		}
		std::uint32_t CopyOf(const Piece& a_piece)
		{
			const auto it = copies.find(a_piece);
			return it == copies.end() ? 0 : it->second;
		}
		bool Stands(std::uint32_t a_copy) { return standing.contains(a_copy); }
		bool Fill(const Alias& a_alias, std::uint32_t a_ref)
		{
			if (open) {
				++fills;
				Put(a_ref, a_alias);
			}
			return open;
		}
		bool Empty(const Alias& a_alias)
		{
			if (open) {
				++empties;
				Put(0, a_alias);
			}
			return open;
		}
		void Put(std::uint32_t a_ref, const Alias& a_alias = AT)
		{
			auto& holds = aliases.at(a_alias);
			holds.ref = a_ref;
			holds.what = a_ref ? Holds::What::kRef : Holds::What::kNothing;
		}
		[[nodiscard]] std::uint32_t Has() const { return aliases.at(AT).ref; }
	};
}

TEST("alias pieces: the host tells an alias as it takes a piece, takes another and lets go, and nothing twice")
{
	AliasPieces::Reporter reporter;
	const std::vector     first{ TOLD };
	CHECK(reporter.Round({ { AT, { HOST, BIKE } } }) == first);
	CHECK(reporter.Round({ { AT, { HOST, BIKE } } }).empty());
	const std::vector other{ AliasPiece{ QUEST, ALIAS, HOST, OTHER_BIKE } };
	CHECK(reporter.Round({ { AT, { HOST, OTHER_BIKE } } }) == other);
	const std::vector empty{ AliasPiece{ QUEST, ALIAS } };
	CHECK(reporter.Round({}) == empty);
	CHECK(reporter.Round({}).empty());
	reporter.Round({ { AT, { HOST, BIKE } } });
	CHECK(reporter.Forget());
	CHECK(reporter.Round({ { AT, { HOST, BIKE } } }) == first);  // a server started again has none of it
}

TEST("alias pieces: who joins is told each alias's last piece, and none whose piece is gone")
{
	AliasPieces::Book book;
	CHECK(book.Take(TOLD));
	CHECK(!book.Take(TOLD));
	CHECK(book.Take({ QUEST, ALIAS + 1, HOST, OTHER_BIKE }));
	CHECK(book.All().size() == 2);
	const std::vector gone{ AliasPiece{ QUEST, ALIAS } };
	CHECK(book.Gone({ HOST, BIKE }) == gone);
	CHECK(book.All().size() == 1);
	CHECK(!book.Take({ QUEST, ALIAS }));
	CHECK(book.Take({}));  // the host left
	CHECK(book.All().empty());
	for (std::uint32_t i = 0; i < AliasPieces::MAX_TOLD; ++i) {
		CHECK(book.Take({ QUEST, i, HOST, BIKE }));
	}
	CHECK(!book.Take({ QUEST, 9999, HOST, BIKE }));
	CHECK(book.Take({ QUEST, 3, HOST, OTHER_BIKE }));  // one that is kept can still change
}

TEST("alias fills: filled once the copy stands, and again when a script here emptied it")
{
	Game   game;
	Keeper keeper;
	game.standing.clear();
	keeper.Told(TOLD);
	keeper.Look(game, true);
	CHECK(game.Has() == 0);
	game.standing = { COPY };
	keeper.Look(game, false);  // the hooks that keep the host's stage from running here aren't in
	CHECK(game.Has() == 0);
	keeper.Look(game, true);
	CHECK(game.Has() == COPY);
	keeper.Look(game, true);
	CHECK(game.fills == 1);
	game.Put(0);  // this player's own piece was taken over as the host's: its going, for this game's scripts, emptied the alias
	keeper.Look(game, true);
	CHECK(game.Has() == COPY);
	game.aliases.at(AT) = { Holds::What::kGone, 0xFF00C001, true };
	keeper.Look(game, true);
	CHECK(game.Has() == COPY);
}

TEST("alias fills: what this player's own save has there stays, whatever the host tells or takes back")
{
	Game   game;
	Keeper keeper;
	game.Put(OWN);
	keeper.Told(TOLD);
	keeper.Look(game, true);
	keeper.BeforeSave(game);
	keeper.Told({ QUEST, ALIAS });
	keeper.Look(game, true);
	keeper.Goes(game, COPY);
	keeper.Left(game);
	CHECK(game.Has() == OWN);
	CHECK(game.fills == 0);
	CHECK(game.empties == 0);

	// ... also what a script here put over our copy
	Game   later;
	Keeper follows;
	follows.Told(TOLD);
	follows.Look(later, true);
	later.Put(OWN);
	follows.Goes(later, COPY);
	follows.Left(later);
	CHECK(later.Has() == OWN);
}

TEST("alias fills: emptied when the host's lets go, when the copy goes and when the session ends")
{
	{
		Game   game;
		Keeper keeper;
		keeper.Told(TOLD);
		keeper.Look(game, true);
		keeper.Told({ QUEST, ALIAS });
		keeper.Look(game, true);
		CHECK(game.Has() == 0);
	}
	{
		Game   game;
		Keeper keeper;
		keeper.Told(TOLD);
		keeper.Look(game, true);
		keeper.Goes(game, COPY);  // before it is deleted
		CHECK(game.Has() == 0);
	}
	{
		Game   game;
		Keeper keeper;
		keeper.Told(TOLD);
		keeper.Look(game, true);
		game.open = false;  // its quest starts or stops just now
		keeper.Left(game);
		CHECK(game.Has() == COPY);
		CHECK(!keeper.Idle());
		game.open = true;
		keeper.Look(game, false);
		CHECK(game.Has() == 0);
		CHECK(keeper.Idle());
	}
	{
		// another piece of the host's in the same alias: the old copy out, the new one in
		Game   game;
		Keeper keeper;
		game.copies[{ HOST, OTHER_BIKE }] = OTHER_COPY;
		game.standing.insert(OTHER_COPY);
		keeper.Told(TOLD);
		keeper.Look(game, true);
		keeper.Told({ QUEST, ALIAS, HOST, OTHER_BIKE });
		keeper.Look(game, true);
		CHECK(game.Has() == OTHER_COPY);
		// ... and back, while the quest starts or stops: ours all the same, until it can be taken out
		game.open = false;
		keeper.Told(TOLD);
		keeper.Look(game, true);
		CHECK(game.Has() == OTHER_COPY);
		CHECK(keeper.Ours().at(AT) == OTHER_COPY);
		game.open = true;
		keeper.Look(game, true);
		CHECK(game.Has() == COPY);
	}
	{
		// a script of this game holds the copy, from when the piece was this player's
		Game   game;
		Keeper keeper;
		game.Put(COPY);
		keeper.Told(TOLD);
		keeper.Look(game, true);
		CHECK(game.fills == 0);
		keeper.Left(game);
		CHECK(game.Has() == 0);
	}
}

TEST("alias fills: a save holds none of our copies, and one that does all the same is cleared after its load")
{
	Game   game;
	Keeper keeper;
	keeper.Told(TOLD);
	keeper.Look(game, true);
	const std::vector ours{ Saved{ QUEST, ALIAS, COPY } };
	CHECK(keeper.BeforeSave(game) == ours);
	CHECK(game.Has() == 0);
	keeper.Look(game, true);
	CHECK(game.Has() == COPY);  // back after it

	game.open = false;
	const auto held = keeper.BeforeSave(game);
	CHECK(held == ours);
	CHECK(game.Has() == COPY);
	const auto read = Decode(Encode(held));
	REQUIRE(read);

	Game loaded;
	loaded.Put(COPY);
	loaded.open = false;
	Keeper after;
	after.Loaded(*read);
	after.Look(loaded, false);
	CHECK(loaded.Has() == COPY);
	CHECK(after.BeforeSave(loaded) == ours);  // saved again before it could be: the next record names it too
	loaded.open = true;
	after.Goes(loaded, COPY);  // the copy the save held is removed: out of the alias first
	CHECK(loaded.Has() == 0);
	CHECK(after.Idle());

	Game own;
	own.Put(OWN);
	Keeper other;
	other.Loaded(*read);
	other.Look(own, false);
	CHECK(own.Has() == OWN);
	CHECK(other.Idle());
}

TEST("alias fills: an alias the game can't leave empty is never filled")
{
	Game   game;
	Keeper keeper;
	game.aliases.at(AT).optional = false;
	keeper.Told(TOLD);
	keeper.Look(game, true);
	CHECK(game.fills == 0);
	CHECK(keeper.Never().contains(AT));
}

TEST("alias fills: a record that isn't whole, or names what no copy can be, is refused")
{
	const std::vector saved{ Saved{ QUEST, ALIAS, COPY }, Saved{ QUEST, ALIAS + 1, OTHER_COPY } };
	auto              bytes = Encode(saved);
	CHECK(Decode(bytes) == saved);
	CHECK(Encode({}).empty());
	CHECK(!Decode(std::span{ bytes }.first(bytes.size() - 1)));
	auto wrong = bytes;
	wrong[0] = 9;
	CHECK(!Decode(wrong));
	const std::vector plugins{ Saved{ QUEST, ALIAS, 0x00012345 } };
	CHECK(!Decode(Encode(plugins)));
}
