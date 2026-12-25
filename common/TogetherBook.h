#pragma once

#include "ModInteraction.h"
#include "Protocol.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <utility>
#include <vector>

// The server's side of high fives, hugs and holding hands: one player asks another, whose yes begins it, and either one's
// stop ends it. Nobody may be left in one: whatever the ways out miss, Tick looks at every pair again and ends one whose
// two aren't both here, up, and near each other. The interactions of other mods (Protocol::ModTogether) go by the same rules
// and are in the same book, so nobody is in one of each; what is theirs alone is their terms, the random number, what the mods
// say to each other (Values), and that everyone else hears of them. Nothing of it is saved. Free of the network, so it is tested. The games'
// side is src/game/TogetherRules.h.
namespace TogetherBook
{
	using Clock = std::chrono::steady_clock;
	using Protocol::ModTerms;
	using Protocol::ModTogether;
	using Protocol::ModValues;
	using Protocol::Together;
	using Protocol::TogetherKind;
	using Protocol::TogetherWord;

	// Something for one player's game, or for everyone but the two it is about.
	struct Word
	{
		static constexpr std::uint32_t OTHERS = 0;  // no player's id

		std::uint32_t              to = 0;
		Together                   message;  // unless
		std::optional<ModTogether> mod;      // it is about another mod's interaction
	};

	// What a mod says, for one player's game.
	struct ValuesFor
	{
		std::uint32_t to = 0;
		ModValues     message;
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
		using Random = std::function<std::uint32_t()>;

		explicit Book(PlaceOf a_placeOf, Random a_random = [] { return static_cast<std::uint32_t>(std::random_device{}()); }) :
			placeOf(std::move(a_placeOf)), random(std::move(a_random))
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
			Hear(a_player, { a_message.word, { a_message.kind, std::nullopt }, a_message.playerId, a_message.number, a_message.ask }, a_now, a_words);
		}
		void Hear(std::uint32_t a_player, const ModTogether& a_message, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			Hear(a_player, { a_message.word, { TogetherKind::kNone, ModInteraction::Within(a_message.terms) }, a_message.playerId, a_message.number, a_message.ask }, a_now, a_words);
		}

		// What a player's mod says to its copy in the friend's game: only within the interaction the two are in now.
		void Values(std::uint32_t a_player, ModValues a_message, std::vector<ValuesFor>& a_out)
		{
			const auto pair = std::ranges::find_if(pairs, [&](const Pair& a_pair) { return a_pair.Has(a_player); });
			if (pair == pairs.end() || !pair->what.mod || pair->number != a_message.number) {
				return;
			}
			a_message.playerId = a_player;
			if (a_message.round == 0) {
				a_out.push_back({ pair->Other(a_player), std::move(a_message) });
				return;
			}
			// A choice. One round at a time, so that there is one to keep at most: nobody can be past this one, as its end is what
			// they wait for, and an earlier one is told already.
			auto& mine = pair->choices[a_player == pair->one ? 0 : 1];
			if (a_message.round != pair->round || mine) {
				return;
			}
			mine = std::move(a_message);
			if (pair->choices[0] && pair->choices[1]) {
				a_out.push_back({ pair->other, *std::exchange(pair->choices[0], std::nullopt) });
				a_out.push_back({ pair->one, *std::exchange(pair->choices[1], std::nullopt) });
				++pair->round;
			}
		}

