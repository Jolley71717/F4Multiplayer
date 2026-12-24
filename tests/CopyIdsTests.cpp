// Which references are our copies of friends' pieces, as their IDs are used again (src/game/CopyIds.h).

#include "Test.h"

#include "game/CopyIds.h"

namespace
{
	constexpr std::uint32_t ID = 0xFF001234;
	constexpr std::uint32_t FIRST = 0x00100007;  // the handles of the references that have the ID, one after the other
	constexpr std::uint32_t SECOND = 0x00200007;
	constexpr std::uint32_t THIRD = 0x00300007;
	constexpr std::uint32_t BARREL = 0x000AAAAA;  // bases
	constexpr std::uint32_t CHAIR = 0x000BBBBB;
}

TEST("copy ids: a copy our own game deleted is no copy any more for whatever has its ID next, the same object or not")
{
	CopyIds::Book book;
	CHECK(!book.Is(ID, { FIRST, BARREL }));
	CHECK(!book.Note(ID, { FIRST, BARREL }));
	CHECK(book.Is(ID, { FIRST, BARREL }));
	CHECK(!book.Is(ID, { SECOND, CHAIR }));  // even with nobody having seen it go
	book.Gone(ID, FIRST);
	CHECK(book.Is(ID, { FIRST, BARREL }));  // the deleted one itself, while it is still there: never a piece of ours
	CHECK(!book.Is(ID, { SECOND, BARREL }));
	CHECK(!book.Is(ID, { SECOND, CHAIR }));
}

TEST("copy ids: a copy whose cell unloaded and loaded again is a copy at once, and by its new handle once it is found")
{
	CopyIds::Book book;
	book.Note(ID, { FIRST, BARREL });
	CHECK(book.Has(ID));
	CHECK(book.Is(ID, { SECOND, BARREL }));  // made again, not looked at yet
	book.Renewed(ID, SECOND);
	CHECK(book.Is(ID, { SECOND, BARREL }));
	book.Gone(ID, FIRST);  // late word of the reference it was: not of this one
	CHECK(book.Is(ID, { THIRD, BARREL }));
	book.Gone(ID, SECOND);
	CHECK(!book.Is(ID, { THIRD, BARREL }));
	book.Renewed(ID, THIRD);  // deleted is deleted
	CHECK(!book.Is(ID, { THIRD, BARREL }));
}

TEST("copy ids: a piece our player places is no copy, though it is the same object under a lost copy's ID")
{
	CopyIds::Book book;
	book.Note(ID, { FIRST, CHAIR });
	CHECK(!book.Placed(ID, FIRST));  // the drop of the copy itself
	CHECK(book.Is(ID, { FIRST, CHAIR }));
	CHECK(book.Placed(ID, SECOND));
	CHECK(!book.Is(ID, { SECOND, CHAIR }));
	CHECK(book.Size() == 0);
}

TEST("copy ids: a new copy under a lost one's ID has its own row, and the lost one forgotten later leaves it")
{
	CopyIds::Book book;
	book.Note(ID, { FIRST, BARREL });
	book.Gone(ID, FIRST);
	CHECK(book.Note(ID, { SECOND, BARREL }));  // what was kept beside the ID was the lost one's
	CHECK(!book.Forget(ID, FIRST));
	CHECK(book.Is(ID, { SECOND, BARREL }));
	CHECK(!book.Note(ID, { SECOND, BARREL }));  // the same one again
	CHECK(book.Forget(ID, SECOND));
	CHECK(!book.Is(ID, { SECOND, BARREL }));
	CHECK(book.Ids().empty());
}
