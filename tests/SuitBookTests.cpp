// Our player's own power armor, every suit of it (SuitBook.h): what the save keeps, which parked frames are taken for
// theirs, and whose pieces a frame of our world shows. Each test names what a player would see go wrong if it failed.

#include "Test.h"

#include "game/SuitBook.h"

using namespace SuitBook;

namespace
{
	constexpr Suit PLACED{ 0x0001A2B3, 0x0004B001 };
	constexpr Suit MADE{ 0xFF000F8B, 0x0004B002 };
}

TEST("suit book: every suit our player used is kept, each once, and not only the last")
{
	Book book;
	CHECK(book.Note(PLACED));
	CHECK(book.Note(MADE));
	CHECK(!book.Note(PLACED));
	CHECK(book.All().size() == 2);
	CHECK(book.Has(PLACED));
	CHECK(book.Has(MADE));
	CHECK(!book.Note({ 0, 1 }));
	CHECK(!book.Note({ 1, 0 }));
}

TEST("suit book: another frame under the id of one that is gone is not our player's until they use it")
{
	Book       book;
	const Suit other{ MADE.id, PLACED.base };
	book.Note(MADE);
	CHECK(!book.Has(other));
	CHECK(book.Note(other));
	CHECK(!book.Has(MADE));
	CHECK(book.All().size() == 1);
}

TEST("suit book: a full book lets the oldest go")
{
	Book book;
	for (std::uint32_t i = 0; i <= MAX; ++i) {
		CHECK(book.Note({ 0x1000 + i, 1 }));
	}
	CHECK(book.All().size() == MAX);
	CHECK(!book.Has({ 0x1000, 1 }));
	CHECK(book.Has({ 0x1000 + static_cast<std::uint32_t>(MAX), 1 }));
}

TEST("suit book: a save gives back what it was told, and a bad record gives nothing")
{
	CHECK(Encode({}).empty());
	const std::vector<Suit> suits{ PLACED, MADE };
	const auto              bytes = Encode(suits);
	CHECK(bytes.size() == 20);
	CHECK(Decode(bytes) == suits);
	for (std::size_t length = 0; length < bytes.size(); ++length) {
		CHECK(!Decode(std::span{ bytes }.first(length)));
	}
	auto longer = bytes;
	longer.push_back(0);
	CHECK(!Decode(longer));
	auto later = bytes;
	later[0] = 9;  // a version to come
	CHECK(!Decode(later));

	std::vector<Suit> many;
	for (std::uint32_t i = 0; i < MAX + 5; ++i) {
		many.push_back({ 0x1000 + i, 1 });
	}
	const auto full = Encode(many);
	CHECK(full.size() == MAX_RECORD);
	const auto back = Decode(full);
	REQUIRE(back);
	CHECK((back->front() == Suit{ 0x1005, 1 }));  // the newest are kept
}

TEST("suit book: a suit parked before the book was kept is ours only with pieces on it, at home, and never a copy")
{
	CHECK(MineByPlace({ .holdsItems = true, .ownSettlement = true }));
	CHECK(!MineByPlace({ .holdsItems = true, .ownSettlement = false }));  // a raider's in the wild
	CHECK(!MineByPlace({ .holdsItems = false, .ownSettlement = true }));  // a bare one an older version may have left
	CHECK(!MineByPlace({ .copy = true, .holdsItems = true, .ownSettlement = true }));
}

TEST("suit book: a frame shows a friend's pieces while their game runs it, and our own as soon as it does not")
{
	const LookFacts due{ .heard = true, .theirs = true, .here = true };
	CHECK(ChooseLook(due) == Look::kTheirs);

	auto shown = due;
	shown.shown = shown.drawn = true;
	CHECK(ChooseLook(shown) == Look::kLeave);  // nothing is drawn twice

	auto newer = shown;
	newer.shown = false;  // they changed a piece, or the engine drew ours again
	CHECK(ChooseLook(newer) == Look::kTheirs);

	auto left = shown;
	left.theirs = false;
	CHECK(ChooseLook(left) == Look::kOurs);

	auto used = shown;
	used.inUse = true;  // our player gets into it: what they get is what it holds here
	CHECK(ChooseLook(used) == Look::kOurs);

	auto usedBare = due;
	usedBare.inUse = true;
	CHECK(ChooseLook(usedBare) == Look::kLeave);

	auto away = shown;
	away.here = false;
	CHECK(ChooseLook(away) == Look::kLeave);
	CHECK(ChooseLook({ .here = true }) == Look::kLeave);
}
