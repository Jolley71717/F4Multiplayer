#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// Story choices that shut each other out: the first player to make one makes it for the session.
//
// In one game the other way is gone once a side is taken. Between games nothing says so: two players who choose against each
// other before either has heard of the other's each keep their own, or get both (specs/tla/StoryChoice.tla, Today). What a
// side's stage sets off can't be taken back, so a game asks the server before its player's choice is made there: the first to
// ask gets a yes, a friend on the same side too, and the others are told whose choice stands (the model's "ask").
//
// The list, and the server's book of who holds what. Kept free of the game and the wire so it can be tested:
// tests/StoryChoicesTests.cpp. The asking game's part is src/game/ChoiceAsk.h.
namespace StoryChoices
{
	using Clock = std::chrono::steady_clock;

	// A stage that belongs to a side. All are of Fallout4.esm, whose form ids are the same in every game.
	struct Stage
	{
		enum class Asked : std::uint8_t
		{
			kYes,       // the call that sets it waits for the answer
			kReported,  // never held: what can't be undone has happened by then (the vertibird is in the air). Asked earlier, by another way
		};

		std::uint32_t quest = 0;
		std::uint16_t stage = 0;
		Asked         asked = Asked::kYes;
	};

	// How long a yes holds the choice while no stage of its side has come.
	enum class Holds : std::uint8_t
	{
		kShortly,    // the call follows the yes at once: HOLD_FOR
		kUntilGiven,  // until the game that has it says otherwise (GIVE_BACK), or its player leaves
	};

	struct Side
	{
		std::span<const Stage> stages;
		Holds                  holds = Holds::kShortly;
	};

	struct Choice
	{
		std::array<Side, 2> sides;
	};

	inline constexpr std::uint32_t INST_MASS_FUSION = 0x0015BD39, BOS_MASS_FUSION = 0x000FDC8C, CABOT_HOUSE = 0x00022A00;

	// Mass Fusion: with the Institute by its relay, or with the Brotherhood by vertibird. Each throws the player out of the other.
	inline constexpr std::array MASS_FUSION_INSTITUTE{ Stage{ INST_MASS_FUSION, 30 } };
	inline constexpr std::array MASS_FUSION_BROTHERHOOD{ Stage{ BOS_MASS_FUSION, 30, Stage::Asked::kReported } };
	// The Secret of Cabot House: Lorenzo killed by the machine, or set free (the cell's door, or the time running out).
	inline constexpr std::array LORENZO_KILLED{ Stage{ CABOT_HOUSE, 1210 } };
	inline constexpr std::array LORENZO_FREED{ Stage{ CABOT_HOUSE, 1250 }, Stage{ CABOT_HOUSE, 1260 }, Stage{ CABOT_HOUSE, 1270 } };

	// Their numbers go on the wire: a new one goes last.
	enum Number : std::uint8_t
	{
		kMassFusion = 0,
		kCabotHouse = 1,
	};

	inline constexpr std::array CHOICES{
		Choice{ { Side{ MASS_FUSION_INSTITUTE }, Side{ MASS_FUSION_BROTHERHOOD, Holds::kUntilGiven } } },
		Choice{ { Side{ LORENZO_KILLED }, Side{ LORENZO_FREED } } },
	};

	inline constexpr std::uint8_t NO_SIDE = 0xFF;
	inline constexpr auto         HOLD_FOR = std::chrono::seconds(60);

	[[nodiscard]] constexpr bool Is(std::uint8_t a_choice, std::uint8_t a_side) { return a_choice < CHOICES.size() && a_side < CHOICES[a_choice].sides.size(); }

	struct Place
	{
		std::uint8_t  choice = 0;
		std::uint8_t  side = 0;
		Stage::Asked  asked = Stage::Asked::kYes;
	};

	// Which side of which choice a stage belongs to.
	[[nodiscard]] constexpr std::optional<Place> Find(std::uint32_t a_quest, std::uint32_t a_stage)
	{
		for (std::uint8_t c = 0; c < CHOICES.size(); ++c) {
			for (std::uint8_t s = 0; s < CHOICES[c].sides.size(); ++s) {
				for (const auto& stage : CHOICES[c].sides[s].stages) {
					if (stage.quest == a_quest && stage.stage == a_stage) {
						return Place{ c, s, stage.asked };
					}
				}
			}
		}
		return std::nullopt;
	}

	// Whether a stage of this side is done, by a_done(quest, stage).
	template <class Done>
	[[nodiscard]] bool SideDone(std::uint8_t a_choice, std::uint8_t a_side, Done&& a_done)
	{
		return Is(a_choice, a_side) && std::ranges::any_of(CHOICES[a_choice].sides[a_side].stages, [&](const Stage& s) { return a_done(s.quest, s.stage); });
	}

	// The side that has it (the one asked for: yes), and who took it: 0 when nobody here can be named.
	struct Answer
	{
		std::uint8_t  side = NO_SIDE;
		std::uint32_t playerId = 0;

		bool operator==(const Answer&) const = default;
	};

	// A choice nobody holds any more and no stage has settled: whom to tell, of those it was refused to.
	struct Freed
	{
		std::uint8_t               choice = 0;
		std::vector<std::uint32_t> players;

