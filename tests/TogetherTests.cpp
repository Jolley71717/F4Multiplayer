#include "ServerFixture.h"
#include "Test.h"
#include "TogetherBook.h"
#include "game/TogetherRules.h"

#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

// High fives, hugs, kisses and holding hands: the server's book (common/TogetherBook.h), a game's side (src/game/TogetherRules.h),
// and the two through a real server (kReportTogether, kTogether).

using namespace std::chrono_literals;
using namespace TestServer;
using Protocol::Together;
using Protocol::TogetherKind;
using Protocol::TogetherWord;
using TogetherBook::Place;

namespace
{
	using Clock = TogetherBook::Clock;
	constexpr std::uint32_t A = 1, B = 2, C = 3;
	constexpr auto          HUG = TogetherKind::kHug;
	constexpr auto          HANDS = TogetherKind::kHands;
	constexpr auto          FIVE = TogetherKind::kHighFive;
	constexpr auto          KISS = TogetherKind::kKiss;

	struct Table
	{
		std::map<std::uint32_t, Place> places{ { A, At(0) }, { B, At(100) }, { C, At(-100) } };
		TogetherBook::Book             book{ [this](std::uint32_t a_id) { return places.contains(a_id) ? std::optional{ places.at(a_id) } : std::nullopt; } };
		std::vector<TogetherBook::Word> words;
		Clock::time_point               now = Clock::now();
		std::uint32_t                   asks = 0;

		static Place At(float a_x, std::uint32_t a_cell = 0, std::uint32_t a_worldspace = 0x3C) { return { true, a_cell, a_worldspace, a_x, 0.0f, 0.0f }; }

		void Say(std::uint32_t a_from, TogetherWord a_word, TogetherKind a_kind = HUG, std::uint32_t a_to = 0, std::uint32_t a_number = 0)
		{
			book.Hear(a_from, { a_word, a_kind, a_to, a_number, a_word == TogetherWord::kAsk ? ++asks : 0 }, now, words);
		}
		// What one player was told since, which is then forgotten.
		std::vector<Together> Told(std::uint32_t a_to)
		{
			std::vector<Together> out;
			std::erase_if(words, [&](const auto& a_word) {
				if (a_word.to == a_to) {
					out.push_back(a_word.message);
				}
				return a_word.to == a_to;
			});
			return out;
		}
		void After(Clock::duration a_by)
		{
			now += a_by;
			book.Tick(now, words);
		}
		// a_from asks a_to, who says yes. The number of it.
		std::uint32_t Begin(std::uint32_t a_from, std::uint32_t a_to, TogetherKind a_kind = HUG)
		{
			words.clear();
			Say(a_from, TogetherWord::kAsk, a_kind, a_to);
			const auto asked = Told(a_to);
			REQUIRE((asked.size() == 1 && asked[0].word == TogetherWord::kAsked));
			Say(a_to, TogetherWord::kYes, a_kind, a_from, asked[0].number);
			REQUIRE((book.In(a_from) == asked[0].number && book.In(a_to) == asked[0].number));
			words.clear();
			return asked[0].number;
		}
		// Both of a pair heard that it is over, once, and neither is in one.
		void CheckOver(std::uint32_t a_one, std::uint32_t a_other, std::uint32_t a_number, TogetherKind a_kind = HUG)
		{
			CHECK((Told(a_one) == std::vector{ Together{ TogetherWord::kOver, a_kind, a_other, a_number, 0 } }));
			CHECK((Told(a_other) == std::vector{ Together{ TogetherWord::kOver, a_kind, a_one, a_number, 0 } }));
			CHECK(book.In(a_one) == 0);
			CHECK(book.In(a_other) == 0);
		}
	};
}

TEST("together: only the one asked hears an ask, their yes begins it for both under one number, and either one's stop ends it")
{
	for (const auto stopper : { A, B }) {
		Table t;
		t.Say(A, TogetherWord::kAsk, HUG, B);
		CHECK(t.Told(A).empty());
		CHECK(t.Told(C).empty());
		const auto asked = t.Told(B);
		REQUIRE(asked.size() == 1);
		const auto number = asked[0].number;
		CHECK((number != 0 && asked[0] == Together{ TogetherWord::kAsked, HUG, A, number, 0 }));
		CHECK(t.book.In(A) == 0);
		t.Say(C, TogetherWord::kYes, HUG, A, number);  // not theirs to answer
		CHECK(t.words.empty());
		t.Say(B, TogetherWord::kYes, HUG, A, number);
		CHECK((t.Told(A) == std::vector{ Together{ TogetherWord::kBegun, HUG, B, number, 1 } }));
		CHECK((t.Told(B) == std::vector{ Together{ TogetherWord::kBegun, HUG, A, number, 0 } }));
		CHECK(t.Told(C).empty());
		t.Say(C, TogetherWord::kStop, HUG, A, number);  // nor to stop
		CHECK(t.words.empty());
		t.Say(stopper, TogetherWord::kStop, HUG, 0, number);
		t.CheckOver(A, B, number);
		t.Say(stopper == A ? B : A, TogetherWord::kStop, HUG, 0, number);  // theirs crossed it: nothing more to end
		CHECK(t.words.empty());
	}
}

TEST("together: a late stop never ends the next one, and one without a number ends whatever there is")
{
	Table      t;
	const auto first = t.Begin(A, B);
	t.Say(A, TogetherWord::kStop, HUG, B, first);
	const auto second = t.Begin(B, A, HANDS);
	CHECK(second != first);
	t.Say(A, TogetherWord::kStop, HUG, B, first);
	CHECK(t.words.empty());
	CHECK(t.book.In(A) == second);
	t.Say(A, TogetherWord::kStop);
	t.CheckOver(A, B, second, HANDS);
	// An ask not answered yet, too: the friend's question goes, and a yes to it comes too late.
	t.Say(A, TogetherWord::kAsk, HUG, B);
	const auto asked = t.Told(B);
	REQUIRE(asked.size() == 1);
	t.Say(A, TogetherWord::kStop);
	CHECK((t.Told(B) == std::vector{ Together{ TogetherWord::kOver, HUG, A, asked[0].number, 0 } }));
	t.Say(B, TogetherWord::kYes, HUG, A, asked[0].number);
	CHECK(t.words.empty());
	CHECK(t.book.Empty());
}

