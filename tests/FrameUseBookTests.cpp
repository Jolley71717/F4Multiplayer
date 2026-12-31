// Who last used each placed power armor frame (common/FrameUseBook.h): whose suit it is when two players' saves both hold it.
// Each test names what a player would see go wrong if it failed.

#include "Test.h"

#include "FrameUseBook.h"

using namespace FrameUseBook;

namespace
{
	constexpr std::uint32_t FRAME = 0x0001A2B3;
	constexpr std::uint32_t BASE = 0x0004B001;
	constexpr std::uint64_t HOST = 11;
	constexpr std::uint64_t GUEST = 22;
	constexpr std::uint64_t NOW = 1'000'000;

	Use Live() { return { FRAME, BASE, true, 0 }; }
	Use Saved(std::uint64_t a_at) { return { FRAME, BASE, false, a_at }; }
}

TEST("frame use: a joiner whose save knows the suit does not take it from the host who used it later")
{
	Book book;
	CHECK(book.Told(Saved(500), HOST, Runner::kNobody, NOW));
	CHECK(!book.Told(Saved(400), GUEST, Runner::kHost, NOW));
	CHECK(book.Of(FRAME, BASE)->identity == HOST);
	CHECK(book.Told(Saved(600), GUEST, Runner::kHost, NOW));
	CHECK(book.Of(FRAME, BASE)->identity == GUEST);
	CHECK(book.Of(FRAME, BASE)->usedAt == 600);
}

TEST("frame use: the same time, and a time nobody knows, leave the suit with the one the session knows")
{
	Book book;
	CHECK(book.Told(Saved(0), HOST, Runner::kNobody, NOW));
	CHECK(!book.Told(Saved(0), GUEST, Runner::kHost, NOW));
	CHECK(book.Told(Saved(500), HOST, Runner::kThem, NOW));
	CHECK(!book.Told(Saved(500), GUEST, Runner::kHost, NOW));
	CHECK(!book.Told(Saved(0), GUEST, Runner::kHost, NOW));
}

TEST("frame use: a suit nobody used in the session goes to the one whose save knows it, though the host's game runs it")
{
	for (const auto runner : { Runner::kNobody, Runner::kThem, Runner::kHost }) {
		Book book;
		CHECK(book.Told(Saved(0), GUEST, runner, NOW));
		CHECK(book.Of(FRAME, BASE)->identity == GUEST);
	}
	Book book;
	CHECK(!book.Told(Saved(500), GUEST, Runner::kOther, NOW));
	CHECK(!book.Of(FRAME, BASE).has_value());
}

TEST("frame use: a use now always counts, at the server's own time")
{
	Book book;
	CHECK(book.Told(Saved(NOW), HOST, Runner::kNobody, NOW));
	CHECK(book.Told(Live(), GUEST, Runner::kHost, NOW));
	CHECK(book.Of(FRAME, BASE)->identity == GUEST);
	CHECK(book.Of(FRAME, BASE)->usedAt == NOW);
	CHECK(!book.Told(Saved(NOW), HOST, Runner::kOther, NOW + 5));
}

