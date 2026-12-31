#include "Test.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <array>
#include <optional>
#include <vector>
#include <utility>
#include <set>
#include "WaitingBuilds.h"
#include "game/SharedWorkshop.h"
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

TEST("waiting own: a late answer that does something to the piece waits for it to be here; any other is only said")
{
	CHECK(WordOf(Why::kApplied) == State::kMade);
	CHECK(WordOf(Why::kNoSuchPiece) == State::kGone);
	for (const auto why : { Why::kOverBudget, Why::kNoSuchForm, Why::kBenchNotLoaded, Why::kNotHostOwned, Why::kFailed }) {
		CHECK(!WordOf(why));
	}
}

TEST("waiting own: after a load the server names what this world has, and an answer finds it by the number it was asked with")
{
	Book book;
	book.Keep(Asked(5, REF));
	book.Keep(Asked(6, REF + 1));
	book.Loaded();
	CHECK(book.Size() == 0);
	CHECK(book.FindNumber(5) == nullptr);
	book.Keep({ REF, BENCH, LAMP, 9 });
	CHECK(book.FindNumber(5) != nullptr);
	CHECK(!book.Take(6));  // this world lacks that one
	CHECK(book.Take(5));
	book.Keep(Asked(7, REF));
	book.Clear();
	book.Keep({ REF, BENCH, LAMP, 9 });
	CHECK(!book.Take(7));
}