TEST("together: two who ask each other for the same have said yes, for something else they haven't")
{
	Table t;
	t.Say(A, TogetherWord::kAsk, HUG, B);
	t.Told(B);
	t.Say(B, TogetherWord::kAsk, HUG, A);
	const auto toA = t.Told(A), toB = t.Told(B);
	REQUIRE((toA.size() == 1 && toB.size() == 1));
	CHECK((toA[0] == Together{ TogetherWord::kBegun, HUG, B, toA[0].number, 1 }));
	CHECK((toB[0] == Together{ TogetherWord::kBegun, HUG, A, toA[0].number, 2 }));
	Table other;
	other.Say(A, TogetherWord::kAsk, HUG, B);
	other.Say(B, TogetherWord::kAsk, HANDS, A);
	CHECK(other.book.In(A) == 0);
	CHECK((other.Told(A).size() == 1 && other.Told(B).size() == 1));  // each is asked
	// Then apart: neither hears nothing.
	Table far;
	far.Say(A, TogetherWord::kAsk, HUG, B);
	far.Told(B);
	far.places[B] = Table::At(5000);
	far.Say(B, TogetherWord::kAsk, HUG, A);
	CHECK((far.Told(A).size() == 1 && far.book.Empty()));
	const auto apart = far.Told(B);
	CHECK((apart.size() == 2 && apart[0].word == TogetherWord::kOver && apart[1].word == TogetherWord::kCant && apart[1].ask == 2));
}

TEST("together: a no, or 10 seconds without an answer, ends an ask, and the same friend can't be asked for 10 more")
{
	for (const bool no : { true, false }) {
		Table t;
		t.Say(A, TogetherWord::kAsk, HUG, B);
		const auto number = t.Told(B).at(0).number;
		t.After(9999ms);
		CHECK(t.words.empty());
		if (no) {
			t.Say(B, TogetherWord::kNo, HUG, A, number);
		} else {
			t.After(1ms);
		}
		CHECK((t.Told(A) == std::vector{ Together{ no ? TogetherWord::kNo : TogetherWord::kNoAnswer, HUG, B, number, 1 } }));
		CHECK((t.Told(B) == std::vector{ Together{ TogetherWord::kOver, HUG, A, number, 0 } }));
		t.Say(B, TogetherWord::kYes, HUG, A, number);  // too late
		CHECK(t.words.empty());
		t.now += 9999ms;
		t.Say(A, TogetherWord::kAsk, HANDS, B);
		CHECK((t.Told(A) == std::vector{ Together{ TogetherWord::kCant, HANDS, B, 0, 2 } }));
		CHECK(t.Told(B).empty());
		t.Say(A, TogetherWord::kAsk, HUG, C);  // someone else can be
		CHECK(t.Told(C).size() == 1);
		t.Say(B, TogetherWord::kAsk, HUG, A);  // and they may ask back
		CHECK(t.Told(A).size() == 1);
		t.now += 1ms;
		t.Say(A, TogetherWord::kAsk, HANDS, B);
		CHECK(std::ranges::any_of(t.Told(B), [](const auto& a_word) { return a_word.word == TogetherWord::kAsked; }));
	}
	// A yes that comes after the 10 seconds, before the tick that would say so.
	Table t;
	t.Say(A, TogetherWord::kAsk, HUG, B);
	const auto number = t.Told(B).at(0).number;
	t.now += 10s;
	t.Say(B, TogetherWord::kYes, HUG, A, number);
	CHECK(t.book.In(B) == 0);
	CHECK(t.Told(A).at(0).word == TogetherWord::kNoAnswer);
}

TEST("together: a new ask replaces the last, and the one asked before hears that theirs is over")
{
	Table t;
	t.Say(A, TogetherWord::kAsk, HUG, B);
	const auto first = t.Told(B).at(0).number;
	t.Say(A, TogetherWord::kAsk, HUG, C);
	CHECK((t.Told(B) == std::vector{ Together{ TogetherWord::kOver, HUG, A, first, 0 } }));
	CHECK(t.Told(C).size() == 1);
	CHECK(t.Told(A).empty());
	t.Say(B, TogetherWord::kYes, HUG, A, first);
	CHECK(t.book.In(A) == 0);
}

TEST("together: one begins only between two who are here, up, near and in the same place, when asked and when answered")
{
	const std::vector<std::pair<const char*, std::function<void(Table&)>>> wrong{
		{ "gone", [](Table& a_t) { a_t.places.erase(B); } },
		{ "the asker gone", [](Table& a_t) { a_t.places.erase(A); } },
		{ "down", [](Table& a_t) { a_t.places[B].up = false; } },
		{ "the asker down", [](Table& a_t) { a_t.places[A].up = false; } },
		{ "far", [](Table& a_t) { a_t.places[B] = Table::At(200.5f); } },
		{ "far up", [](Table& a_t) { a_t.places[B].z = 201.0f; } },
		{ "another worldspace", [](Table& a_t) { a_t.places[B].worldspace = 0x99; } },
		{ "indoors", [](Table& a_t) { a_t.places[B].cell = 0x1234; } },
		{ "nowhere", [](Table& a_t) { a_t.places[A].worldspace = a_t.places[B].worldspace = 0; } },
		{ "no number", [](Table& a_t) { a_t.places[B].x = std::numeric_limits<float>::quiet_NaN(); } },
	};
	for (const auto& [name, change] : wrong) {
		Table t;
		change(t);
		t.Say(A, TogetherWord::kAsk, HUG, B);
		if (t.Told(A).at(0).word != TogetherWord::kCant || !t.words.empty() || !t.book.Empty()) {
			Test::Fail(__FILE__, __LINE__, std::string{ "asked: " } + name);
		}
		Table answered;
		answered.Say(A, TogetherWord::kAsk, HUG, B);
		const auto number = answered.Told(B).at(0).number;
		change(answered);
		answered.Say(B, TogetherWord::kYes, HUG, A, number);
		const auto toA = answered.Told(A), toB = answered.Told(B);
		if (toA.size() != 1 || toA[0].word != TogetherWord::kCant || toB.size() != 1 || toB[0].word != TogetherWord::kOver || !answered.book.Empty()) {
			Test::Fail(__FILE__, __LINE__, std::string{ "answered: " } + name);
		}
	}
	Table t;
	t.places[B] = Table::At(200);
	t.Begin(A, B);
	// No kind, oneself, nobody.
	Table odd;
	odd.Say(A, TogetherWord::kAsk, TogetherKind::kNone, B);
	odd.Say(A, TogetherWord::kAsk, HUG, A);
	odd.Say(A, TogetherWord::kAsk, HUG, 77);
	CHECK(odd.Told(A).size() == 3);
	CHECK((odd.words.empty() && odd.book.Empty()));
	// The server's own words from a game are nothing.
	const auto number = odd.Begin(A, B);
	for (const auto word : { TogetherWord::kAsked, TogetherWord::kBegun, TogetherWord::kOver, TogetherWord::kNoAnswer, TogetherWord::kCant }) {
		odd.Say(A, word, HUG, B, number);
	}
	CHECK((odd.words.empty() && odd.book.In(A) == number));
}

