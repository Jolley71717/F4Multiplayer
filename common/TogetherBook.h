#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

// The server's side of high fives, hugs, kisses and holding hands: one player asks another, whose yes begins it, and either
// one's stop ends it. Nobody may be left in one: whatever the ways out miss, Tick looks at every pair again and ends one whose
// two aren't both here, up, and near each other. Nothing of it is saved. Free of the network, so it is tested. The games'
// side is src/game/TogetherRules.h.
namespace TogetherBook
{
	using Clock = std::chrono::steady_clock;
	using Protocol::Together;
	using Protocol::TogetherKind;
	using Protocol::TogetherWord;

	// Something for one player's game.
	struct Word
	{
		std::uint32_t to = 0;
		Together      message;
	};

	// Where a player is, as their game last said.
	struct Place
	{
		bool          up = false;
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		float         x = 0, y = 0, z = 0;
	};
	using PlaceOf = std::function<std::optional<Place>(std::uint32_t)>;  // none: not in the session, or not heard of yet

	[[nodiscard]] inline bool Near(const std::optional<Place>& a_one, const std::optional<Place>& a_other, float a_reach)
	{
		if (!a_one || !a_other || !a_one->up || !a_other->up || a_one->cell != a_other->cell || a_one->worldspace != a_other->worldspace || (a_one->cell == 0 && a_one->worldspace == 0)) {
			return false;
		}
		const float dx = a_one->x - a_other->x, dy = a_one->y - a_other->y, dz = a_one->z - a_other->z;
		return dx * dx + dy * dy + dz * dz <= a_reach * a_reach;  // false for what is no number
	}

	class Book
	{
	public:
		explicit Book(PlaceOf a_placeOf) :
			placeOf(std::move(a_placeOf))
		{}

		// The number of the one a player is in, 0 for none.
		[[nodiscard]] std::uint32_t In(std::uint32_t a_player) const
		{
			const auto it = std::ranges::find_if(pairs, [&](const Pair& a_pair) { return a_pair.Has(a_player); });
			return it != pairs.end() ? it->number : 0;
		}

		[[nodiscard]] bool Empty() const { return pairs.empty() && asks.empty(); }

		// A player's word, whatever it is about.
		void Hear(std::uint32_t a_player, const Together& a_message, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			Expire(a_now, a_words);
			switch (a_message.word) {
			case TogetherWord::kAsk:
				Ask(a_player, a_message, a_now, a_words);
				break;
			case TogetherWord::kYes:
				if (const auto ask = Take(a_message.number, a_player)) {
					Begin(*ask, 0, a_now, a_words);
				}
				break;
			case TogetherWord::kNo:
				if (const auto ask = Take(a_message.number, a_player)) {
					NotAgain(*ask, a_now);
					Close(*ask, TogetherWord::kNo, a_words);
				}
				break;
			case TogetherWord::kStop:
				Stop(a_player, a_message.number, a_words);
				break;
			default:
				break;  // the server's own words
			}
		}

		// A player is gone, or their game holds another world now (a load, a restart): out of everything.
		void Away(std::uint32_t a_player, std::vector<Word>& a_words)
		{
			Stop(a_player, 0, a_words);
			CloseAll([&](const Asked& a_ask) { return a_ask.to == a_player; }, a_words);
		}

		void Tick(Clock::time_point a_now, std::vector<Word>& a_words)
		{
			Expire(a_now, a_words);
			End([&](const Pair& a_pair) {
				return (a_pair.kind == TogetherKind::kHighFive && a_now - a_pair.since >= Protocol::HIGH_FIVE_LASTS) ||
				       !Near(placeOf(a_pair.one), placeOf(a_pair.other), a_pair.kind == TogetherKind::kHands ? Protocol::HANDS_APART : Protocol::TOGETHER_APART);
			}, a_words);
		}

	private:
		struct Asked
		{
			std::uint32_t     number = 0;
			std::uint32_t     from = 0;
			std::uint32_t     to = 0;
			TogetherKind      kind = TogetherKind::kNone;
			std::uint32_t     ask = 0;  // the asker's own number for it, for their words alone
			Clock::time_point at{};
		};

