// Where the gifts of a session lie, as a player alone is told of them (src/game/GiftNotes.h).
#include "Test.h"

#include "game/GiftNotes.h"

namespace
{
	constexpr std::uint64_t WORLD = 0x1111222233334444;
	constexpr std::uint64_t OTHER = 0x5555666677778888;

	std::map<std::uint32_t, Protocol::DroppedItem> Lying(std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> a_holders)
	{
		std::map<std::uint32_t, Protocol::DroppedItem> out;
		for (const auto& [holder, builder] : a_holders) {
			Protocol::DroppedItem drop;
			drop.holder = holder;
			drop.holderBuilder = builder;
			out[static_cast<std::uint32_t>(out.size() + 1)] = drop;
		}
		return out;
	}
}

TEST("gift notes: a plugin's containers and our own built ones are places of our world, a friend's piece and loose drops are not")
{
	const auto places = GiftNotes::PlacesOf(Lying({ { 0xA8826, 0 }, { 0xA8826, 0 }, { 0xFF000801, 2 }, { 0xFF000802, 3 }, { 0, 0 } }), 2);
	CHECK((places == GiftNotes::Places{ { 0xA8826, 2 }, { 0xFF000801, 1 } }));
}

TEST("gift notes: a container says what lies in it to its own character alone, and nothing once all is taken")
{
	GiftNotes::Book book;
	CHECK(book.Empty());
	CHECK(!book.Note(WORLD, 1, {}));  // nothing lies anywhere: nothing to write
	CHECK(book.Note(WORLD, 1, { { 0xA8826, 2 } }));
	CHECK(!book.Note(WORLD, 1, { { 0xA8826, 2 } }));  // as it was
	CHECK(book.Note(WORLD, 2, { { 0xA8826, 1 }, { 0x250FE, 4 } }));
	CHECK(book.In(WORLD, 0xA8826) == 3);  // two sessions of one character
	CHECK(book.In(OTHER, 0xA8826) == 0);
	CHECK(book.In(WORLD, 0x1234) == 0);
	CHECK(book.Note(WORLD, 1, {}));
	CHECK(book.In(WORLD, 0xA8826) == 1);
	CHECK(book.Note(WORLD, 2, {}));
	CHECK(book.Empty());
}

TEST("gift notes: the file reads back as written, and one cut off, edited or another's reads as what is whole in it")
{
	GiftNotes::Book book;
	book.Note(WORLD, 1, { { 0xA8826, 2 } });
	book.Note(OTHER, 7, { { 0x250FE, 40 }, { 0xFF000801, 1 } });
	const auto text = book.Text();
	const auto read = GiftNotes::Book::Parse(text);
	CHECK(read.Text() == text);
	CHECK(read.In(OTHER, 0x250FE) == 40);
	CHECK(GiftNotes::Book::Parse("").Empty());
	CHECK(GiftNotes::Book::Parse("something else\n" + text.substr(text.find('\n') + 1)).Empty());
	for (std::size_t n = 0; n < text.size(); ++n) {
		CHECK(GiftNotes::Book::Parse(text.substr(0, n)).In(WORLD, 0x250FE) == 0);  // no crash, no other character's
	}
	const auto odd = GiftNotes::Book::Parse(std::string{ GiftNotes::HEADER } + "\n000A8826 2\nsession zz 1\n000A8826 2\nsession 1 1\nnonsense\n00000000 5\n000A8826 0\n000250FE 3\n");
	CHECK(odd.In(1, 0x250FE) == 3);
	CHECK(odd.In(1, 0xA8826) == 0);
}

TEST("gift notes: the book keeps the sessions played last")
{
	GiftNotes::Book book;
	for (std::uint64_t session = 1; session <= GiftNotes::MAX_SESSIONS + 1; ++session) {
		book.Note(WORLD, session, { { static_cast<std::uint32_t>(session), 1 } });
	}
	CHECK(book.In(WORLD, 1) == 0);
	CHECK(book.In(WORLD, 2) == 1);
	CHECK(book.In(WORLD, static_cast<std::uint32_t>(GiftNotes::MAX_SESSIONS + 1)) == 1);
}
