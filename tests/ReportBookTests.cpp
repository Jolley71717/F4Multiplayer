// Friends' logs in one bug report: the wire, the server's rules (common/ReportBook.h) and a real server.

#include "ServerFixture.h"

#include "ReportBook.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;
using Protocol::ReportAnswer;
using Protocol::ReportPiece;
using Protocol::ReportWord;
using Bytes = std::vector<std::uint8_t>;

namespace
{
	constexpr std::uint32_t ANN = 1, BEN = 2, CAT = 3, DAN = 4;
	constexpr auto          FULL = static_cast<std::uint32_t>(Protocol::MAX_REPORT_PIECE);

	const auto T0 = ReportBook::Clock::time_point{} + 1h;

	bool Same(const ReportBook::Word& a_word, std::uint32_t a_to, std::uint32_t a_about, ReportWord a_what)
	{
		return a_word.to == a_to && a_word.answer.playerId == a_about && a_word.answer.word == a_what;
	}

	struct Table
	{
		ReportBook::Book              book;
		std::vector<ReportBook::Word> words;
		std::uint32_t                 ask = 0;

		explicit Table(std::vector<ReportBook::Friend> a_friends = { { BEN }, { CAT }, { DAN } }) { ask = book.Ask(ANN, a_friends, T0, words); }

		bool Says(std::uint32_t a_player, ReportWord a_word, std::uint32_t a_size = 0, ReportBook::Clock::time_point a_now = T0)
		{
			words.clear();
			return book.Answer(a_player, { ask, 0, a_word, a_size }, a_now, words);
		}

		std::uint32_t Sends(std::uint32_t a_player, std::uint32_t a_offset, std::size_t a_length, ReportBook::Clock::time_point a_now = T0)
		{
			words.clear();
			const ReportPiece piece{ ask, 0, a_offset, Bytes(a_length, 'x') };
			return book.Piece(a_player, &piece, a_now, words);
		}

		void Tick(ReportBook::Clock::time_point a_now)
		{
			words.clear();
			book.Tick(a_now, words);
		}

		[[nodiscard]] bool Said(std::uint32_t a_to, std::uint32_t a_about, ReportWord a_what) const
		{
			return std::ranges::any_of(words, [&](const auto& a_word) { return Same(a_word, a_to, a_about, a_what); });
		}
	};

	std::vector<ReportAnswer> Answers(const std::vector<Bytes>& a_packets)
	{
		return Decoded(a_packets, MT::kReportAnswer, Protocol::DecodeReportAnswer);
	}

	bool Has(const std::vector<ReportAnswer>& a_answers, std::uint32_t a_about, ReportWord a_word)
	{
		return std::ranges::any_of(a_answers, [&](const auto& a_answer) { return a_answer.playerId == a_about && a_answer.word == a_word; });
	}
}

TEST("friends' logs: the messages read back as written, and refuse what no side sends")
{
	using namespace Protocol;
	const auto piece = DecodeReportPiece(Encode(ReportPiece{ 3, 2, FULL, { 'a', 0, '\n' } }));
	REQUIRE(piece);
	CHECK(piece->ask == 3 && piece->playerId == 2 && piece->offset == FULL);
	CHECK((piece->data == Bytes{ 'a', 0, '\n' }));
	const auto yes = DecodeReportAnswer(Encode(ReportAnswer{ 3, 2, ReportWord::kYes, 77 }));
	REQUIRE(yes);
	CHECK(yes->ask == 3 && yes->playerId == 2 && yes->word == ReportWord::kYes && yes->size == 77);
	CHECK(DecodeReportAnswer(Encode(ReportAnswer{ 0, 2, ReportWord::kRefused })));

	CHECK(!DecodeReportAnswer(Encode(ReportAnswer{ 3, 2, ReportWord::kYes, 0 })));
	CHECK(!DecodeReportAnswer(Encode(ReportAnswer{ 3, 2, ReportWord::kNo, 5 })));
	CHECK(!DecodeReportAnswer(Encode(ReportAnswer{ 0, 2, ReportWord::kNo })));
	CHECK(DecodeReportAnswer(Encode(ReportAnswer{ 3, 2, ReportWord::kYes, static_cast<std::uint32_t>(MAX_REPORT_BYTES) })));
	CHECK(!DecodeReportAnswer(Encode(ReportAnswer{ 3, 2, ReportWord::kYes, static_cast<std::uint32_t>(MAX_REPORT_BYTES) + 1 })));
	CHECK(!DecodeReportPiece(Encode(ReportPiece{ 3, 2, 0, {} })));
	CHECK(!DecodeReportPiece(Encode(ReportPiece{ 3, 2, 0, Bytes(MAX_REPORT_PIECE + 1, 'a') })));
	CHECK(DecodeReportPiece(Encode(ReportPiece{ 3, 2, static_cast<std::uint32_t>(MAX_REPORT_BYTES) - 1, { 'a' } })));
	CHECK(!DecodeReportPiece(Encode(ReportPiece{ 3, 2, static_cast<std::uint32_t>(MAX_REPORT_BYTES), { 'a' } })));
	CHECK(!DecodeReportPiece(Encode(ReportPiece{ 3, 2, 0xFFFFFFFF, { 'a', 'b' } })));
	CHECK(!DecodeReportAsked(Encode(ReportAsked{ 0, 2, true })));
	CHECK(!DecodeReportAsked(Encode(ReportAsked{ 1, 0, true })));
}