		struct Pair
		{
			std::uint32_t     number = 0;
			std::uint32_t     one = 0;
			std::uint32_t     other = 0;
			TogetherKind      kind = TogetherKind::kNone;
			Clock::time_point since{};

			[[nodiscard]] bool Has(std::uint32_t a_player) const { return one == a_player || other == a_player; }
		};

		// Who may not ask whom until when: they said no, or didn't answer.
		struct Wait
		{
			std::uint32_t     from = 0;
			std::uint32_t     to = 0;
			Clock::time_point until{};
		};

		// The pair of those two that a_kind goes on from: a kiss from their hug.
		[[nodiscard]] std::vector<Pair>::const_iterator Under(std::uint32_t a_one, std::uint32_t a_other, TogetherKind a_kind) const
		{
			return std::ranges::find_if(pairs, [&](const Pair& a_pair) { return a_pair.Has(a_one) && a_pair.Has(a_other) && Protocol::GoesOver(a_pair.kind, a_kind); });
		}

		[[nodiscard]] bool MayBegin(std::uint32_t a_one, std::uint32_t a_other, TogetherKind a_kind) const
		{
			return a_one != a_other && ((In(a_one) == 0 && In(a_other) == 0) || Under(a_one, a_other, a_kind) != pairs.end()) && Near(placeOf(a_one), placeOf(a_other), Protocol::TOGETHER_REACH);
		}

		void Ask(std::uint32_t a_player, const Together& a_message, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			// Whatever becomes of this one, their last is over: their game has moved on to this.
			CloseAll([&](const Asked& a_ask) { return a_ask.from == a_player; }, a_words, false);
			// The same asked of them by the other already: a yes.
			const auto theirs = std::ranges::find_if(asks, [&](const Asked& a_ask) { return a_ask.from == a_message.playerId && a_ask.to == a_player && a_ask.kind == a_message.kind; });
			if (theirs != asks.end()) {
				const auto ask = *theirs;
				asks.erase(theirs);
				if (!Begin(ask, a_message.ask, a_now, a_words)) {
					a_words.push_back({ a_player, { TogetherWord::kCant, a_message.kind, a_message.playerId, 0, a_message.ask } });
				}
				return;
			}
			const bool tooSoon = std::ranges::any_of(waits, [&](const Wait& a_wait) { return a_wait.from == a_player && a_wait.to == a_message.playerId; });
			if (a_message.kind == TogetherKind::kNone || tooSoon || !MayBegin(a_player, a_message.playerId, a_message.kind)) {
				a_words.push_back({ a_player, { TogetherWord::kCant, a_message.kind, a_message.playerId, 0, a_message.ask } });
				return;
			}
			asks.push_back({ NextNumber(), a_player, a_message.playerId, a_message.kind, a_message.ask, a_now });
			a_words.push_back({ a_message.playerId, { TogetherWord::kAsked, a_message.kind, a_player, asks.back().number, 0 } });
		}

		// An ask taken out of the list was answered with a yes. a_ask: the other's own number, when they asked the same.
		bool Begin(const Asked& a_ask, std::uint32_t a_theirAsk, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			if (!MayBegin(a_ask.from, a_ask.to, a_ask.kind)) {
				Close(a_ask, TogetherWord::kCant, a_words);
				return false;
			}
			// Their hug turns into it, with no word that the hug is over: the new number takes its place in both games.
			if (const auto under = Under(a_ask.from, a_ask.to, a_ask.kind); under != pairs.end()) {
				pairs.erase(under);
			}
			pairs.push_back({ a_ask.number, a_ask.from, a_ask.to, a_ask.kind, a_now });
			a_words.push_back({ a_ask.from, { TogetherWord::kBegun, a_ask.kind, a_ask.to, a_ask.number, a_ask.ask } });
			a_words.push_back({ a_ask.to, { TogetherWord::kBegun, a_ask.kind, a_ask.from, a_ask.number, a_theirAsk } });
			// Neither can take another now: theirs are withdrawn, and who asked them hears that it can't be.
			CloseAll([&](const Asked& a_other) { return a_other.from == a_ask.from || a_other.from == a_ask.to; }, a_words, false);
			CloseAll([&](const Asked& a_other) { return a_other.to == a_ask.from || a_other.to == a_ask.to; }, a_words);
			return true;
		}

