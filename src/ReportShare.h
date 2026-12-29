#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The games' side of friends' logs in one bug report: Asker for the player who asks, Sender for one who is asked. Nothing
// is sent without that player's own yes to the very question they were shown, and what is sent is the text their game
// scrubbed and saved for them. The asker's game relies on the server for none of its own limits. Game-free, so it is
// tested; src/net/FriendReports.cpp joins it to the session, and common/ReportBook.h is the server's side.
namespace ReportShare
{
	using Clock = std::chrono::steady_clock;
	using Protocol::ReportAnswer;
	using Protocol::ReportAsked;
	using Protocol::ReportPiece;
	using Protocol::ReportWord;

	inline constexpr auto        PIECE_EVERY = std::chrono::milliseconds{ 250 };  // 32 KB a second
	inline constexpr std::size_t QUEUE_MAX = 16 * 1024;  // a piece waits while more than this is still on its way: play goes first
	inline constexpr std::size_t MAX_FRIENDS = 64;       // more than any session holds

	// What another player's game sent, as it goes into a file here: text, with line breaks and tabs alone of the control
	// characters.
	inline std::string Clean(std::string a_text)
	{
		std::erase_if(a_text, [](const unsigned char a_c) { return (a_c < 0x20 && a_c != '\n' && a_c != '\t') || a_c == 0x7F; });
		return a_text;
	}

	enum class Stage : std::uint8_t
	{
		kWaiting,   // for their answer
		kNext,      // said yes; another's is on its way
		kSending,
		kReceived,  // whole, being saved
		kSaved,
		kFailed,    // whole, but it couldn't be saved here
		kNo,
		kCant,
		kStopped,
		kNoAnswer,
	};

	struct Friend
	{
		std::uint32_t id = 0;
		std::string   name;
		Stage         stage = Stage::kWaiting;
		std::uint32_t size = 0;
		std::uint32_t got = 0;

		[[nodiscard]] int Percent() const { return size == 0 ? 0 : static_cast<int>(std::uint64_t{ got } * 100 / size); }
	};

	struct Whole
	{
		std::uint32_t player = 0;
		std::string   text;
	};

	class Asker
	{
	public:
		enum class State : std::uint8_t
		{
			kIdle,
			kAsking,   // the server hasn't answered yet
			kOpen,
			kRefused,  // the server asks nobody now
			kOver,
		};

		// The player asks, for the report of a_stamp. False: their last ask is still open.
		bool Ask(std::string a_stamp)
		{
			if (const auto now = Now(); now == State::kAsking || now == State::kOpen) {
				return false;
			}
			state = State::kAsking;
			stamp = std::move(a_stamp);
			ask = 0;
			friends.clear();
			DropText();
			return true;
		}

		void OnAsked(const ReportAsked& a_msg, std::uint32_t a_own)
		{
			if (state == State::kAsking && a_msg.playerId == a_own) {
				state = State::kOpen;
				ask = a_msg.ask;
			}
		}

		// The server's word on a friend's part. a_name: theirs, for the page.
		void OnAnswer(const ReportAnswer& a_msg, std::string_view a_name)
		{
			if (a_msg.word == ReportWord::kRefused) {
				if (state == State::kAsking) {
					state = State::kRefused;
				}
				return;
			}
			if (state != State::kOpen || a_msg.ask != ask) {
				return;
			}
			const auto found = Find(a_msg.playerId);
			if (!found) {
				// Told at once with the ask: asked, or a no that still holds.
				if ((a_msg.word == ReportWord::kAsked || a_msg.word == ReportWord::kNo) && friends.size() < MAX_FRIENDS) {
					friends.push_back({ a_msg.playerId, std::string{ a_name }, a_msg.word == ReportWord::kNo ? Stage::kNo : Stage::kWaiting });
				}
				return;
			}
			switch (a_msg.word) {
			case ReportWord::kYes:
				if (found->stage == Stage::kWaiting && a_msg.size != 0 && a_msg.size <= Protocol::MAX_REPORT_BYTES) {
					found->stage = Stage::kNext;
					found->size = a_msg.size;
				}
				break;
			case ReportWord::kBegin:
				// One at a time here too.
				if (found->stage == Stage::kNext && !Sending()) {
					found->stage = Stage::kSending;
					DropText();
				}
				break;
			case ReportWord::kNo:
			case ReportWord::kCant:
			case ReportWord::kNoAnswer:
				if (found->stage == Stage::kWaiting) {
					found->stage = a_msg.word == ReportWord::kNo ? Stage::kNo : a_msg.word == ReportWord::kCant ? Stage::kCant : Stage::kNoAnswer;
				}
				break;
			case ReportWord::kStopped:
				Stop(*found);
				break;
			default:
				break;
			}
		}

