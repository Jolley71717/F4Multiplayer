#pragma once

#include "Protocol.h"
#include "TokenBucket.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

// The server's side of friends' logs in one bug report: a player writes theirs and asks, each other player is asked in
// their own game, and those who say yes send theirs through the server to the asker, one after the other. One ask is open
// at a time. A piece is taken only from the player whose turn it is, who was asked in this ask and said yes to it; it is
// passed on at once and never kept, and nothing of any of it is saved. Free of the network, so it is tested. The games'
// side is src/ReportShare.h.
namespace ReportBook
{
	using Clock = TokenBucket::Clock;
	using Protocol::ReportAnswer;
	using Protocol::ReportPiece;
	using Protocol::ReportWord;

	inline constexpr auto   ASK_EVERY = std::chrono::minutes{ 1 };      // one player's asks (the server keeps when)
	inline constexpr auto   NO_HOLDS = std::chrono::minutes{ 10 };      // who said no isn't asked again, whoever asks (the same)
	inline constexpr auto   ANSWER_WITHIN = std::chrono::minutes{ 2 };  // the question lapses
	inline constexpr auto   SILENCE = std::chrono::seconds{ 60 };       // of the one whose turn it is: a game says nothing through a long load
	inline constexpr auto   TURN = std::chrono::minutes{ 10 };          // one turn at the longest: the others wait for it
	inline constexpr double PIECES_PER_SECOND = 8.0;                    // twice what a game sends (ReportShare::PIECE_EVERY)
	inline constexpr double PIECE_BURST = 32.0;                         // a connection that stood still delivers them at once

	// Something for one player's game.
	struct Word
	{
		std::uint32_t to = 0;
		ReportAnswer  answer;
	};

	struct Friend
	{
		std::uint32_t id = 0;
		bool          saidNo = false;  // within NO_HOLDS: not asked, and the asker is told no
	};

	class Book
	{
	public:
		[[nodiscard]] bool Open() const { return asker != 0; }

		// This player is asked, and hasn't answered.
		[[nodiscard]] bool Asks(std::uint32_t a_player) const
		{
			const auto entry = Find(a_player);
			return entry && entry->state == State::kAsked;
		}

		// It is this player's turn: only their pieces are looked at.
		[[nodiscard]] bool Sends(std::uint32_t a_player) const
		{
			const auto entry = Find(a_player);
			return entry && entry->state == State::kSending;
		}

		// A player asks the others; only while none is open. Returns the ask's number.
		std::uint32_t Ask(std::uint32_t a_asker, const std::vector<Friend>& a_friends, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			++number;
			asker = a_asker;
			askedAt = a_now;
			entries.clear();
			for (const auto& other : a_friends) {
				if (other.id != a_asker) {
					entries.push_back({ .id = other.id, .state = other.saidNo ? State::kOver : State::kAsked });
					Tell(a_words, other.id, other.saidNo ? ReportWord::kNo : ReportWord::kAsked);
				}
			}
			const auto asked = number;
			Go(a_now, a_words);
			return asked;
		}

		// A player's word on the open ask. False: it changes nothing (another ask, not asked, answered before).
		bool Answer(std::uint32_t a_player, const ReportAnswer& a_answer, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			const auto entry = Find(a_player);
			if (!entry || a_answer.ask != number) {
				return false;
			}
			switch (a_answer.word) {
			case ReportWord::kYes:
				if (entry->state != State::kAsked || a_answer.size == 0 || a_answer.size > Protocol::MAX_REPORT_BYTES) {
					return false;
				}
				entry->state = State::kWaiting;
				entry->size = a_answer.size;
				entry->order = ++yeses;
				Tell(a_words, a_player, ReportWord::kYes, a_answer.size);
				break;
			case ReportWord::kNo:
			case ReportWord::kCant:
				if (entry->state != State::kAsked) {
					return false;
				}
				entry->state = State::kOver;
				Tell(a_words, a_player, a_answer.word);
				break;
			case ReportWord::kStopped:
				if (entry->state != State::kWaiting && entry->state != State::kSending) {
					return false;
				}
				entry->state = State::kOver;
				Tell(a_words, a_player, ReportWord::kStopped);
				break;
			default:
				return false;  // the server's own words
			}
			Go(a_now, a_words);
			return true;
		}