		// The interactions of other mods going on, for one who joins.
		void Going(std::uint32_t a_to, std::vector<Word>& a_words) const
		{
			for (const auto& pair : pairs) {
				if (pair.what.mod) {
					a_words.push_back(Seen(a_to, TogetherWord::kSeenBegun, pair));
				}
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
				const auto lasts = a_pair.what.Lasts();
				return (lasts && a_now - a_pair.since >= *lasts) || !Near(placeOf(a_pair.one), placeOf(a_pair.other), a_pair.what.Apart());
			}, a_words);
		}

	private:
		// What two do together: one of ours, or another mod's.
		struct What
		{
			TogetherKind            kind = TogetherKind::kNone;
			std::optional<ModTerms> mod;  // ModInteraction::Within

			[[nodiscard]] bool Is() const { return mod ? ModInteraction::Named(*mod) : kind != TogetherKind::kNone; }
			[[nodiscard]] bool Same(const What& a_other) const { return mod && a_other.mod ? ModInteraction::Same(*mod, *a_other.mod) : !mod && !a_other.mod && kind == a_other.kind; }
			[[nodiscard]] float Apart() const { return mod ? mod->apart : kind == TogetherKind::kHands ? Protocol::HANDS_APART : Protocol::TOGETHER_APART; }
			// How near they are for it to begin: never farther than what would end it.
			[[nodiscard]] float Reach() const { return (std::min)(Protocol::TOGETHER_REACH, Apart()); }
			[[nodiscard]] std::optional<std::chrono::seconds> Lasts() const
			{
				return mod ? std::optional{ std::chrono::seconds{ mod->seconds } } : kind == TogetherKind::kHighFive ? std::optional{ Protocol::HIGH_FIVE_LASTS } : std::nullopt;
			}
		};

		// A player's word, of either kind.
		struct Said
		{
			TogetherWord  word = TogetherWord::kStop;
			What          what;
			std::uint32_t playerId = 0;
			std::uint32_t number = 0;
			std::uint32_t ask = 0;
		};

		struct Asked
		{
			std::uint32_t     number = 0;
			std::uint32_t     from = 0;
			std::uint32_t     to = 0;
			What              what;
			std::uint32_t     ask = 0;  // the asker's own number for it, for their words alone
			Clock::time_point at{};
		};

		struct Pair
		{
			std::uint32_t                           number = 0;
			std::uint32_t                           one = 0;  // whose ask it was
			std::uint32_t                           other = 0;
			What                                    what;
			Clock::time_point                       since{};
			std::uint32_t                           round = 1;  // of the hidden choices, and what the two said for it so far
			std::array<std::optional<ModValues>, 2> choices{};

			[[nodiscard]] bool          Has(std::uint32_t a_player) const { return one == a_player || other == a_player; }
			[[nodiscard]] std::uint32_t Other(std::uint32_t a_player) const { return a_player == one ? other : one; }
		};

		// Who may not ask whom until when: they said no, or didn't answer.
		struct Wait
		{
			std::uint32_t     from = 0;
			std::uint32_t     to = 0;
			Clock::time_point until{};
		};

		void Hear(std::uint32_t a_player, const Said& a_said, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			Expire(a_now, a_words);
			const bool mod = a_said.what.mod.has_value();
			switch (a_said.word) {
			case TogetherWord::kAsk:
				Ask(a_player, a_said, a_now, a_words);
				break;
			case TogetherWord::kYes:
				if (const auto ask = Take(a_said.number, a_player, mod)) {
					Begin(*ask, 0, a_now, a_words);
				}
				break;
			case TogetherWord::kNo:
				if (const auto ask = Take(a_said.number, a_player, mod)) {
					NotAgain(*ask, a_now);
					Close(*ask, TogetherWord::kNo, a_words);
				}
				break;
			case TogetherWord::kLacksMod:  // their game's word, not theirs: they may be asked for something else at once
				if (const auto ask = mod ? Take(a_said.number, a_player, mod) : std::nullopt) {
					Close(*ask, TogetherWord::kLacksMod, a_words);
				}
				break;
			case TogetherWord::kStop:
				Stop(a_player, a_said.number, a_words);
				break;
			default:
				break;  // the server's own words
			}
		}

		// A word for one player, as a message of the kind it is about.
		[[nodiscard]] static Word Make(std::uint32_t a_to, TogetherWord a_word, const What& a_what, std::uint32_t a_friend, std::uint32_t a_number, std::uint32_t a_ask)
		{
			if (a_what.mod) {
				return { a_to, {}, ModTogether{ .word = a_word, .terms = *a_what.mod, .playerId = a_friend, .number = a_number, .ask = a_ask } };
			}
			return { a_to, { a_word, a_what.kind, a_friend, a_number, a_ask }, std::nullopt };
		}

		// What everyone else hears of a pair: which interaction, whose, and who goes first.
		[[nodiscard]] static Word Seen(std::uint32_t a_to, TogetherWord a_word, const Pair& a_pair)
		{
			auto word = Make(a_to, a_word, a_pair.what, a_pair.other, a_pair.number, 0);
			word.mod->first = a_pair.one;
			return word;
		}

		[[nodiscard]] bool MayBegin(std::uint32_t a_one, std::uint32_t a_other, const What& a_what) const
		{
			return a_one != a_other && In(a_one) == 0 && In(a_other) == 0 && Near(placeOf(a_one), placeOf(a_other), a_what.Reach());
		}

		void Ask(std::uint32_t a_player, const Said& a_message, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			// Whatever becomes of this one, their last is over: their game has moved on to this.
			CloseAll([&](const Asked& a_ask) { return a_ask.from == a_player; }, a_words, false);
			// The same asked of them by the other already: a yes.
			const auto theirs = std::ranges::find_if(asks, [&](const Asked& a_ask) { return a_ask.from == a_message.playerId && a_ask.to == a_player && a_ask.what.Same(a_message.what); });
			if (theirs != asks.end()) {
				const auto ask = *theirs;
				asks.erase(theirs);
				if (!Begin(ask, a_message.ask, a_now, a_words)) {
					a_words.push_back(Make(a_player, TogetherWord::kCant, a_message.what, a_message.playerId, 0, a_message.ask));
				}
				return;
			}
			const bool tooSoon = std::ranges::any_of(waits, [&](const Wait& a_wait) { return a_wait.from == a_player && a_wait.to == a_message.playerId; });
			if (!a_message.what.Is() || tooSoon || !MayBegin(a_player, a_message.playerId, a_message.what)) {
				a_words.push_back(Make(a_player, TogetherWord::kCant, a_message.what, a_message.playerId, 0, a_message.ask));
				return;
			}
			asks.push_back({ NextNumber(), a_player, a_message.playerId, a_message.what, a_message.ask, a_now });
			a_words.push_back(Make(a_message.playerId, TogetherWord::kAsked, a_message.what, a_player, asks.back().number, 0));
		}

		// An ask taken out of the list was answered with a yes. a_ask: the other's own number, when they asked the same.
		bool Begin(const Asked& a_ask, std::uint32_t a_theirAsk, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			if (!MayBegin(a_ask.from, a_ask.to, a_ask.what)) {
				Close(a_ask, TogetherWord::kCant, a_words);
				return false;
			}
			pairs.push_back({ .number = a_ask.number, .one = a_ask.from, .other = a_ask.to, .what = a_ask.what, .since = a_now });
			auto toOne = Make(a_ask.from, TogetherWord::kBegun, a_ask.what, a_ask.to, a_ask.number, a_ask.ask);
			auto toOther = Make(a_ask.to, TogetherWord::kBegun, a_ask.what, a_ask.from, a_ask.number, a_theirAsk);
			if (a_ask.what.mod) {
				toOne.mod->first = toOther.mod->first = a_ask.from;
				toOne.mod->random = toOther.mod->random = random();
				a_words.push_back(Seen(Word::OTHERS, TogetherWord::kSeenBegun, pairs.back()));
			}
			a_words.push_back(std::move(toOne));
			a_words.push_back(std::move(toOther));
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
				a_words.push_back(Make(a_pair.one, TogetherWord::kOver, a_pair.what, a_pair.other, a_pair.number, 0));
				a_words.push_back(Make(a_pair.other, TogetherWord::kOver, a_pair.what, a_pair.one, a_pair.number, 0));
				if (a_pair.what.mod) {
					a_words.push_back(Seen(Word::OTHERS, TogetherWord::kSeenOver, a_pair));
				}
				return true;
			});
		}

		// An ask that comes to nothing: the one asked hears that it is over. a_word: what the asker hears, if anything.
		void Close(const Asked& a_ask, std::optional<TogetherWord> a_word, std::vector<Word>& a_words)
		{
			a_words.push_back(Make(a_ask.to, TogetherWord::kOver, a_ask.what, a_ask.from, a_ask.number, 0));
			if (a_word) {
				a_words.push_back(Make(a_ask.from, *a_word, a_ask.what, a_ask.to, a_ask.number, a_ask.ask));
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

		// The open ask of that number, if it was this player who was asked, and answered in the message it was asked in.
		std::optional<Asked> Take(std::uint32_t a_number, std::uint32_t a_asked, bool a_mod)
		{
			const auto it = std::ranges::find_if(asks, [&](const Asked& a_ask) { return a_ask.number == a_number && a_ask.to == a_asked && a_ask.what.mod.has_value() == a_mod; });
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
		Random             random;  // of kBegun
		std::vector<Asked> asks;  // one a player at most
		std::vector<Pair>  pairs;
		std::vector<Wait>  waits;
		std::uint32_t      number = 0;
	};
}
