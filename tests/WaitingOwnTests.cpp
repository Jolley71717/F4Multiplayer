#include "Test.h"
#include "WaitingBuilds.h"
#include "game/WaitingOwn.h"

// A friend's own pieces that wait for the host's game (src/game/WaitingOwn.h).
namespace
{
	using namespace WaitingOwn;

	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t LAMP = 0x000560DF;
	constexpr std::uint32_t REF = 0xFF001001;

	Piece Asked(std::uint32_t a_seq, std::uint32_t a_ref, std::uint32_t a_handle = 7)
	{
		return { a_ref, BENCH, LAMP, a_handle, a_seq, Protocol::WorkshopRequest{ .seq = a_seq, .workshop = BENCH, .base = LAMP, .target = a_ref } };
	}

	Protocol::WaitingPiece Word(State a_state, float a_x = 100.0f)
	{
		return { REF, a_state, BENCH, LAMP, { a_x, 0.0f, 0.0f }, {}, a_state == State::kMade ? 0xFF002002u : 0u };
	}

	Found Standing(float a_x = 100.0f)
	{
		Found found{ .stands = true, .base = LAMP, .bench = BENCH };
		found.at.position[0] = a_x;
		return found;
	}
}

TEST("waiting own: an answer finds its piece by its number, once")
{
	Book book;
	book.Keep(Asked(5, REF));
	book.Keep(Asked(6, REF + 1));
	CHECK(!book.Take(0));
	CHECK(!book.Take(7));
	const auto piece = book.Take(6);
	REQUIRE(piece);
	CHECK(piece->ref == REF + 1);
	CHECK(!book.Take(6));
	CHECK(book.Size() == 1);
	CHECK(book.Find(REF) != nullptr);
}

TEST("waiting own: the server's word doesn't forget what a piece was asked with, and one without a number answers to none")
{
	Book book;
	book.Keep(Asked(5, REF));
	book.Keep({ REF, BENCH, LAMP, 7 });
	CHECK(book.Find(REF)->seq == 5);
	book.Keep({ REF + 1, BENCH, LAMP, 8 });
	CHECK(!book.Take(0));
	CHECK(book.TakeRef(REF + 1));
	book.Keep({ 0, BENCH, LAMP, 8 });
	CHECK(book.Size() == 1);
}

TEST("waiting own: a new piece with the reference of one that waited is not that one")
{
	Book book;
	book.Keep(Asked(5, REF, 7));
	CHECK(!book.Replaced(REF, 7));  // its own placed event again
	CHECK(!book.Replaced(REF + 1, 9));
	CHECK(book.Replaced(REF, 9));
	CHECK(!book.Take(5));
}

TEST("waiting own: after a link failure everything this run asked is asked again as it was, in its order")
{
	Book book;
	book.Keep(Asked(9, REF));
	book.Keep(Asked(4, REF + 5));
	book.Keep({ REF + 1, BENCH, LAMP });  // an earlier run's
	const auto again = book.Again();
	REQUIRE(again.size() == 2);
	CHECK(again[0] == *Asked(4, REF + 5).asked);
	CHECK(again[1] == *Asked(9, REF).asked);
	CHECK(book.Size() == 3);
}

TEST("waiting own: the server's word is about our piece only if object, workbench and place are its own")
{
	for (const auto [state, expected] : { std::pair{ State::kWaits, Do::kKeep }, std::pair{ State::kMade, Do::kAdopt }, std::pair{ State::kGone, Do::kRemove } }) {
		const auto word = Word(state);
		CHECK(OnWord(word, Standing(), false) == expected);
		CHECK(OnWord(word, Standing(100.0f + SAME_SPOT - 1.0f), false) == expected);
		CHECK(OnWord(word, Standing(100.0f + SAME_SPOT + 1.0f), false) == Do::kNothing);  // an older save's other piece
		auto other = Standing();
		other.base = LAMP + 1;
		CHECK(OnWord(word, other, false) == Do::kNothing);
		CHECK(OnWord(word, other, true) == Do::kNothing);
		other = Standing();
		other.bench = BENCH + 1;
		CHECK(OnWord(word, other, false) == Do::kNothing);
		other = Standing();
		other.copy = true;  // taken over already
		CHECK(OnWord(word, other, true) == Do::kNothing);
		CHECK(OnWord(word, {}, true) == Do::kSayGone);
		CHECK(OnWord(word, {}, false) == Do::kSayGone);
	}
	// The place is judged as the server judges it.
	for (const float off : { 0.0f, 15.0f, 17.0f, 400.0f }) {
		CHECK(AtSpot(Standing(100.0f + off).at, Word(State::kMade)) == WaitingBuilds::Near({ 100.0f + off, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f }));
	}
}

TEST("waiting own: a piece this run keeps follows another friend's move, and is taken over wherever it stands")
{
	CHECK(OnWord(Word(State::kWaits, 500.0f), Standing(), true) == Do::kMove);
	CHECK(OnWord(Word(State::kWaits), Standing(), true) == Do::kKeep);
	auto turned = Word(State::kWaits);
	turned.rotation[2] = 1.0f;
	CHECK(OnWord(turned, Standing(), true) == Do::kMove);
	CHECK(OnWord(Word(State::kMade, 500.0f), Standing(), true) == Do::kAdopt);
	CHECK(OnWord(Word(State::kGone, 500.0f), Standing(), true) == Do::kRemove);
}

TEST("waiting own: the late answer: taken over, gone, or ours for good")
{
	CHECK(OnAnswer(Why::kApplied, true) == Do::kAdopt);
	CHECK(OnAnswer(Why::kNoSuchPiece, true) == Do::kRemove);
	for (const auto why : { Why::kOverBudget, Why::kNoSuchForm, Why::kBenchNotLoaded, Why::kNotHostOwned, Why::kFailed }) {
		CHECK(OnAnswer(why, true) == Do::kKeep);
		CHECK(OnAnswer(why, false) == Do::kNothing);
	}
	CHECK(OnAnswer(Why::kApplied, false) == Do::kNothing);
	CHECK(OnAnswer(Why::kNoSuchPiece, false) == Do::kNothing);
}

TEST("waiting own: that it waits is said once at a settlement until all of it is settled")
{
	Notices notices;
	CHECK(notices.SayWaits(BENCH));
	CHECK(!notices.SayWaits(BENCH));
	CHECK(notices.SayWaits(BENCH + 1));
	notices.Settled(BENCH);
	CHECK(notices.SayWaits(BENCH));
}