TEST("friends' logs: one friend sends at a time, in the order they said yes, and the ask is over after the last")
{
	Table t;
	CHECK(t.Said(ANN, BEN, ReportWord::kAsked) && t.Said(ANN, CAT, ReportWord::kAsked) && t.Said(ANN, DAN, ReportWord::kAsked));
	CHECK(t.book.Open());

	CHECK(t.Says(CAT, ReportWord::kYes, FULL + 10));
	CHECK(t.Said(ANN, CAT, ReportWord::kYes));
	CHECK(t.Said(CAT, CAT, ReportWord::kBegin) && t.Said(ANN, CAT, ReportWord::kBegin));
	CHECK(t.Says(BEN, ReportWord::kYes, 5));
	CHECK(!t.Said(BEN, BEN, ReportWord::kBegin));
	CHECK(t.Says(DAN, ReportWord::kNo));
	CHECK(t.Said(ANN, DAN, ReportWord::kNo));

	CHECK(t.Sends(BEN, 0, 5) == 0);  // not their turn
	CHECK(t.words.empty());
	CHECK(t.Sends(DAN, 0, 5) == 0);  // said no
	CHECK(t.Sends(CAT, 0, FULL) == ANN);
	CHECK(t.words.empty());
	CHECK(t.Sends(CAT, FULL, 10) == ANN);
	CHECK(t.Said(BEN, BEN, ReportWord::kBegin));
	CHECK(t.Sends(CAT, FULL + 10, 1) == 0);  // theirs is whole
	CHECK(t.Sends(BEN, 0, 5) == ANN);
	CHECK(!t.book.Open());
}

TEST("friends' logs: a player who wasn't asked, answered before or answers another ask changes nothing")
{
	Table t{ { { BEN }, { CAT, true } } };
	CHECK(t.Said(ANN, CAT, ReportWord::kNo));  // said no a while ago: not asked again
	CHECK(!t.book.Asks(CAT));
	CHECK(!t.Says(CAT, ReportWord::kYes, 5));
	CHECK(!t.Says(DAN, ReportWord::kYes, 5));
	CHECK(!t.Says(ANN, ReportWord::kYes, 5));
	CHECK(!t.Says(BEN, ReportWord::kBegin));
	CHECK(!t.Says(BEN, ReportWord::kStopped));
	++t.ask;
	CHECK(!t.Says(BEN, ReportWord::kYes, 5));
	--t.ask;
	CHECK(t.Says(BEN, ReportWord::kYes, 5));
	CHECK(!t.Says(BEN, ReportWord::kYes, 9));
	CHECK(!t.Says(BEN, ReportWord::kNo));
	++t.ask;
	CHECK(t.Sends(BEN, 0, 5) == 0);  // a piece of another ask is dropped, and costs the turn nothing
	--t.ask;
	CHECK(t.Sends(BEN, 0, 5) == ANN);
}