		// A piece; the whole report once its last one is in. One that doesn't fit ends that friend's part here.
		std::optional<Whole> OnPiece(const ReportPiece& a_piece)
		{
			const auto found = state == State::kOpen && a_piece.ask == ask ? Find(a_piece.playerId) : nullptr;
			if (!found || found->stage != Stage::kSending) {
				return std::nullopt;
			}
			if (a_piece.offset != found->got || a_piece.data.size() > found->size - found->got) {
				Stop(*found);
				return std::nullopt;
			}
			text.append(a_piece.data.begin(), a_piece.data.end());
			found->got += static_cast<std::uint32_t>(a_piece.data.size());
			if (found->got < found->size) {
				return std::nullopt;
			}
			found->stage = Stage::kReceived;
			return Whole{ found->id, std::exchange(text, {}) };
		}

		// A whole report was saved beside ours, or couldn't be. a_stamp: the ask's it came for.
		void OnSaved(std::string_view a_stamp, std::uint32_t a_player, bool a_ok)
		{
			if (const auto found = a_stamp == stamp ? Find(a_player) : nullptr; found && found->stage == Stage::kReceived) {
				found->stage = a_ok ? Stage::kSaved : Stage::kFailed;
			}
		}

		// The session is over: what isn't in by now never comes. The page keeps saying how it went.
		void OnSessionEnded()
		{
			for (auto& entry : friends) {
				Stop(entry);
			}
			if (state == State::kAsking || state == State::kOpen) {
				state = State::kOver;
			}
			DropText();
		}

		// Open until each friend's part is over (told no at once by everyone, or alone: over from the start).
		[[nodiscard]] State Now() const
		{
			const bool open = std::ranges::any_of(friends, [](const Friend& a_friend) { return a_friend.stage <= Stage::kSending; });
			return state == State::kOpen && !open ? State::kOver : state;
		}
		[[nodiscard]] const std::vector<Friend>& Friends() const { return friends; }
		[[nodiscard]] const std::string&         Stamp() const { return stamp; }

	private:
		Friend* Find(std::uint32_t a_id)
		{
			const auto at = std::ranges::find(friends, a_id, &Friend::id);
			return at != friends.end() ? &*at : nullptr;
		}

		[[nodiscard]] bool Sending() const
		{
			return std::ranges::any_of(friends, [](const Friend& a_friend) { return a_friend.stage == Stage::kSending; });
		}

		void Stop(Friend& a_friend)
		{
			if (a_friend.stage == Stage::kSending) {
				DropText();
			}
			if (a_friend.stage == Stage::kWaiting || a_friend.stage == Stage::kNext || a_friend.stage == Stage::kSending) {
				a_friend.stage = Stage::kStopped;
			}
		}

		void DropText()
		{
			text.clear();
			text.shrink_to_fit();
		}

		State               state = State::kIdle;
		std::uint32_t       ask = 0;
		std::string         stamp;
		std::vector<Friend> friends;
		std::string         text;  // of the one sending
	};

