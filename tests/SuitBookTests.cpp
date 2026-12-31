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

TEST("suit book: when a suit was used last is kept with it, only forward, and goes with it")
{
	Book book;
	book.Use(PLACED.id, 100);
	CHECK(book.UsedAt(PLACED.id) == 0);  // not in the book: nobody's use of it is kept
	book.Note(PLACED);
	CHECK(book.UsedAt(PLACED.id) == 0);  // a suit from before the times were kept
	book.Use(PLACED.id, 100);
	book.Use(PLACED.id, 90);  // the clock was set back
	CHECK(book.UsedAt(PLACED.id) == 100);
	book.Note({ PLACED.id, MADE.base });  // another frame under its id
	CHECK(book.UsedAt(PLACED.id) == 0);
	book.Use(PLACED.id, 200);
	book.Clear();
	CHECK(book.UsedAt(PLACED.id) == 0);
}

TEST("suit book: a suit written down for where it stands is no use known of it, also after a save, until they use it")
{
	SuitBook::Book       book;
	const SuitBook::Suit suit{ 0x000370E3, 0x0019DED9 };
	CHECK(!book.KnownUse(suit));
	book.Note(suit);
	CHECK(book.Has(suit));
	CHECK(!book.KnownUse(suit));
	SuitBook::Book loaded;
	for (const auto& one : book.All()) {
		loaded.Note(one);
	}
	CHECK(!loaded.KnownUse(suit));
	book.Use(suit.id, 1000);
	CHECK(book.KnownUse(suit));
	CHECK(!book.KnownUse({ suit.id, 0x00000001 }));  // another frame under its id
}

TEST("suit book: a full book forgets when the one it lets go was used")
{
	Book book;
	for (std::uint32_t i = 0; i < MAX; ++i) {
		book.Note({ 0x1000 + i, 1 });
		book.Use(0x1000 + i, 50 + i);
	}
	book.Note({ 0x9000, 1 });
	CHECK(book.UsedAt(0x1000) == 0);
	CHECK(book.UsedAt(0x1001) == 51);
	CHECK(TimesOf(book).size() == MAX - 1);  // the new one has none yet
}

TEST("suit book: a save gives back when each was used, and a bad record gives nothing")
{
	CHECK(EncodeTimes({}).empty());
	const std::vector<Time> times{ { PLACED.id, 1'800'000'000 }, { MADE.id, 5'000'000'000 } };
	const auto              bytes = EncodeTimes(times);
	CHECK(bytes.size() == 28);
	const auto back = DecodeTimes(bytes);
	REQUIRE(back);
	CHECK(*back == times);
	for (std::size_t length = 0; length < bytes.size(); ++length) {
		CHECK(!DecodeTimes(std::span{ bytes }.first(length)));
	}
	auto longer = bytes;
	longer.push_back(0);
	CHECK(!DecodeTimes(longer));
	auto later = bytes;
	later[0] = 9;
	CHECK(!DecodeTimes(later));

	std::vector<Time> many(MAX + 5, Time{ 1, 1 });
	CHECK(EncodeTimes(many).size() == MAX_TIMES_RECORD);
}
