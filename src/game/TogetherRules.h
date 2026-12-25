#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

// Our player's side of high fives, hugs, kisses and holding hands: what we asked for, who asks us, and whom we are together with.
// The menu and the animation only read it. What a call returns goes to the server (common/TogetherBook.h), whose word
// begins one and ends it; our own stop ends it here at once. Free of the game, so it is tested.
namespace TogetherRules
{
	using Clock = std::chrono::steady_clock;
	using Protocol::Together;
	using Protocol::TogetherKind;
	using Protocol::TogetherWord;

	// The server ends an ask, and a high five, by its own clock. Only if its word never came do we, this much later.
	inline constexpr auto SLACK = std::chrono::seconds{ 5 };

	struct With
	{
		std::uint32_t     playerId = 0;
		TogetherKind      kind = TogetherKind::kNone;
		std::uint32_t     number = 0;  // the server's; 0 for what we asked, which has our own (ask)
		std::uint32_t     ask = 0;
		Clock::time_point at{};
		bool              yes = false;  // we were asked and said yes: it hasn't begun yet
	};

	// The texts for a kind (TextEnglish.h): the line on the HUD that says how to answer, and the one in the menu.
	[[nodiscard]] constexpr const char* AsksText(TogetherKind a_kind)
	{
		switch (a_kind) {
		case TogetherKind::kHug:
			return "together.asks_hug";
		case TogetherKind::kKiss:
			return "together.asks_kiss";
		case TogetherKind::kHighFive:
			return "together.asks_five";
		default:
			return "together.asks_hands";
		}
	}
	[[nodiscard]] constexpr const char* WantsText(TogetherKind a_kind)
	{
		switch (a_kind) {
		case TogetherKind::kHug:
			return "together.wants_hug";
		case TogetherKind::kKiss:
			return "together.wants_kiss";
		case TogetherKind::kHighFive:
			return "together.wants_five";
		default:
			return "together.wants_hands";
		}
	}

	class View
	{
	public:
		[[nodiscard]] const std::optional<With>& Now() const { return together; }
		[[nodiscard]] const std::optional<With>& Asking() const { return asking; }
		// Who asks us, the first of them, until we answer. In a hug only the friend's question about a kiss counts.
		[[nodiscard]] const With* AskedBy() const
		{
			const auto it = std::ranges::find_if(askedBy, [&](const With& a_with) { return !a_with.yes && Free(a_with.playerId, a_with.kind); });
			return it != askedBy.end() ? &*it : nullptr;
		}

		// We ask a friend. Nothing while we are in one, but for a kiss of the friend we hug.
		std::optional<Together> Ask(std::uint32_t a_player, TogetherKind a_kind, Clock::time_point a_now)
		{
			if (!Free(a_player, a_kind) || a_player == 0 || a_kind == TogetherKind::kNone) {
				return std::nullopt;
			}
			++asks;
			asking = With{ .playerId = a_player, .kind = a_kind, .ask = asks, .at = a_now };
			return Together{ TogetherWord::kAsk, a_kind, a_player, 0, asks };
		}

		// Our answer to AskedBy.
		std::optional<Together> Answer(bool a_yes, Clock::time_point a_now)
		{
			const auto theirs = AskedBy();
			if (!theirs) {
				return std::nullopt;
			}
			const auto it = askedBy.begin() + (theirs - askedBy.data());
			const Together answer{ a_yes ? TogetherWord::kYes : TogetherWord::kNo, it->kind, it->playerId, it->number, 0 };
			if (a_yes) {
				it->yes = true;
				it->at = a_now;
			} else {
				askedBy.erase(it);
			}
			return answer;
		}

		// We want none of it (any more): out of the one we are in, of our ask, and of a yes that hasn't begun anything yet.
		std::optional<Together> Stop()
		{
			const bool yes = std::erase_if(askedBy, [](const With& a_with) { return a_with.yes; }) != 0;
			if (!together && !asking && !yes) {
				return std::nullopt;
			}
			// By no number: our ask may have begun one we haven't heard of.
			const auto with = together ? *together : asking.value_or(With{});
			together.reset();
			asking.reset();
			return Together{ TogetherWord::kStop, with.kind, with.playerId, 0, 0 };
		}

		// The server's word. Returns what goes back.
		std::optional<Together> Hear(const Together& a_message, Clock::time_point a_now)
		{
			switch (a_message.word) {
			case TogetherWord::kAsked:
				std::erase_if(askedBy, [&](const With& a_with) { return a_with.playerId == a_message.playerId; });
				askedBy.push_back({ .playerId = a_message.playerId, .kind = a_message.kind, .number = a_message.number, .at = a_now });
				break;
			case TogetherWord::kBegun:
				{
					const bool asked = asking && a_message.ask != 0 && asking->ask == a_message.ask;
					const bool said = std::ranges::any_of(askedBy, [&](const With& a_with) { return a_with.yes && a_with.number == a_message.number; });
					if (!asked && !said) {
						// We took it back, or loaded a save since: the friend isn't left standing there. Nor are we in the hug it
						// went on from: the server has none any more, and won't say so.
						together.reset();
						return Together{ TogetherWord::kStop, a_message.kind, a_message.playerId, a_message.number, 0 };
					}
					together = With{ .playerId = a_message.playerId, .kind = a_message.kind, .number = a_message.number, .at = a_now };
					asking.reset();
					askedBy.clear();
					break;
				}
			case TogetherWord::kNo:
			case TogetherWord::kNoAnswer:
			case TogetherWord::kCant:
				if (asking && asking->ask == a_message.ask) {
					asking.reset();
				}
				break;
			case TogetherWord::kOver:
				if (together && together->number == a_message.number) {
					together.reset();
				}
				std::erase_if(askedBy, [&](const With& a_with) { return a_with.number == a_message.number; });
				break;
			default:
				break;  // a game's own words
			}
			return std::nullopt;
		}

		// A friend left the session.
		void Gone(std::uint32_t a_player)
		{
			const auto theirs = [&](const auto& a_with) { return a_with.playerId == a_player; };
			if (together && theirs(*together)) {
				together.reset();
			}
			if (asking && theirs(*asking)) {
				asking.reset();
			}
			std::erase_if(askedBy, theirs);
		}

		// What the server's word should have ended long ago.
		void Tick(Clock::time_point a_now)
		{
			const auto lapsed = [&](const With& a_with) { return a_now - a_with.at >= Protocol::TOGETHER_ASK_LASTS + SLACK; };
			if (together && together->kind == TogetherKind::kHighFive && a_now - together->at >= Protocol::HIGH_FIVE_LASTS + SLACK) {
				together.reset();
			}
			if (asking && lapsed(*asking)) {
				asking.reset();
			}
			std::erase_if(askedBy, lapsed);
		}

		// A save was loaded, or we left the session. Our own numbers go on, so a word about an ask of before is about none now.
		void Reset()
		{
			together.reset();
			asking.reset();
			askedBy.clear();
		}

	private:
		// Whether that one can begin for us now.
		[[nodiscard]] bool Free(std::uint32_t a_player, TogetherKind a_kind) const
		{
			return !together || (together->playerId == a_player && Protocol::GoesOver(together->kind, a_kind));
		}

		std::optional<With> together;
		std::optional<With> asking;
		std::vector<With>   askedBy;
		std::uint32_t       asks = 0;
	};
}