TEST("friends' logs: a piece out of place, short, too long or unreadable ends the turn, and the next begins")
{
	struct Bad
	{
		std::uint32_t offset;
		std::size_t   length;
	};
	for (const auto& bad : { Bad{ FULL, FULL }, Bad{ 1, FULL }, Bad{ 0, 100 }, Bad{ 0, 0 } }) {
		Table t;
		t.Says(BEN, ReportWord::kYes, 3 * FULL);
		t.Says(CAT, ReportWord::kYes, 5);
		CHECK(t.Sends(BEN, bad.offset, bad.length) == 0);
		CHECK(t.Said(ANN, BEN, ReportWord::kStopped) && t.Said(BEN, BEN, ReportWord::kStopped));
		CHECK(t.Said(CAT, CAT, ReportWord::kBegin));
		CHECK(t.Sends(BEN, 0, FULL) == 0);
	}
	Table t;
	t.Says(BEN, ReportWord::kYes, 5);
	CHECK(t.Sends(BEN, 0, 6) == 0);  // more than they said
	CHECK(t.Said(ANN, BEN, ReportWord::kStopped));
	t.Says(CAT, ReportWord::kYes, 5);
	t.words.clear();
	CHECK(t.book.Piece(CAT, nullptr, T0, t.words) == 0);
	CHECK(t.Said(ANN, CAT, ReportWord::kStopped));
}

TEST("friends' logs: pieces faster than the pace end the turn; at a game's own pace a whole report goes through")
{
	Table fast;
	fast.Says(BEN, ReportWord::kYes, static_cast<std::uint32_t>(Protocol::MAX_REPORT_BYTES));
	std::uint32_t sent = 0;
	while (fast.Sends(BEN, sent * FULL, FULL) == ANN) {
		++sent;
	}
	CHECK(sent == static_cast<std::uint32_t>(ReportBook::PIECE_BURST));
	CHECK(fast.Said(ANN, BEN, ReportWord::kStopped));

	Table t{ { { BEN } } };
	t.Says(BEN, ReportWord::kYes, static_cast<std::uint32_t>(Protocol::MAX_REPORT_BYTES));
	const auto pieces = static_cast<std::uint32_t>(Protocol::MAX_REPORT_BYTES / Protocol::MAX_REPORT_PIECE);
	for (std::uint32_t i = 0; i < pieces; ++i) {
		REQUIRE(t.Sends(BEN, i * FULL, FULL, T0 + i * 250ms) == ANN);
		t.Tick(T0 + i * 250ms);
		CHECK(t.words.empty());
	}
	CHECK(!t.book.Open());
}

TEST("friends' logs: the turn passes on when the sender goes silent, stops or leaves; waiting for it costs the others nothing")
{
	Table t;
	t.Says(BEN, ReportWord::kYes, 3 * FULL);
	t.Says(CAT, ReportWord::kYes, 3 * FULL);
	t.Says(DAN, ReportWord::kYes, 3 * FULL);
	CHECK(t.Sends(BEN, 0, FULL, T0 + 10s) == ANN);
	t.Tick(T0 + 10s + ReportBook::SILENCE - 1ms);
	CHECK(t.words.empty());
	const auto silent = T0 + 10s + ReportBook::SILENCE;
	t.Tick(silent);
	CHECK(t.Said(ANN, BEN, ReportWord::kStopped) && t.Said(BEN, BEN, ReportWord::kStopped));
	CHECK(t.Said(CAT, CAT, ReportWord::kBegin));  // over a minute without a word of theirs, and still their turn now
	CHECK(t.Says(CAT, ReportWord::kStopped, 0, silent));
	CHECK(t.Said(ANN, CAT, ReportWord::kStopped) && t.Said(DAN, DAN, ReportWord::kBegin));
	t.words.clear();
	t.book.Left(DAN, silent, t.words);
	CHECK(t.Said(ANN, DAN, ReportWord::kStopped));
	CHECK(!t.book.Open());
}

TEST("friends' logs: a sender's long loading screen doesn't cost them their turn")
{
	// Their game sends nothing while it loads, 45 s on a slow PC, and goes on from the next piece.
	Table t{ { { BEN }, { CAT } } };
	t.Says(BEN, ReportWord::kYes, 3 * FULL);
	t.Says(CAT, ReportWord::kYes, FULL);
	CHECK(t.Sends(BEN, 0, FULL, T0) == ANN);
	t.words.clear();
	for (auto now = T0; now <= T0 + 45s; now += 1s) {
		t.Tick(now);
		CHECK(t.words.empty());
	}
	CHECK(t.book.Sends(BEN));
	CHECK(t.Sends(BEN, FULL, FULL, T0 + 45s) == ANN);
	t.Tick(T0 + 90s);  // the wait counts from the last piece, not the first
	CHECK(t.Sends(BEN, 2 * FULL, FULL, T0 + 90s) == ANN);
	CHECK(t.Said(CAT, CAT, ReportWord::kBegin));
}