		bool operator==(const Freed&) const = default;
	};

	// The server's: who may make which choice. Not in the session file: the stages are, and they settle it after a restart; a game
	// whose yes still stands asks again at its next welcome.
	class Book
	{
	public:
		// a_done(quest, stage): whether the session has that stage.
		template <class Done>
		Answer Ask(std::uint32_t a_player, std::uint8_t a_choice, std::uint8_t a_side, Clock::time_point a_now, Done&& a_done)
		{
			if (!Is(a_choice, a_side)) {
				return {};
			}
			auto& row = _rows[a_choice];
			// A stage has settled it. Both sides' (a session from before this rule): nobody is kept from either.
			if (SideDone(a_choice, a_side, a_done)) {
				return { a_side, row.doneBy[a_side] };
			}
			const auto other = Other(a_side);
			if (SideDone(a_choice, other, a_done)) {
				return { other, row.doneBy[other] };
			}
			if (row.side == other && std::ranges::any_of(row.holders, [&](const Holder& h) { return h.player != a_player; })) {
				if (!std::ranges::contains(row.refused, a_player)) {
					row.refused.push_back(a_player);
				}
				return { other, std::ranges::find_if(row.holders, [&](const Holder& h) { return h.player != a_player; })->player };
			}
			if (row.side != a_side) {  // nobody's, or their own alone: they changed their mind before anything came of it
				row.holders.clear();
				row.side = a_side;
			}
			std::erase(row.refused, a_player);
			const auto until = CHOICES[a_choice].sides[a_side].holds == Holds::kShortly ? a_now + HOLD_FOR : (Clock::time_point::max)();  // in brackets: Windows has a macro of that name
			const auto it = std::ranges::find(row.holders, a_player, &Holder::player);
			if (it == row.holders.end()) {
				row.holders.push_back({ a_player, until });
			} else {
				it->until = until;
			}
			return { a_side, a_player };
		}

		// The player's game gives its yes back: what it was for won't come.
		std::optional<Freed> GiveBack(std::uint32_t a_player, std::uint8_t a_choice)
		{
			if (a_choice >= CHOICES.size()) {
				return std::nullopt;
			}
			auto& row = _rows[a_choice];
			std::erase_if(row.holders, [&](const Holder& h) { return h.player == a_player; });
			std::erase(row.refused, a_player);
			return Empty(a_choice);
		}

		// The player left: what they held is free, unless a friend holds it too.
		std::vector<Freed> Left(std::uint32_t a_player)
		{
			std::vector<Freed> out;
			for (std::uint8_t c = 0; c < CHOICES.size(); ++c) {
				if (auto freed = GiveBack(a_player, c)) {
					out.push_back(std::move(*freed));
				}
			}
			return out;
		}

		// What was held for a stage that never came.
		std::vector<Freed> Round(Clock::time_point a_now)
		{
			std::vector<Freed> out;
			for (std::uint8_t c = 0; c < CHOICES.size(); ++c) {
				std::erase_if(_rows[c].holders, [&](const Holder& h) { return h.until <= a_now; });
				if (auto freed = Empty(c)) {
					out.push_back(std::move(*freed));
				}
			}
			return out;
		}

		// The session has a new stage. The choice is settled by it, whoever held what: the stages say so from here on. Returns the
		// player who held the other side, if somebody did: both will have it (their game wasn't asked, or its link was down).
		std::optional<std::uint32_t> Done(std::uint32_t a_player, std::uint32_t a_quest, std::uint32_t a_stage)
		{
			const auto place = Find(a_quest, a_stage);
			if (!place) {
				return std::nullopt;
			}
			auto&                        row = _rows[place->choice];
			std::optional<std::uint32_t> against;
			if (row.side == Other(place->side)) {
				const auto it = std::ranges::find_if(row.holders, [&](const Holder& h) { return h.player != a_player; });
				if (it != row.holders.end()) {
					against = it->player;
				}
			}
			if (row.doneBy[place->side] == 0) {
				row.doneBy[place->side] = a_player;
			}
			row.holders.clear();
			row.refused.clear();
			row.side = NO_SIDE;
			return against;
		}

		void Clear() { _rows = {}; }

	private:
		struct Holder
		{
			std::uint32_t     player = 0;
			Clock::time_point until{};
		};

		struct Row
		{
			std::uint8_t                 side = NO_SIDE;  // the holders'
			std::vector<Holder>          holders;
			std::vector<std::uint32_t>   refused;  // told whose it is, and not yet that it is free again
			std::array<std::uint32_t, 2> doneBy{};
		};

		[[nodiscard]] static constexpr std::uint8_t Other(std::uint8_t a_side) { return a_side == 0 ? 1 : 0; }

		std::optional<Freed> Empty(std::uint8_t a_choice)
		{
			auto& row = _rows[a_choice];
			if (row.side == NO_SIDE || !row.holders.empty()) {
				return std::nullopt;
			}
			row.side = NO_SIDE;
			return Freed{ a_choice, std::exchange(row.refused, {}) };
		}

		std::array<Row, CHOICES.size()> _rows;
	};
}