TEST("together: who is in one takes no other, and the asks around it are closed as it begins")
{
	Table t;
	t.Say(C, TogetherWord::kAsk, HUG, A);  // 1: C waits for A
	t.Say(B, TogetherWord::kAsk, FIVE, C);  // 2: B asked C
	t.Say(A, TogetherWord::kAsk, HUG, B);  // 3
	t.words.clear();
	t.Say(B, TogetherWord::kYes, HUG, A, 3);
	CHECK(t.book.In(A) == 3);
	const auto toC = t.Told(C);
	CHECK(toC.size() == 2);
	CHECK(std::ranges::contains(toC, Together{ TogetherWord::kCant, HUG, A, 1, 1 }));
	CHECK(std::ranges::contains(toC, Together{ TogetherWord::kOver, FIVE, B, 2, 0 }));
	CHECK(std::ranges::contains(t.Told(A), Together{ TogetherWord::kOver, HUG, C, 1, 0 }));
	t.words.clear();
	t.Say(C, TogetherWord::kAsk, HUG, A);
	CHECK((t.Told(C).at(0).word == TogetherWord::kCant && t.words.empty()));
	t.Say(A, TogetherWord::kAsk, HUG, C);
	CHECK((t.Told(A).at(0).word == TogetherWord::kCant && t.words.empty()));
	t.Say(A, TogetherWord::kAsk, HANDS, B);
	CHECK((t.Told(A).at(0).word == TogetherWord::kCant && t.words.empty()));
	CHECK(t.book.In(A) == 3);
}

TEST("together: a friend in a hug asked for a kiss: their yes turns the hug into it, a no and no answer leave the hug")
{
	for (const auto asker : { A, B }) {
		const auto asked = asker == A ? B : A;
		Table      t;
		const auto hug = t.Begin(A, B);
		t.Say(asker, TogetherWord::kAsk, KISS, asked);
		const auto kiss = t.Told(asked).at(0).number;
		CHECK((kiss != hug && t.words.empty() && t.book.In(A) == hug));
		t.Say(asked, TogetherWord::kYes, KISS, asker, kiss);
		// Each hears that it begins, and nobody that the hug is over.
		CHECK((t.Told(asker) == std::vector{ Together{ TogetherWord::kBegun, KISS, asked, kiss, 2 } }));
		CHECK((t.Told(asked) == std::vector{ Together{ TogetherWord::kBegun, KISS, asker, kiss, 0 } }));
		CHECK((t.book.In(A) == kiss && t.book.In(B) == kiss));
		t.Say(A, TogetherWord::kStop, HUG, B, hug);  // late, and by its number
		CHECK((t.words.empty() && t.book.In(A) == kiss));
		t.After(1h);  // it can be held as long as a hug
		CHECK(t.book.In(A) == kiss);
		t.Say(asked, TogetherWord::kStop);
		t.CheckOver(A, B, kiss, KISS);
		CHECK(t.book.Empty());
	}
	for (const bool no : { true, false }) {
		Table      t;
		const auto hug = t.Begin(A, B);
		t.Say(A, TogetherWord::kAsk, KISS, B);
		const auto kiss = t.Told(B).at(0).number;
		if (no) {
			t.Say(B, TogetherWord::kNo, KISS, A, kiss);
		} else {
			t.After(10s);
		}
		CHECK((t.Told(A) == std::vector{ Together{ no ? TogetherWord::kNo : TogetherWord::kNoAnswer, KISS, B, kiss, 2 } }));
		CHECK((t.book.In(A) == hug && t.book.In(B) == hug));
		t.words.clear();
		t.Say(A, TogetherWord::kAsk, KISS, B);  // too soon
		CHECK((t.Told(A).at(0).word == TogetherWord::kCant && t.book.In(A) == hug));
	}
	// Both ask for it: that is a yes.
	Table both;
	both.Begin(A, B);
	both.Say(A, TogetherWord::kAsk, KISS, B);
	both.Say(B, TogetherWord::kAsk, KISS, A);
	CHECK((both.Told(A).back().word == TogetherWord::kBegun && both.Told(B).back().word == TogetherWord::kBegun));
	// The hug is over before the yes: two who stand there and both want it.
	Table apart;
	apart.Begin(A, B);
	apart.Say(A, TogetherWord::kAsk, KISS, B);
	const auto kiss = apart.Told(B).at(0).number;
	apart.Say(B, TogetherWord::kStop);
	apart.words.clear();
	apart.Say(B, TogetherWord::kYes, KISS, A, kiss);
	CHECK((apart.book.In(A) == kiss && apart.book.In(B) == kiss));
}

TEST("together: only a hug's own two can go on to a kiss, and nothing goes on from a kiss, a high five or holding hands")
{
	Table t;
	t.Begin(A, B);
	t.Say(C, TogetherWord::kAsk, KISS, A);
	CHECK((t.Told(C).at(0).word == TogetherWord::kCant && t.words.empty()));
	t.Say(A, TogetherWord::kAsk, KISS, C);
	CHECK((t.Told(A).at(0).word == TogetherWord::kCant && t.words.empty()));
	for (const auto now : { HUG, KISS, FIVE, HANDS }) {
		for (const auto next : { HUG, KISS, FIVE, HANDS }) {
			Table      one;
			const auto number = one.Begin(A, B, now);
			one.Say(A, TogetherWord::kAsk, next, B);
			const bool may = now == HUG && next == KISS;
			CHECK(one.Told(B).size() == (may ? 1u : 0u));
			CHECK(one.book.In(A) == number);
			CHECK(Protocol::GoesOver(now, next) == may);
		}
	}
}