TEST("frame use: a player whose clock runs ahead wins nothing by it")
{
	Book book;
	CHECK(book.Told(Live(), HOST, Runner::kNobody, NOW));
	CHECK(!book.Told(Saved(NOW + 90'000), GUEST, Runner::kHost, NOW));
	CHECK(book.Told(Saved(NOW + 90'000), GUEST, Runner::kHost, NOW + 10));
	CHECK(book.Of(FRAME, BASE)->usedAt == NOW + 10);
}

TEST("frame use: a player back with an older save keeps the suit they used last, and its later time")
{
	Book book;
	CHECK(book.Told(Live(), GUEST, Runner::kNobody, NOW));
	CHECK(book.Told(Saved(300), GUEST, Runner::kNobody, NOW + 60));
	CHECK(book.Of(FRAME, BASE)->usedAt == NOW);
	CHECK(!book.Told(Saved(NOW - 1), HOST, Runner::kOther, NOW + 60));
}

TEST("frame use: another frame under an old one's id is not the old user's")
{
	Book book;
	CHECK(book.Told(Live(), HOST, Runner::kNobody, NOW));
	CHECK(book.Told({ FRAME, BASE + 1, false, 0 }, GUEST, Runner::kHost, NOW));
	CHECK(!book.Of(FRAME, BASE).has_value());
	CHECK(book.Of(FRAME, BASE + 1)->identity == GUEST);
}

TEST("frame use: a player with no identity uses a suit and nobody is taken for its last user after")
{
	Book book;
	CHECK(book.Told(Live(), HOST, Runner::kNobody, NOW));
	CHECK(book.Told(Live(), 0, Runner::kHost, NOW));
	CHECK(book.Size() == 0);
	CHECK(!book.LastWas(FRAME, 0));
	CHECK(!book.LastWas(FRAME, HOST));
}

TEST("frame use: nothing is kept for no frame or no base")
{
	Book book;
	CHECK(!book.Told({ 0, BASE, true, 0 }, HOST, Runner::kNobody, NOW));
	CHECK(!book.Told({ FRAME, 0, true, 0 }, HOST, Runner::kNobody, NOW));
	CHECK(book.Size() == 0);
}

TEST("frame use: a full book forgets the suit used longest ago")
{
	Book book;
	for (std::uint32_t i = 0; i < MAX; ++i) {
		CHECK(book.Told({ 100 + i, BASE, false, 1'000 + i }, HOST, Runner::kNobody, NOW));
	}
	CHECK(book.Told({ 100, BASE, true, 0 }, HOST, Runner::kThem, NOW));
	CHECK(book.Told({ 50, BASE, true, 0 }, GUEST, Runner::kNobody, NOW));
	CHECK(book.Size() == MAX);
	CHECK(!book.Of(101, BASE).has_value());
	CHECK(book.Of(100, BASE).has_value());
	CHECK(book.LastWas(50, GUEST));
}

TEST("frame use: the book comes back from the session file as it was written")
{
	Book book;
	CHECK(book.Told(Live(), HOST, Runner::kNobody, NOW));
	CHECK(book.Told({ 7, BASE, false, 5 }, GUEST, Runner::kNobody, NOW));
	const auto all = book.All();
	REQUIRE(all.size() == 2);
	CHECK(all[0].frame == 7);
	Book back;
	back.Restore(all);
	CHECK(back.All() == all);
	CHECK(back.LastWas(FRAME, HOST));
}

TEST("frame use: where an NPC left a frame is known until a player uses it, and never again after")
{
	using FrameUseBook::Left;
	Book       book;
	const Left there{ 0x0001A2B3, 0x0019DED9, { 0, 0x3C, 100.0f, 200.0f, 300.0f, 1.0f } };
	auto       further = there;
	further.at.x = 900.0f;
	CHECK(book.LeftByNpc(there));
	CHECK(!book.LeftByNpc(there));  // no news
	CHECK(book.LeftByNpc(further));
	REQUIRE(book.AllLeft().size() == 1);
	CHECK(book.AllLeft()[0] == further);
	CHECK(book.Taken(there.frame));
	CHECK(!book.Taken(there.frame));
	CHECK(book.AllLeft().empty());
	CHECK(!book.LeftByNpc(there));
	// One whose user has no identity to be known by is a player's all the same.
	Book nameless;
	(void)nameless.Taken(there.frame);
	(void)nameless.Told({ there.frame, there.base, true, 0 }, 0, FrameUseBook::Runner::kNobody, 5);
	CHECK(!nameless.LeftByNpc(there));
	// Out of the session file: a frame in both lists is a player's.
	Book back;
	back.Restore({ { there.frame, there.base, 11, 5 } }, { there, { 0x0001A2B4, 0x0019DED9, there.at } });
	REQUIRE(back.AllLeft().size() == 1);
	CHECK(back.AllLeft()[0].frame == 0x0001A2B4);
	auto nowhere = there;
	nowhere.frame = 0x0001A2B5;
	nowhere.at.y = std::numeric_limits<float>::quiet_NaN();
	CHECK(!back.LeftByNpc(nowhere));
}