	class Sender
	{
	public:
		struct Question
		{
			std::uint64_t serial = 0;  // this game's own number for it, never used twice (a server's asks begin again at 1)
			std::uint32_t asker = 0;
		};

		// True: the player is asked now.
		bool OnAsked(const ReportAsked& a_msg, std::uint32_t a_own)
		{
			Reset();  // one ask is open at a time: any before is over
			if (!a_msg.asked || a_msg.playerId == a_own) {
				return false;
			}
			ask = a_msg.ask;
			question = Question{ ++serials, a_msg.playerId };
			return true;
		}

		// The question waiting for the player's answer.
		[[nodiscard]] const std::optional<Question>& Asked() const { return question; }

		// The player answers the question a page was drawn for. Nothing goes when it isn't the one open now.
		std::optional<ReportAnswer> No(std::uint64_t a_serial)
		{
			if (!question || question->serial != a_serial) {
				return std::nullopt;
			}
			question.reset();
			return ReportAnswer{ ask, 0, ReportWord::kNo };
		}

		// a_text: the report as scrubbed and saved for the player; empty: it couldn't be, and nothing of it goes.
		std::optional<ReportAnswer> Yes(std::uint64_t a_serial, std::string a_text)
		{
			if (!question || question->serial != a_serial) {
				return std::nullopt;
			}
			const auto asker = question->asker;
			question.reset();
			if (a_text.empty() || a_text.size() > Protocol::MAX_REPORT_BYTES) {
				return ReportAnswer{ ask, 0, ReportWord::kCant };
			}
			text = std::move(a_text);
			to = asker;
			return ReportAnswer{ ask, 0, ReportWord::kYes, static_cast<std::uint32_t>(text.size()) };
		}

		// The player takes their yes back.
		std::optional<ReportAnswer> Stop()
		{
			if (to == 0) {
				return std::nullopt;
			}
			const ReportAnswer answer{ ask, 0, ReportWord::kStopped };
			Reset();
			return answer;
		}

		// The server's word on our own part.
		void OnAnswer(const ReportAnswer& a_msg, Clock::time_point a_now)
		{
			if (a_msg.ask != ask) {
				return;
			}
			if (a_msg.word == ReportWord::kBegin && to != 0 && !begun) {
				begun = true;
				nextAt = a_now;
			} else if (a_msg.word == ReportWord::kNoAnswer || a_msg.word == ReportWord::kStopped) {
				Reset();
			}
		}

		// The next piece, when it is our turn and time. a_queued: bytes sent reliably before and not yet there, as far as
		// the connection can say.
		std::optional<ReportPiece> Next(Clock::time_point a_now, std::optional<std::size_t> a_queued)
		{
			if (!begun || a_now < nextAt || a_queued.value_or(0) > QUEUE_MAX) {
				return std::nullopt;
			}
			const auto  length = (std::min)(text.size() - offset, Protocol::MAX_REPORT_PIECE);
			const auto  from = text.begin() + static_cast<std::ptrdiff_t>(offset);
			ReportPiece piece{ ask, 0, static_cast<std::uint32_t>(offset), { from, from + static_cast<std::ptrdiff_t>(length) } };
			offset += length;
			nextAt = a_now + PIECE_EVERY;  // from now, so a stall is never made up for in a burst
			if (offset == text.size()) {
				Reset();
			}
			return piece;
		}

		// Whom our report goes to, from the yes until its last piece is sent; 0: nobody.
		[[nodiscard]] std::uint32_t To() const { return to; }

		void Reset()
		{
			question.reset();
			ask = 0;
			to = 0;
			begun = false;
			offset = 0;
			text.clear();
			text.shrink_to_fit();
		}

	private:
		std::uint64_t           serials = 0;
		std::uint32_t           ask = 0;
		std::optional<Question> question;
		std::uint32_t           to = 0;
		bool                    begun = false;
		std::string             text;
		std::size_t             offset = 0;
		Clock::time_point       nextAt{};
	};
}