TEST("together: a high five ends by itself after 3 seconds, a hug, a kiss and holding hands don't")
{
	for (const auto kind : { FIVE, HUG, HANDS, KISS }) {
		Table      t;
		const auto number = t.Begin(A, B, kind);
		t.After(2999ms);
		CHECK(t.words.empty());
		t.After(1ms);
		if (kind == FIVE) {
			t.CheckOver(A, B, number, kind);
		} else {
			t.After(1h);
			CHECK(t.words.empty());
			CHECK(t.book.In(A) == number);
		}
	}
}

TEST("together: whatever parts the two ends it at the next look, with no word from either")
{
	const std::vector<std::pair<const char*, std::function<void(Table&)>>> parts{
		{ "one down", [](Table& a_t) { a_t.places[A].up = false; } },
		{ "the other down", [](Table& a_t) { a_t.places[B].up = false; } },
		{ "one gone", [](Table& a_t) { a_t.places.erase(A); } },
		{ "the other gone", [](Table& a_t) { a_t.places.erase(B); } },
		{ "through a door", [](Table& a_t) { a_t.places[B] = Table::At(100, 0x1234, 0); } },
		{ "another worldspace", [](Table& a_t) { a_t.places[A].worldspace = 0x99; } },
		{ "apart", [](Table& a_t) { a_t.places[B] = Table::At(300.5f); } },
	};
	for (const auto kind : { FIVE, HUG, HANDS, KISS }) {
		for (const auto& [name, change] : parts) {
			Table      t;
			const auto number = t.Begin(A, B, kind);
			change(t);
			t.After(16ms);
			t.CheckOver(A, B, number, kind);
		}
	}
	// Hands part sooner than a hug.
	for (const auto kind : { HUG, HANDS }) {
		Table      t;
		const auto number = t.Begin(A, B, kind);
		t.places[B] = Table::At(250);
		t.After(16ms);
		CHECK(t.book.In(A) == number);
		t.places[B] = Table::At(251);
		t.After(16ms);
		CHECK(t.book.In(A) == (kind == HUG ? number : 0));
	}
}

TEST("together: who leaves or loads is out of everything, and everyone it touches hears")
{
	Table      t;
	const auto number = t.Begin(A, B);
	t.book.Away(B, t.words);
	t.CheckOver(A, B, number);
	t.Say(A, TogetherWord::kAsk, HUG, B);
	t.Say(B, TogetherWord::kAsk, FIVE, C);
	t.words.clear();
	t.book.Away(B, t.words);
	CHECK(t.Told(A).at(0).word == TogetherWord::kCant);
	CHECK(t.Told(C).at(0).word == TogetherWord::kOver);
	CHECK(t.book.Empty());
}

// ---- a game's side ---------------------------------------------------------------

TEST("together, a game: we ask, it begins, our stop ends it at once, and a word about an earlier one changes nothing")
{
	TogetherRules::View view;
	const auto          now = TogetherRules::Clock::now();
	CHECK(!view.Ask(0, HUG, now));
	CHECK(!view.Ask(B, TogetherKind::kNone, now));
	CHECK(!view.Stop());
	const auto ask = view.Ask(B, HUG, now);
	REQUIRE(ask);
	CHECK((ask->word == TogetherWord::kAsk && ask->playerId == B && ask->ask != 0));
	REQUIRE(view.Asking());
	CHECK(!view.Hear({ TogetherWord::kCant, HUG, B, 0, ask->ask + 1 }, now));  // of another ask
	CHECK(view.Asking());
	CHECK(!view.Hear({ TogetherWord::kBegun, HUG, B, 5, ask->ask }, now));
	REQUIRE(view.Now());
	CHECK((view.Now()->playerId == B && view.Now()->kind == HUG && view.Now()->number == 5 && !view.Asking()));
	CHECK(!view.Ask(C, HUG, now));  // one at a time
	view.Hear({ TogetherWord::kOver, HUG, B, 4, 0 }, now);
	CHECK(view.Now());
	const auto stop = view.Stop();
	REQUIRE(stop);
	CHECK(stop->word == TogetherWord::kStop);
	CHECK(!view.Now());
	for (const auto word : { TogetherWord::kNo, TogetherWord::kNoAnswer, TogetherWord::kCant }) {
		const auto again = view.Ask(B, HUG, now);
		REQUIRE(again);
		view.Hear({ word, HUG, B, 6, again->ask }, now);
		CHECK(!view.Asking());
	}
}