TEST("waiting own: a piece is looked for where it was last seen")
{
	Book book;
	book.Keep(Asked(5, REF, 7));
	book.Seen(REF, { 1.0f, 2.0f, 3.0f }, 11);
	book.Seen(REF + 1, {}, 11);
	REQUIRE(book.Find(REF) != nullptr);
	CHECK(book.Find(REF)->at[1] == 2.0f);
	CHECK(!book.Replaced(REF, 11));  // its cell was loaded again: the same piece
	CHECK(book.Replaced(REF, 7));
	CHECK(book.FindNumber(5) == nullptr);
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

TEST("waiting own: those that wait are looked at in turn, and none is left out")
{
	Book book;
	for (std::uint32_t i = 0; i < 5; ++i) {
		book.Keep(Asked(10 + i, REF + i));
	}
	std::uint32_t                cursor = 0;
	std::map<std::uint32_t, int> seen;
	for (int round = 0; round < 5; ++round) {
		const auto some = book.Some(cursor, 2);
		CHECK(some.size() == 2);
		for (const auto& piece : some) {
			++seen[piece.ref];
		}
	}
	CHECK(seen.size() == 5);
	CHECK(std::ranges::all_of(seen, [](const auto& a_entry) { return a_entry.second == 2; }));
	CHECK(book.Some(cursor, 50).size() == 5);  // each once
	CHECK(book.AnyAt(BENCH));
	CHECK(!book.AnyAt(BENCH + 1));
	CHECK(Book{}.Some(cursor, 2).empty());
}

TEST("waiting own: a piece that isn't loaded is never called gone, one missing for good is")
{
	using namespace std::chrono_literals;
	using WorkshopAudit::Seen;
	Absence absence;
	for (int i = 0; i < 100; ++i) {
		CHECK(!absence.Gone(REF, Seen::kUnseen, i * 1s));
	}
	CHECK(!absence.Gone(REF, Seen::kMissing, 100s));
	CHECK(!absence.Gone(REF, Seen::kMissing, 101s));
	CHECK(!absence.Gone(REF, Seen::kMissing, 102s));  // looks enough, but not long enough
	CHECK(!absence.Gone(REF, Seen::kStands, 103s));   // there after all: from the start again
	CHECK(!absence.Gone(REF, Seen::kMissing, 111s));
	CHECK(!absence.Gone(REF, Seen::kMissing, 125s));  // long enough, but not looks enough
	CHECK(absence.Gone(REF, Seen::kMissing, 126s));
	CHECK(!absence.Gone(REF, Seen::kGone, 127s));
	CHECK(!absence.Gone(REF + 1, Seen::kGone, 127s));  // each its own
	CHECK(absence.Gone(REF, Seen::kGone, 128s));
}

TEST("waiting own: an answer that isn't about the build leaves it waiting")
{
	for (const auto why : { Why::kWaits, Why::kHostAway, Why::kOff, Why::kNotAllowed }) {
		CHECK(StillWaits(why));
	}
	for (const auto why : { Why::kApplied, Why::kNoSuchPiece, Why::kBenchNotLoaded, Why::kOverBudget, Why::kNotHostOwned, Why::kFailed, Why::kNoSuchForm }) {
		CHECK(!StillWaits(why));
	}
}

TEST("waiting own: an answer about a piece named after a load, and not loaded here yet, isn't lost")
{
	Book book;
	book.Keep(Asked(5, REF));
	book.Loaded();
	CHECK(book.FindNumber(5) == nullptr);
	CHECK(book.RefOf(5) == REF);
	CHECK(!book.RefOf(6));

	Protocol::WaitingPiece word{ .refId = REF, .workshop = BENCH, .base = LAMP };
	CHECK(Answer(word, Why::kHostAway, 0));
	CHECK(word.state == State::kWaits);
	CHECK(Answer(word, Why::kApplied, 0xFF000777));
	CHECK(word.state == State::kMade);
	CHECK(word.made == 0xFF000777);
	CHECK(Answer(word, Why::kNoSuchPiece, 0));
	CHECK(word.state == State::kGone);
	CHECK(word.made == 0);
	CHECK(!Answer(word, Why::kOverBudget, 0));
}

TEST("waiting own: a table and the lamp on it, both built by the host's game while this game was closed, are both taken over, whichever comes first")
{
	const Protocol::WaitingPiece table{ .refId = REF, .state = State::kMade, .workshop = BENCH, .base = LAMP + 1, .made = 0xFF000701 };
	const Protocol::WaitingPiece lamp{ .refId = REF + 1, .state = State::kMade, .workshop = BENCH, .base = LAMP, .position = { 0.0f, 0.0f, 40.0f }, .made = 0xFF000702 };
	for (const bool tableFirst : { true, false }) {
		const std::vector<Protocol::WaitingPiece> words{ tableFirst ? table : lamp, tableFirst ? lamp : table };
		std::set<std::uint32_t>                   taken;
		const auto                                look = [&](const Protocol::WaitingPiece& a_word) {
			Found found{ .stands = true, .copy = taken.contains(a_word.refId), .base = a_word.base, .bench = BENCH };
			std::ranges::copy(a_word.position, found.at.position);
			return std::optional{ std::pair{ found, 7u } };
		};
		Book book;
		Recognise(book, words, look);
		CHECK(book.Size() == 2);
		for (const auto& word : words) {
			CHECK(OnWord(word, look(word)->first, book.Find(word.refId) != nullptr) == Do::kAdopt);
			if (word.refId == table.refId) {
				const std::array onIt{ SharedWorkshop::StackedChild{ .copy = taken.contains(lamp.refId), .waits = book.Find(lamp.refId) != nullptr } };
				CHECK(!SharedWorkshop::ChangedWhileWaiting(onIt));
			}
			taken.insert(word.refId);
			book.TakeRef(word.refId);
		}
		CHECK(taken.size() == 2);
	}
}

TEST("waiting own: a piece the server named is still the one meant after the player moved it, and no other is taken for it")
{
	const Protocol::WaitingPiece              word{ .refId = REF, .state = State::kMade, .workshop = BENCH, .base = LAMP, .made = 0xFF000701 };
	const std::vector<Protocol::WaitingPiece> words{ word };
	Found                                     found{ .stands = true, .base = LAMP, .bench = BENCH };
	const auto                                look = [&](const Protocol::WaitingPiece&) { return std::optional{ std::pair{ found, 7u } }; };
	Book                                      book;
	Recognise(book, words, [](const Protocol::WaitingPiece&) { return std::optional<std::pair<Found, std::uint32_t>>{}; });
	CHECK(book.Size() == 0);  // not loaded here yet

	found.at.position[0] = 100.0f;
	Recognise(book, words, look);
	CHECK(book.Size() == 0);  // never seen at its place: it may be another
	found.at.position[0] = 0.0f;
	Recognise(book, words, look);
	REQUIRE(book.Find(REF) != nullptr);
	CHECK(book.Find(REF)->handle == 7);
	found.at.position[0] = 100.0f;
	Recognise(book, words, look);
	CHECK(book.Find(REF)->at[0] == 100.0f);
	CHECK(OnWord(word, found, true) == Do::kAdopt);

	for (const int other : { 0, 1, 2 }) {
		Book stranger;
		found = { .stands = true, .copy = other == 0, .base = other == 1 ? LAMP + 1 : LAMP, .bench = other == 2 ? BENCH + 1 : BENCH };
		Recognise(stranger, words, look);
		CHECK(stranger.Size() == 0);
	}
}