TEST("friends' logs: a turn has an end however steadily its pieces trickle")
{
	Table t{ { { BEN } } };
	t.Says(BEN, ReportWord::kYes, static_cast<std::uint32_t>(Protocol::MAX_REPORT_BYTES));
	std::uint32_t sent = 0;
	auto          now = T0;
	while (t.book.Open() && now < T0 + 1h) {
		t.Sends(BEN, sent++ * FULL, FULL, now);
		now += 14s;
		t.Tick(now);
	}
	CHECK(now >= T0 + ReportBook::TURN && now < T0 + ReportBook::TURN + 14s);
}

TEST("friends' logs: a question nobody answers lapses, and a late yes sends nothing")
{
	Table t;
	t.Says(BEN, ReportWord::kYes, 3 * FULL);
	t.Tick(T0 + ReportBook::SILENCE - 1ms);
	for (std::uint32_t i = 0; i < 3; ++i) {
		CHECK(t.Sends(BEN, i * FULL, FULL, T0 + 10s) == ANN);
	}
	t.Tick(T0 + ReportBook::ANSWER_WITHIN - 1ms);
	CHECK(t.words.empty());
	CHECK(t.book.Open());
	t.Tick(T0 + ReportBook::ANSWER_WITHIN);
	CHECK(t.Said(ANN, CAT, ReportWord::kNoAnswer) && t.Said(CAT, CAT, ReportWord::kNoAnswer));
	CHECK(!t.book.Open());
	CHECK(!t.Says(CAT, ReportWord::kYes, 5, T0 + ReportBook::ANSWER_WITHIN));
	CHECK(t.Sends(CAT, 0, 5) == 0);
}

TEST("friends' logs: the asker leaving ends it for everyone")
{
	Table t;
	t.Says(BEN, ReportWord::kYes, 3 * FULL);
	t.Says(CAT, ReportWord::kNo);
	t.words.clear();
	t.book.Left(ANN, T0, t.words);
	CHECK(t.Said(BEN, BEN, ReportWord::kStopped) && t.Said(DAN, DAN, ReportWord::kStopped));
	CHECK(!t.Said(CAT, CAT, ReportWord::kStopped));
	CHECK(!t.book.Open());
	CHECK(t.Sends(BEN, 0, FULL) == 0);
}

TEST("friends' logs: a dedicated server marks the moment, asks each player and passes a report to the asker alone")
{
	Fixture    f;
	const auto ann = JoinAs(f, 1, "Ann", 0xA1);
	const auto ben = JoinAs(f, 2, "Ben", 0xB2);
	const auto cat = JoinAs(f, 3, "Cat", 0xC3);
	Clear(f, { 1, 2, 3 });

	// Nobody was asked yet: a yes and a piece go nowhere.
	f.fake->Deliver(2, Protocol::Encode(ReportAnswer{ 1, 0, ReportWord::kYes, 3 }));
	f.fake->Deliver(2, Protocol::Encode(ReportPiece{ 1, 0, 0, { 'l', 'o', 'g' } }));
	CHECK(Count(Received(f, 1), MT::kReportPiece) == 0);

	f.fake->Deliver(1, Protocol::Encode(Protocol::ReportAsk{}));
	CHECK(f.LoggedSoon(std::format("Bug report mark 1, asked by player {}", ann)));
	const auto toAnn = Received(f, 1);
	const auto annAsked = Decoded(toAnn, MT::kReportAsked, Protocol::DecodeReportAsked);
	REQUIRE(annAsked.size() == 1);
	CHECK(annAsked[0].ask == 1 && annAsked[0].playerId == ann && !annAsked[0].asked);
	CHECK(Has(Answers(toAnn), ben, ReportWord::kAsked) && Has(Answers(toAnn), cat, ReportWord::kAsked));
	for (const PeerId peer : { 2, 3 }) {
		const auto asked = Decoded(Received(f, peer), MT::kReportAsked, Protocol::DecodeReportAsked);
		REQUIRE(asked.size() == 1);
		CHECK(asked[0].playerId == ann && asked[0].asked);
	}

	// Another ask meanwhile is refused, and marks nothing.
	f.fake->Deliver(3, Protocol::Encode(Protocol::ReportAsk{}));
	CHECK(Has(Answers(Received(f, 3)), cat, ReportWord::kRefused));
	CHECK(f.LoggedTimes("Bug report mark") == 1);

	// Whoever the packet claims, it is the sender's.
	f.fake->Deliver(2, Protocol::Encode(ReportAnswer{ 1, cat, ReportWord::kYes, 3 }));
	CHECK(Has(Answers(Received(f, 2)), ben, ReportWord::kBegin));
	f.fake->Deliver(3, Protocol::Encode(ReportPiece{ 1, ben, 0, { 'b', 'a', 'd' } }));
	f.fake->Deliver(2, Protocol::Encode(ReportPiece{ 1, cat, 0, { 'l', 'o', 'g' } }));
	const auto pieces = Decoded(Received(f, 1), MT::kReportPiece, Protocol::DecodeReportPiece);
	REQUIRE(pieces.size() == 1);
	CHECK(pieces[0].playerId == ben && pieces[0].ask == 1);
	CHECK((pieces[0].data == Bytes{ 'l', 'o', 'g' }));
	CHECK(Count(Received(f, 3), MT::kReportPiece) == 0);
	CHECK(Count(Received(f, 2), MT::kReportPiece) == 0);
}