TEST("together, a game: in a hug we ask the friend for a kiss or say yes to theirs, and it takes the hug's place")
{
	const auto now = TogetherRules::Clock::now();
	const auto hugging = [&] {
		TogetherRules::View view;
		view.Hear({ TogetherWord::kBegun, HUG, B, 5, view.Ask(B, HUG, now)->ask }, now);
		REQUIRE(view.Now());
		return view;
	};
	{
		auto view = hugging();
		CHECK(!view.Ask(C, KISS, now));
		CHECK(!view.Ask(B, HUG, now));
		CHECK(!view.Ask(B, HANDS, now));
		const auto ask = view.Ask(B, KISS, now);
		REQUIRE(ask);
		CHECK((view.Now()->number == 5 && view.Asking()));  // the hug goes on meanwhile
		CHECK(!view.Hear({ TogetherWord::kBegun, KISS, B, 6, ask->ask }, now));
		CHECK((view.Now()->kind == KISS && view.Now()->number == 6));
		view.Hear({ TogetherWord::kOver, HUG, B, 5, 0 }, now);
		CHECK(view.Now());
		CHECK(!view.Ask(B, KISS, now));
		view.Hear({ TogetherWord::kOver, KISS, B, 6, 0 }, now);
		CHECK(!view.Now());
	}
	{
		auto view = hugging();
		view.Hear({ TogetherWord::kAsked, KISS, B, 6, 0 }, now);
		CHECK((view.Answer(true, now) == Together{ TogetherWord::kYes, KISS, B, 6, 0 }));
		CHECK(!view.Hear({ TogetherWord::kBegun, KISS, B, 6, 0 }, now));
		CHECK(view.Now()->kind == KISS);
	}
	{
		auto view = hugging();
		view.Hear({ TogetherWord::kAsked, KISS, B, 6, 0 }, now);
		CHECK((view.Answer(false, now) == Together{ TogetherWord::kNo, KISS, B, 6, 0 }));
		CHECK(view.Now()->kind == HUG);
	}
	// Another's question waits until the hug is over, and doesn't hide the friend's.
	{
		auto view = hugging();
		view.Hear({ TogetherWord::kAsked, KISS, C, 7, 0 }, now);
		CHECK((!view.AskedBy() && !view.Answer(true, now) && !view.Answer(false, now)));
		view.Hear({ TogetherWord::kAsked, KISS, B, 8, 0 }, now);
		REQUIRE(view.AskedBy());
		CHECK(view.AskedBy()->playerId == B);
		view.Stop();
		CHECK(view.AskedBy()->playerId == C);
	}
	// It begins without our yes: the server has it in the hug's place, so we are in neither.
	{
		auto view = hugging();
		CHECK((view.Hear({ TogetherWord::kBegun, KISS, B, 6, 0 }, now) == Together{ TogetherWord::kStop, KISS, B, 6, 0 }));
		CHECK(!view.Now());
	}
}

TEST("together, a game: every kind has lines of its own")
{
	for (const auto text : { &TogetherRules::AsksText, &TogetherRules::WantsText }) {
		std::set<std::string> texts;
		for (const auto kind : { FIVE, HUG, HANDS, KISS }) {
			texts.insert(text(kind));
		}
		CHECK(texts.size() == 4);
	}
}

TEST("together, a game: asked by two, we answer the first, then the next, and a question that is over is gone")
{
	TogetherRules::View view;
	const auto          now = TogetherRules::Clock::now();
	CHECK(!view.Answer(true, now));
	view.Hear({ TogetherWord::kAsked, HUG, A, 1, 0 }, now);
	view.Hear({ TogetherWord::kAsked, HANDS, C, 2, 0 }, now);
	view.Hear({ TogetherWord::kAsked, FIVE, B, 3, 0 }, now);
	REQUIRE(view.AskedBy());
	CHECK(view.AskedBy()->playerId == A);
	view.Hear({ TogetherWord::kOver, HUG, A, 1, 0 }, now);
	REQUIRE(view.AskedBy());
	CHECK(view.AskedBy()->playerId == C);
	CHECK((view.Answer(false, now) == Together{ TogetherWord::kNo, HANDS, C, 2, 0 }));
	CHECK((view.Answer(true, now) == Together{ TogetherWord::kYes, FIVE, B, 3, 0 }));
	CHECK(!view.AskedBy());  // answered: not asked again
	CHECK(!view.Now());      // the server's word begins it
	CHECK(!view.Hear({ TogetherWord::kBegun, FIVE, B, 3, 0 }, now));
	CHECK(view.Now());
}

TEST("together, a game: one that begins after we took it back, or loaded a save, is stopped by its number")
{
	const auto now = TogetherRules::Clock::now();
	const Together stop{ TogetherWord::kStop, HUG, B, 9, 0 };
	{
		TogetherRules::View view;
		const auto          ask = view.Ask(B, HUG, now);
		CHECK(view.Stop());
		CHECK(view.Hear({ TogetherWord::kBegun, HUG, B, 9, ask->ask }, now) == stop);
		CHECK(!view.Now());
	}
	{
		TogetherRules::View view;
		view.Hear({ TogetherWord::kAsked, HUG, B, 9, 0 }, now);
		CHECK(view.Hear({ TogetherWord::kBegun, HUG, B, 9, 0 }, now) == stop);  // without our yes
		view.Hear({ TogetherWord::kAsked, HUG, B, 9, 0 }, now);
		CHECK(view.Answer(true, now));
		CHECK(view.Stop());
		CHECK(view.Hear({ TogetherWord::kBegun, HUG, B, 9, 0 }, now) == stop);
	}
	{
		TogetherRules::View view;
		const auto          ask = view.Ask(B, HUG, now);
		view.Reset();
		CHECK(view.Ask(B, HUG, now)->ask != ask->ask);
		CHECK(view.Hear({ TogetherWord::kBegun, HUG, B, 9, ask->ask }, now) == stop);
		CHECK(view.Asking());
	}
}

TEST("together, a game: with no word from the server, a friend's leaving and the time still end it")
{
	const auto          now = TogetherRules::Clock::now();
	TogetherRules::View view;
	const auto          begin = [&](TogetherKind a_kind) { view.Hear({ TogetherWord::kBegun, a_kind, B, 9, view.Ask(B, a_kind, now)->ask }, now); };
	begin(HUG);
	view.Gone(C);
	CHECK(view.Now());
	view.Gone(B);
	CHECK(!view.Now());
	begin(FIVE);
	view.Tick(now + Protocol::HIGH_FIVE_LASTS + TogetherRules::SLACK - 1ms);
	CHECK(view.Now());
	view.Tick(now + Protocol::HIGH_FIVE_LASTS + TogetherRules::SLACK);
	CHECK(!view.Now());
	begin(HANDS);
	view.Tick(now + 1h);
	CHECK(view.Now());
	view.Reset();
	view.Ask(B, HUG, now);
	view.Hear({ TogetherWord::kAsked, HUG, C, 10, 0 }, now);
	view.Tick(now + Protocol::TOGETHER_ASK_LASTS + TogetherRules::SLACK - 1ms);
	CHECK((view.Asking() && view.AskedBy()));
	view.Tick(now + Protocol::TOGETHER_ASK_LASTS + TogetherRules::SLACK);
	CHECK((!view.Asking() && !view.AskedBy()));
}

// ---- both sides, with everything on its way ------------------------------------------