		// 0: whatever they are in or asked for. Their game says that when it knows no number yet; its words come in order, so
		// it can't be about anything begun after it.
		void Stop(std::uint32_t a_player, std::uint32_t a_number, std::vector<Word>& a_words)
		{
			End([&](const Pair& a_pair) { return a_pair.Has(a_player) && (a_number == 0 || a_pair.number == a_number); }, a_words);
			if (a_number == 0) {
				CloseAll([&](const Asked& a_ask) { return a_ask.from == a_player; }, a_words, false);
			}
		}

		template <class Which>
		void End(Which a_which, std::vector<Word>& a_words)
		{
			std::erase_if(pairs, [&](const Pair& a_pair) {
				if (!a_which(a_pair)) {
					return false;
				}
				a_words.push_back({ a_pair.one, { TogetherWord::kOver, a_pair.kind, a_pair.other, a_pair.number, 0 } });
				a_words.push_back({ a_pair.other, { TogetherWord::kOver, a_pair.kind, a_pair.one, a_pair.number, 0 } });
				return true;
			});
		}

		// An ask that comes to nothing: the one asked hears that it is over. a_word: what the asker hears, if anything.
		void Close(const Asked& a_ask, std::optional<TogetherWord> a_word, std::vector<Word>& a_words)
		{
			a_words.push_back({ a_ask.to, { TogetherWord::kOver, a_ask.kind, a_ask.from, a_ask.number, 0 } });
			if (a_word) {
				a_words.push_back({ a_ask.from, { *a_word, a_ask.kind, a_ask.to, a_ask.number, a_ask.ask } });
			}
		}

		template <class Which>
		void CloseAll(Which a_which, std::vector<Word>& a_words, bool a_tellAsker = true)
		{
			std::erase_if(asks, [&](const Asked& a_ask) {
				if (!a_which(a_ask)) {
					return false;
				}
				Close(a_ask, a_tellAsker ? std::optional{ TogetherWord::kCant } : std::nullopt, a_words);
				return true;
			});
		}

		void Expire(Clock::time_point a_now, std::vector<Word>& a_words)
		{
			std::erase_if(waits, [&](const Wait& a_wait) { return a_now >= a_wait.until; });
			std::erase_if(asks, [&](const Asked& a_ask) {
				if (a_now - a_ask.at < Protocol::TOGETHER_ASK_LASTS) {
					return false;
				}
				NotAgain(a_ask, a_now);
				Close(a_ask, TogetherWord::kNoAnswer, a_words);
				return true;
			});
		}

		void NotAgain(const Asked& a_ask, Clock::time_point a_now) { waits.push_back({ a_ask.from, a_ask.to, a_now + Protocol::TOGETHER_ASK_AGAIN }); }

		// The open ask of that number, if it was this player who was asked.
		std::optional<Asked> Take(std::uint32_t a_number, std::uint32_t a_asked)
		{
			const auto it = std::ranges::find_if(asks, [&](const Asked& a_ask) { return a_ask.number == a_number && a_ask.to == a_asked; });
			if (it == asks.end()) {
				return std::nullopt;
			}
			const auto ask = *it;
			asks.erase(it);
			return ask;
		}

		std::uint32_t NextNumber()
		{
			number = number == UINT32_MAX ? 1 : number + 1;
			return number;
		}

		PlaceOf            placeOf;
		std::vector<Asked> asks;  // one a player at most
		std::vector<Pair>  pairs;
		std::vector<Wait>  waits;
		std::uint32_t      number = 0;
	};
}