TEST("friends' logs: a no holds ten minutes whoever asks, over a rejoin too, and a player asks once a minute")
{
	Fixture f;
	f.HoldClock();
	JoinAs(f, 1, "Ann", 0xA1);
	const auto ben = JoinAs(f, 2, "Ben", 0xB2);
	JoinAs(f, 3, "Cat", 0xC3);
	Clear(f, { 1, 2, 3 });
	const auto benAsked = [&] {
		const auto asked = Decoded(Received(f, 2), MT::kReportAsked, Protocol::DecodeReportAsked);
		REQUIRE(asked.size() == 1);  // the moment is told either way
		return asked[0].asked;
	};

	f.fake->Deliver(1, Protocol::Encode(Protocol::ReportAsk{}));
	CHECK(benAsked());
	f.fake->Deliver(2, Protocol::Encode(ReportAnswer{ 1, 0, ReportWord::kNo }));
	f.fake->Deliver(3, Protocol::Encode(ReportAnswer{ 1, 0, ReportWord::kCant }));
	Clear(f, { 1, 2, 3 });

	// That ask is over, but Ann asked less than a minute ago.
	f.fake->Deliver(1, Protocol::Encode(Protocol::ReportAsk{}));
	CHECK(Answers(Received(f, 1)).at(0).word == ReportWord::kRefused);

	f.fake->Drop(2);
	REQUIRE(f.LoggedSoon(std::format("player {} left", ben)));
	REQUIRE(JoinAs(f, 2, "Ben", 0xB2) == ben);
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(3, Protocol::Encode(Protocol::ReportAsk{}));
	CHECK(!benAsked());
	CHECK(Has(Answers(Received(f, 3)), ben, ReportWord::kNo));
	f.fake->Deliver(1, Protocol::Encode(ReportAnswer{ 2, 0, ReportWord::kCant }));
	Sync(f, 1);

	f.Advance(ReportBook::NO_HOLDS);
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(1, Protocol::Encode(Protocol::ReportAsk{}));
	CHECK(benAsked());
}

TEST("friends' logs: the asker's connection dropping tells whoever was asked, and another may ask then")
{
	Fixture f;
	JoinAs(f, 1, "Ann", 0xA1);
	const auto ben = JoinAs(f, 2, "Ben", 0xB2);
	JoinAs(f, 3, "Cat", 0xC3);
	f.fake->Deliver(1, Protocol::Encode(Protocol::ReportAsk{}));
	Sync(f, 1);
	Clear(f, { 2, 3 });
	f.fake->Drop(1);
	CHECK(Has(Answers(Received(f, 2)), ben, ReportWord::kStopped));
	f.fake->Deliver(3, Protocol::Encode(Protocol::ReportAsk{}));
	CHECK(Count(Received(f, 2), MT::kReportAsked) == 1);
}