namespace
{
	// Four games and the server, each line between them in order but as slow as it likes. Who leaves loses what was on
	// their lines both ways.
	struct Crossing
	{
		struct Item
		{
			enum class What
			{
				kWord,
				kLoaded,  // to the server: a save was loaded
				kLeft,    // to a game: a friend left
			} what = What::kWord;
			Together      message;
			std::uint32_t player = 0;
		};
		struct Game
		{
			TogetherRules::View view;
			std::deque<Item>    up, down;
			Place               place = Table::At(0);
			bool                here = true;
		};
		std::map<std::uint32_t, Game> games;
		TogetherBook::Book            book{ [this](std::uint32_t a_id) { return games.contains(a_id) && games.at(a_id).here ? std::optional{ games.at(a_id).place } : std::nullopt; } };
		Clock::time_point             now = Clock::now();
		std::mt19937                  random;
		std::size_t                   begun = 0, sentBack = 0, wentOn = 0;

		explicit Crossing(unsigned a_seed) :
			random(a_seed)
		{
			for (std::uint32_t id = 1; id <= 4; ++id) {
				games[id];
			}
		}

		void Say(Game& a_game, const std::optional<Together>& a_message)
		{
			if (a_message) {
				a_game.up.push_back({ .message = *a_message });
			}
		}
		void Pass(const std::vector<TogetherBook::Word>& a_words)
		{
			for (const auto& word : a_words) {
				begun += word.message.word == TogetherWord::kBegun;
				if (auto& to = games.at(word.to); to.here) {
					to.down.push_back({ .message = word.message });
				}
			}
		}
		void Up(std::uint32_t a_id)
		{
			auto&                           game = games.at(a_id);
			std::vector<TogetherBook::Word> words;
			if (game.up.empty()) {
				return;
			}
			const auto item = game.up.front();
			game.up.pop_front();
			if (item.what == Item::What::kLoaded) {
				book.Away(a_id, words);
			} else {
				book.Hear(a_id, item.message, now, words);
			}
			Pass(words);
		}
		void Down(std::uint32_t a_id)
		{
			auto& game = games.at(a_id);
			if (game.down.empty()) {
				return;
			}
			const auto item = game.down.front();
			game.down.pop_front();
			if (item.what == Item::What::kLeft) {
				game.view.Gone(item.player);
				return;
			}
			const bool hug = game.view.Now() && game.view.Now()->kind == HUG;
			const auto back = game.view.Hear(item.message, now);
			wentOn += hug && game.view.Now() && game.view.Now()->kind == KISS;
			sentBack += back.has_value();
			Say(game, back);
		}
		void Leave(std::uint32_t a_id)
		{
			auto& game = games.at(a_id);
			game.here = false;
			game.up.clear();
			game.down.clear();
			game.view.Reset();
			std::vector<TogetherBook::Word> words;
			book.Away(a_id, words);
			Pass(words);
			for (auto& [id, other] : games) {
				if (other.here) {
					other.down.push_back({ .what = Item::What::kLeft, .player = a_id });
				}
			}
		}
		void Look()
		{
			std::vector<TogetherBook::Word> words;
			book.Tick(now, words);
			Pass(words);
			for (auto& [id, game] : games) {
				game.view.Tick(now);
			}
		}
		void Step()
		{
			const auto id = 1 + random() % 4;
			auto&      game = games.at(id);
			switch (random() % 20) {
			case 0:
				if (game.here) {
					Leave(id);
				}
				break;
			case 1:
				if (game.here) {
					game.view.Reset();
					game.up.push_back({ .what = Item::What::kLoaded });
				}
				break;
			case 2:
				game.place.up = !game.place.up;
				break;
			case 3:
				game.place.x = static_cast<float>(random() % 4) * 100.0f;
				break;
			case 4:
				now += std::chrono::milliseconds(random() % 4000);
				Look();
				break;
			case 5:
			case 6:
				if (game.here) {
					Say(game, game.view.Stop());
				}
				break;
			case 7:
			case 8:
			case 9:
				if (const auto& with = game.view.Now(); game.here && with && with->kind == HUG) {
					Say(game, game.view.Ask(with->playerId, KISS, now));
				} else if (game.here) {
					Say(game, game.view.Ask(1 + random() % 4, static_cast<TogetherKind>(1 + random() % 4), now));
				}
				break;
			case 10:
			case 11:
			case 12:
				if (game.here) {
					Say(game, game.view.Answer(random() % 4 != 0, now));
				}
				break;
			case 13:
			case 14:
			case 15:
			case 16:
				Up(id);
				break;
			default:
				Down(id);
				break;
			}
			// They come back, and stand up again.
			if (!game.here && random() % 3 == 0) {
				game.here = true;
			}
			if (!game.place.up && random() % 3 == 0) {
				game.place.up = true;
			}
		}
		// Everything on its way arrives.
		void Settle()
		{
			Look();
			while (std::ranges::any_of(games, [](const auto& a_entry) { return !a_entry.second.up.empty() || !a_entry.second.down.empty(); })) {
				for (std::uint32_t id = 1; id <= 4; ++id) {
					Up(id);
					Down(id);
				}
			}
		}
		// Every game shows what the server has, and the two of each pair each other.
		[[nodiscard]] bool Agree() const
		{
			return std::ranges::all_of(games, [&](const auto& a_entry) {
				const auto& [id, game] = a_entry;
				const auto& with = game.view.Now();
				if (!game.here || !with) {
					return book.In(id) == 0;
				}
				const auto& other = games.at(with->playerId);
				return with->number == book.In(id) && other.here && other.view.Now() && other.view.Now()->playerId == id && other.view.Now()->number == with->number && other.view.Now()->kind == with->kind;
			});
		}
	};
}

