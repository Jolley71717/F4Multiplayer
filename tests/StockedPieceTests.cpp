// What a container placed with its base's loot in it came with (game/StockedPiece.h): noted as the piece is asked of the host,
// taken out as it becomes our copy of the host's.

#include "Test.h"

#include "game/StockedPiece.h"

using StockedPiece::Items;

namespace
{
	constexpr std::uint32_t PIECE = 0xFF000800;
	constexpr std::uint32_t ROUNDS = 0x0001F276;
	constexpr std::uint32_t PISTOL = 0x00004822;
	constexpr std::uint32_t STIM = 0x00023736;
}

TEST("stocked piece: what it came with comes out, and what our player put in or took stays theirs")
{
	const Items came{ { ROUNDS, 16 }, { PISTOL, 1 } };
	CHECK((StockedPiece::ToTakeOut(came, came) == came));
	// Two stimpaks and four rounds put in: theirs.
	CHECK((StockedPiece::ToTakeOut(came, { { ROUNDS, 20 }, { PISTOL, 1 }, { STIM, 2 } }) == came));
	// The pistol and six rounds taken already: only the rest is there to come out.
	CHECK((StockedPiece::ToTakeOut(came, { { ROUNDS, 10 } }) == Items{ { ROUNDS, 10 } }));
	CHECK(StockedPiece::ToTakeOut(came, {}).empty());
	CHECK(StockedPiece::ToTakeOut({}, came).empty());
}

TEST("stocked piece: a piece is noted once, as it was placed, and what it came with is given once")
{
	StockedPiece::Book book;
	CHECK(book.Note(PIECE, 7, { { ROUNDS, 16 } }));
	CHECK(!book.Note(PIECE, 7, { { ROUNDS, 16 }, { STIM, 2 } }));  // asked again later: our player's stimpaks are in it by then
	CHECK((book.Take(PIECE, 7) == Items{ { ROUNDS, 16 } }));
	CHECK(book.Take(PIECE, 7).empty());
	CHECK(book.Size() == 0);
}

TEST("stocked piece: another piece under the same ID has none of the first one's")
{
	StockedPiece::Book book;
	REQUIRE(book.Note(PIECE, 7, { { ROUNDS, 16 } }));
	CHECK(book.Take(PIECE, 8).empty());
	REQUIRE(book.Note(PIECE, 7, { { ROUNDS, 16 } }));
	CHECK(book.Note(PIECE, 8, { { STIM, 1 } }));
	CHECK((book.Take(PIECE, 8) == Items{ { STIM, 1 } }));
}

TEST("stocked piece: past its room a piece isn't noted, and a load forgets all")
{
	StockedPiece::Book book;
	for (std::uint32_t i = 0; i < StockedPiece::MAX_PIECES; ++i) {
		REQUIRE(book.Note(PIECE + i, 7, { { ROUNDS, 1 } }));
	}
	CHECK(!book.Note(PIECE - 1, 7, { { ROUNDS, 1 } }));
	CHECK(book.Size() == StockedPiece::MAX_PIECES);
	book.Clear();
	CHECK(book.Size() == 0);
	CHECK(book.Take(PIECE, 7).empty());
}