		// A piece from the player whose turn it is (Sends); null: one that couldn't be read. Returns who it goes to, or 0:
		// one that breaks the rules ends their turn, and both sides hear it.
		std::uint32_t Piece(std::uint32_t a_player, const ReportPiece* a_piece, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			const auto entry = Find(a_player);
			if (!entry || entry->state != State::kSending) {
				return 0;
			}
			if (a_piece && a_piece->ask != number) {
				return 0;  // of an ask that is over: still on its way when it ended
			}
			// In order, and each as long as it can be: a turn is held by sending, not by a byte now and then.
			const auto left = static_cast<std::size_t>(entry->size - entry->got);
			if (!a_piece || a_piece->offset != entry->got || a_piece->data.size() != (std::min)(left, Protocol::MAX_REPORT_PIECE) || !pace.Take(a_now)) {
				Stop(*entry, a_words);
				Go(a_now, a_words);
				return 0;
			}
			const auto to = asker;
			entry->got += static_cast<std::uint32_t>(a_piece->data.size());
			heardAt = a_now;
			if (entry->got == entry->size) {
				entry->state = State::kOver;  // the asker's game counts the bytes too: no word for it
				Go(a_now, a_words);
			}
			return to;
		}

		// A player is gone.
		void Left(std::uint32_t a_player, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			if (!Open()) {
				return;
			}
			if (a_player == asker) {
				for (const auto& entry : entries) {
					if (entry.state != State::kOver) {
						a_words.push_back({ entry.id, { number, entry.id, ReportWord::kStopped } });
					}
				}
				Close();
				return;
			}
			if (const auto entry = Find(a_player); entry && entry->state != State::kOver) {
				entry->state = State::kOver;
				Tell(a_words, a_player, ReportWord::kStopped);
				Go(a_now, a_words);
			}
		}

		void Tick(Clock::time_point a_now, std::vector<Word>& a_words)
		{
			if (!Open()) {
				return;
			}
			for (auto& entry : entries) {
				if (entry.state == State::kAsked && a_now - askedAt >= ANSWER_WITHIN) {
					entry.state = State::kOver;
					Tell(a_words, entry.id, ReportWord::kNoAnswer);
					a_words.push_back({ entry.id, { number, entry.id, ReportWord::kNoAnswer } });
				} else if (entry.state == State::kSending && (a_now - heardAt >= SILENCE || a_now - begunAt >= TURN)) {
					Stop(entry, a_words);
				}
			}
			Go(a_now, a_words);
		}

	private:
		enum class State : std::uint8_t
		{
			kAsked,
			kWaiting,  // said yes, not their turn yet
			kSending,
			kOver,
		};

		struct Entry
		{
			std::uint32_t id = 0;
			State         state = State::kAsked;
			std::uint32_t size = 0;
			std::uint32_t got = 0;
			std::uint32_t order = 0;  // of the yeses: they send in it
		};

		[[nodiscard]] const Entry* Find(std::uint32_t a_player) const
		{
			const auto at = std::ranges::find(entries, a_player, &Entry::id);
			return at != entries.end() ? &*at : nullptr;
		}
		[[nodiscard]] Entry* Find(std::uint32_t a_player) { return const_cast<Entry*>(std::as_const(*this).Find(a_player)); }

		// The asker hears it.
		void Tell(std::vector<Word>& a_words, std::uint32_t a_about, ReportWord a_word, std::uint32_t a_size = 0) const
		{
			a_words.push_back({ asker, { number, a_about, a_word, a_size } });
		}

		void Stop(Entry& a_entry, std::vector<Word>& a_words)
		{
			a_entry.state = State::kOver;
			Tell(a_words, a_entry.id, ReportWord::kStopped);
			a_words.push_back({ a_entry.id, { number, a_entry.id, ReportWord::kStopped } });
		}

		// The next turn begins when nobody has one, and the ask is over once everybody's part is.
		void Go(Clock::time_point a_now, std::vector<Word>& a_words)
		{
			if (std::ranges::any_of(entries, [](const Entry& a_entry) { return a_entry.state == State::kSending; })) {
				return;
			}
			Entry* next = nullptr;
			bool   open = false;
			for (auto& entry : entries) {
				open |= entry.state != State::kOver;
				if (entry.state == State::kWaiting && (!next || entry.order < next->order)) {
					next = &entry;
				}
			}
			if (next) {
				next->state = State::kSending;
				begunAt = heardAt = a_now;
				pace = TokenBucket{ PIECE_BURST, PIECES_PER_SECOND };
				Tell(a_words, next->id, ReportWord::kBegin);
				a_words.push_back({ next->id, { number, next->id, ReportWord::kBegin } });
			} else if (!open) {
				Close();
			}
		}

		void Close()
		{
			asker = 0;
			entries.clear();
		}

		std::uint32_t      number = 0;  // the latest ask's
		std::uint32_t      asker = 0;   // 0: none is open
		std::uint32_t      yeses = 0;
		Clock::time_point  askedAt{};
		Clock::time_point  begunAt{};  // the turn
		Clock::time_point  heardAt{};  // its last piece
		TokenBucket        pace{ PIECE_BURST, PIECES_PER_SECOND };
		std::vector<Entry> entries;
	};
}