TEST("together: however words cross, get lost with who leaves, or meet a load, both sides agree in the end and a stop leaves nobody in one")
{
	std::size_t begun = 0, sentBack = 0, inOne = 0, wentOn = 0;
	for (unsigned seed = 1; seed <= 3000; ++seed) {
		Crossing c{ seed };
		for (int round = 0; round < 4; ++round) {
			for (int i = 0; i < 60; ++i) {
				c.Step();
				// The lines are quick in some runs and slow in others.
				for (unsigned quick = 0; quick < seed % 4 * 3; ++quick) {
					const auto id = 1 + c.random() % 4;
					c.random() % 2 != 0 ? c.Up(id) : c.Down(id);
				}
			}
			c.Settle();
			if (!c.Agree()) {
				Test::Fail(__FILE__, __LINE__, std::format("seed {} round {}: a game shows something else than the server has", seed, round));
				return;
			}
			inOne += std::ranges::count_if(c.games, [](const auto& a_entry) { return a_entry.second.view.Now().has_value(); });
		}
		for (int i = 0; i < 40; ++i) {
			c.Step();
		}
		// Each wants out, with all that on its way.
		for (auto& [id, game] : c.games) {
			if (game.here) {
				c.Say(game, game.view.Stop());
				CHECK(!game.view.Now());
			}
		}
		c.Settle();
		for (const auto& [id, game] : c.games) {
			if (game.view.Now() || c.book.In(id) != 0) {
				Test::Fail(__FILE__, __LINE__, std::format("seed {}: player {} is left in one", seed, id));
				return;
			}
		}
		begun += c.begun;
		sentBack += c.sentBack;
		wentOn += c.wentOn;
	}
	// It was put to the test: many began, some after the asker had taken it back, some held at a look, and hugs became kisses.
	CHECK(wentOn > 100);
	CHECK(begun > 3000);
	CHECK(sentBack > 100);
	CHECK(inOne > 500);
}

// ---- a real server --------------------------------------------------------------------

namespace
{
	struct Room
	{
		Fixture                        f;
		std::map<PeerId, std::uint32_t> ids;
		std::uint32_t                  sequence = 0;
		std::uint32_t                  asks = 0;

		Room()
		{
			f.HoldClock();
			for (const PeerId peer : { 1, 2, 3 }) {
				Enter(peer);
			}
			Clear(f, { 1, 2, 3 });
		}
		void Enter(PeerId a_peer)
		{
			ids[a_peer] = JoinAs(f, a_peer, std::format("Player {}", a_peer), 100 + a_peer);
			Stand(a_peer, 0.0f);
			Health(a_peer, 100);
		}
		void Stand(PeerId a_peer, float a_x, std::uint32_t a_cell = 0)
		{
			Protocol::PlayerState state;
			state.sequence = ++sequence;
			state.cell = a_cell;
			state.worldspace = a_cell == 0 ? 0x3C : 0;
			state.x = a_x;
			f.fake->Deliver(a_peer, Protocol::Encode(state));
		}
		void Health(PeerId a_peer, std::uint8_t a_health)
		{
			Protocol::PlayerStatus status;
			status.health = a_health;
			status.level = 5;
			f.fake->Deliver(a_peer, Protocol::Encode(status, MT::kReportStatus));
		}
		void Say(PeerId a_from, TogetherWord a_word, TogetherKind a_kind, PeerId a_to, std::uint32_t a_number = 0)
		{
			f.fake->Deliver(a_from, Protocol::Encode(Together{ a_word, a_kind, ids.at(a_to), a_number, a_word == TogetherWord::kAsk ? ++asks : 0 }, MT::kReportTogether));
		}
		std::vector<Together> Told(PeerId a_peer) { return Decoded(Received(f, a_peer), MT::kTogether, Protocol::DecodeTogether); }
		// The server's next look at every pair.
		void Look()
		{
			Sync(f, 3);
			f.Advance(20ms);
			Sync(f, 3);
			Sync(f, 3);
		}
		std::uint32_t Begin(TogetherKind a_kind = HUG)
		{
			f.Advance(12s);  // whatever was asked before is long over
			Look();
			Clear(f, { 1, 2, 3 });
			Say(1, TogetherWord::kAsk, a_kind, 2);
			const auto asked = Told(2);
			REQUIRE((asked.size() == 1 && asked[0].word == TogetherWord::kAsked));
			Say(2, TogetherWord::kYes, a_kind, 1, asked[0].number);
			const auto one = Told(1), other = Told(2);
			REQUIRE((one.size() == 1 && one[0] == Together{ TogetherWord::kBegun, a_kind, ids.at(2), asked[0].number, asks }));
			REQUIRE((other.size() == 1 && other[0] == Together{ TogetherWord::kBegun, a_kind, ids.at(1), asked[0].number, 0 }));
			CHECK(Told(3).empty());
			return asked[0].number;
		}
		bool HearsOver(PeerId a_peer, PeerId a_with, std::uint32_t a_number)
		{
			return Told(a_peer) == std::vector{ Together{ TogetherWord::kOver, HUG, ids.at(a_with), a_number, 0 } };
		}
	};
}

TEST("server session: a hug is asked, begun and stopped between the two alone")
{
	Room       r;
	const auto number = r.Begin();
	r.Say(3, TogetherWord::kStop, HUG, 1, number);
	r.Look();
	CHECK(r.Told(1).empty());
	r.Say(2, TogetherWord::kStop, HUG, 1, number);
	CHECK(r.HearsOver(1, 2, number));
	CHECK(r.HearsOver(2, 1, number));
	CHECK(r.Told(3).empty());
	const auto next = r.Begin(HANDS);
	r.Say(1, TogetherWord::kStop, HUG, 2, number);  // late
	r.Look();
	CHECK((r.Told(1).empty() && r.Told(2).empty() && next != number));
	r.Say(1, TogetherWord::kStop, HANDS, 2);
	const auto five = r.Begin(FIVE);
	r.f.Advance(3s);  // ends by itself
	r.Look();
	CHECK((r.Told(1) == std::vector{ Together{ TogetherWord::kOver, FIVE, r.ids.at(2), five, 0 } }));
	CHECK((r.Told(2) == std::vector{ Together{ TogetherWord::kOver, FIVE, r.ids.at(1), five, 0 } }));
}

TEST("server session: a kiss is asked and begun between the two alone, from nothing or in their hug, and a third sees it")
{
	Room       r;
	const auto number = r.Begin(KISS);
	r.Say(2, TogetherWord::kStop, KISS, 1);
	CHECK((r.Told(1) == std::vector{ Together{ TogetherWord::kOver, KISS, r.ids.at(2), number, 0 } }));
	const auto hug = r.Begin();
	r.Say(2, TogetherWord::kAsk, KISS, 1);
	const auto asked = r.Told(1);
	REQUIRE((asked.size() == 1 && asked[0].word == TogetherWord::kAsked && asked[0].kind == KISS && asked[0].number != hug));
	r.Say(1, TogetherWord::kYes, KISS, 2, asked[0].number);
	CHECK((r.Told(2) == std::vector{ Together{ TogetherWord::kBegun, KISS, r.ids.at(1), asked[0].number, r.asks } }));
	CHECK((r.Told(1) == std::vector{ Together{ TogetherWord::kBegun, KISS, r.ids.at(2), asked[0].number, 0 } }));
	CHECK(r.Told(3).empty());
	// What their figures show goes to everyone else.
	for (const auto action : { Protocol::ShotAction::kKissLeft, Protocol::ShotAction::kKissRight }) {
		Clear(r.f, { 1, 2, 3 });
		r.f.fake->Deliver(1, Protocol::Encode(Protocol::Shot{ 0, 0, action }, MT::kReportShot));
		const auto seen = Decoded(Received(r.f, 3), MT::kShotFired, Protocol::DecodeShot);
		REQUIRE(seen.size() == 1);
		CHECK((seen[0].playerId == r.ids.at(1) && seen[0].refId == 0 && seen[0].action == action));
	}
	r.Say(1, TogetherWord::kStop, KISS, 2);
	CHECK((r.Told(2) == std::vector{ Together{ TogetherWord::kOver, KISS, r.ids.at(1), asked[0].number, 0 } }));
}

TEST("server session: every way out of a hug ends it for the one left behind")
{
	Room r;
	const auto over = [&](const char* a_how, const auto& a_leave, bool a_look) {
		const auto number = r.Begin();
		a_leave();
		if (a_look) {
			r.Look();
		}
		if (!r.HearsOver(1, 2, number)) {
			Test::Fail(__FILE__, __LINE__, a_how);
		}
	};
	const auto back = [&] {
		r.Stand(2, 0.0f);
		r.Health(2, 100);
		Clear(r.f, { 1, 2, 3 });
	};
	over("down", [&] { r.Health(2, 0); }, true);
	back();
	over("walked off", [&] { r.Stand(2, 301.0f); }, true);
	back();
	over("through a door", [&] { r.Stand(2, 0.0f, 0x1234); }, true);
	back();
	over("a loading screen", [&] { r.f.fake->Deliver(2, Protocol::Encode(Protocol::Loading{}, MT::kReportLoading)); }, false);
	back();
	over("a save loaded", [&] { r.f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{})); }, false);
	back();
	over("the game restarted", [&] { r.f.fake->Deliver(2, Protocol::Encode(Fixture::MakeHello("Player 2", 102))); }, false);
	back();
	over("the game restarted, its hello waiting its turn", [&] {
		Protocol::WorldRequest gap;
		gap.reason = Protocol::WorldRequest::kGap;  // uses up what it may ask for, and is no load
		for (int i = 0; i < 20; ++i) {
			r.f.fake->Deliver(2, Protocol::Encode(gap));
		}
		CHECK(r.Told(1).empty());
		r.f.fake->Deliver(2, Protocol::Encode(Fixture::MakeHello("Player 2", 102)));
	}, false);
	CHECK(r.f.Logged("says hello too often"));
	r.f.Advance(10min);
	r.Look();
	back();
	// Gone with words of theirs still on the way, and back under the same id.
	const auto id = r.ids.at(2);
	over("left", [&] { r.f.fake->Drop(2); }, false);
	r.Enter(2);
	CHECK(r.ids.at(2) == id);
	Clear(r.f, { 1, 2, 3 });
	// Back on a new connection before the old one is known to be dead.
	const auto number = r.Begin();
	r.ids[4] = JoinAs(r.f, 4, "Player 2", 102);
	CHECK(r.ids.at(4) == id);
	CHECK(r.HearsOver(1, 2, number));
}

TEST("server session: a stop and an answer get through though the player has sent far too much")
{
	Room r;
	for (const bool stop : { true, false }) {
		const auto number = stop ? r.Begin() : 0u;
		std::uint32_t asked = 0;
		if (!stop) {
			r.f.Advance(12s);
			r.Look();
			Clear(r.f, { 1, 2, 3 });
			r.Say(1, TogetherWord::kAsk, HUG, 2);
			asked = r.Told(2).at(0).number;
		}
		for (int i = 0; i < 3000; ++i) {
			r.Say(2, TogetherWord::kAsk, HUG, 3);
		}
		r.Say(2, stop ? TogetherWord::kStop : TogetherWord::kYes, HUG, 1, stop ? number : asked);
		const auto told = r.Told(1);
		CHECK((told.size() == 1 && told[0].word == (stop ? TogetherWord::kOver : TogetherWord::kBegun)));
		r.Say(2, TogetherWord::kStop, HUG, 1);
	}
	// And the one they pestered heard no more than the asks a player has.
	CHECK(std::ranges::count(r.Told(3), TogetherWord::kAsked, &Together::word) <= 2 * Protocol::TOGETHER_ASK_BURST);
}

TEST("protocol: a word about a hug goes round, and one with a word or a kind there isn't is refused")
{
	CHECK(Protocol::DecodeTogether(Protocol::Encode(Together{ TogetherWord::kAsk, KISS, 2, 0, 7 }, MT::kReportTogether))->kind == KISS);
	const Together message{ TogetherWord::kBegun, HANDS, 2, 0xFFFFFFFF, 7 };
	const auto     packet = Protocol::Encode(message, MT::kTogether);
	CHECK((packet.size() == 17 && packet[0] == 255));
	CHECK(Protocol::DecodeTogether(packet) == message);
	for (const auto& [at, value] : { std::pair{ 3, 0 }, std::pair{ 3, 10 }, std::pair{ 4, 5 }, std::pair{ 4, 255 } }) {
		auto broken = packet;
		broken[static_cast<std::size_t>(at)] = static_cast<std::uint8_t>(value);
		CHECK(!Protocol::DecodeTogether(broken));
	}
	auto longer = packet;
	longer.push_back(0);
	CHECK(!Protocol::DecodeTogether(longer));
	CHECK(!Protocol::DecodeTogether(std::span{ packet }.first(packet.size() - 1)));
}
