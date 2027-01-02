#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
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

	// The plugins the list's quests are of. Fallout4.esm's form ids are the same in every game; an add-on's depend on the load
	// order, so the list, the book and the asking game name its quests by a number of their own (Id), and Numbers, made of a load
	// order, turns it into that order's form id and back.
	enum class Plugin : std::uint8_t
	{
		kFallout4,
		kVault88,
		kCount,
	};
	inline constexpr std::array<std::string_view, static_cast<std::size_t>(Plugin::kCount)> PLUGINS{ "Fallout4.esm", "DLCworkshop03.esm" };

	[[nodiscard]] constexpr std::uint32_t Id(Plugin a_plugin, std::uint32_t a_local) { return static_cast<std::uint32_t>(a_plugin) << 24 | a_local; }

	class Numbers
	{
	public:
		// a_index(name): the full plugin of that name's place in the load order, if it is there.
		template <class Index>
		[[nodiscard]] static constexpr Numbers Of(Index&& a_index)
		{
			Numbers out;
			for (std::size_t i = 1; i < PLUGINS.size(); ++i) {
				out.at[i] = a_index(PLUGINS[i]);
			}
			return out;
		}

		// The list's number of a quest; nothing for one of a plugin the list has none of.
		[[nodiscard]] constexpr std::optional<std::uint32_t> Listed(std::uint32_t a_form) const
		{
			for (std::uint32_t i = 0; i < at.size(); ++i) {
				if (at[i] && *at[i] == a_form >> 24) {
					return i << 24 | (a_form & 0x00FF'FFFF);
				}
			}
			return std::nullopt;
		}

		// Its form id; nothing without the plugin.
		[[nodiscard]] constexpr std::optional<std::uint32_t> Form(std::uint32_t a_listed) const
		{
			const auto plugin = a_listed >> 24;
			return plugin < at.size() && at[plugin] ? std::optional{ std::uint32_t{ *at[plugin] } << 24 | (a_listed & 0x00FF'FFFF) } : std::nullopt;
		}

	private:
		std::array<std::optional<std::uint8_t>, PLUGINS.size()> at{ std::uint8_t{ 0 } };
	};

	// A stage that belongs to a side. quest: an Id.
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
		std::span<const Side> sides;  // two or more
		// Nothing is lost by another side later (an experiment's setting): who made it may make it again, and that one stands.
		// Everybody else is refused, as with any.
		bool again = false;
	};

	inline constexpr std::uint32_t INST_MASS_FUSION = 0x0015BD39, BOS_MASS_FUSION = 0x000FDC8C, CABOT_HOUSE = 0x00022A00;

	// Mass Fusion: with the Institute by its relay, or with the Brotherhood by vertibird. Each throws the player out of the other.
	inline constexpr std::array MASS_FUSION_INSTITUTE{ Stage{ INST_MASS_FUSION, 30 } };
	inline constexpr std::array MASS_FUSION_BROTHERHOOD{ Stage{ BOS_MASS_FUSION, 30, Stage::Asked::kReported } };
	inline constexpr std::array MASS_FUSION{ Side{ MASS_FUSION_INSTITUTE }, Side{ MASS_FUSION_BROTHERHOOD, Holds::kUntilGiven } };
	// The Secret of Cabot House: Lorenzo killed by the machine, or set free (the cell's door, or the time running out).
	inline constexpr std::array LORENZO_KILLED{ Stage{ CABOT_HOUSE, 1210 } };
	inline constexpr std::array LORENZO_FREED{ Stage{ CABOT_HOUSE, 1250 }, Stage{ CABOT_HOUSE, 1260 }, Stage{ CABOT_HOUSE, 1270 } };
	inline constexpr std::array LORENZO{ Side{ LORENZO_KILLED }, Side{ LORENZO_FREED } };

	// The setting of each of Vault 88's experiments, at its machine's terminal: one of three. Two of them would leave both stages
	// done, and in each game the recipe's value of the one that came last there.
	inline constexpr std::uint32_t POWER_CYCLE = Id(Plugin::kVault88, 0x4A7E), SODA_FOUNTAIN = Id(Plugin::kVault88, 0x4AD5), PHOROPTER = Id(Plugin::kVault88, 0x4F72),
								   SLOT_MACHINE = Id(Plugin::kVault88, 0x5117);
	template <std::uint32_t Quest, std::uint16_t First>
	struct Setting
	{
		static constexpr std::array ONE{ Stage{ Quest, First } }, TWO{ Stage{ Quest, First + 10 } }, THREE{ Stage{ Quest, First + 20 } };
		static constexpr std::array SIDES{ Side{ ONE }, Side{ TWO }, Side{ THREE } };
	};

	// Their numbers go on the wire: a new one goes last.
	enum Number : std::uint8_t
	{
		kMassFusion = 0,
		kCabotHouse = 1,
		kPowerCycle = 2,
		kSodaFountain = 3,
		kPhoropter = 4,
		kSlotMachine = 5,
	};

	inline constexpr std::array CHOICES{
		Choice{ MASS_FUSION },
		Choice{ LORENZO },
		Choice{ Setting<POWER_CYCLE, 510>::SIDES, true },
		Choice{ Setting<SODA_FOUNTAIN, 510>::SIDES, true },
		Choice{ Setting<PHOROPTER, 310>::SIDES, true },
		Choice{ Setting<SLOT_MACHINE, 310>::SIDES, true },
	};

	inline constexpr std::size_t MAX_SIDES = (std::ranges::max)(CHOICES, {}, [](const Choice& a_choice) { return a_choice.sides.size(); }).sides.size();  // in brackets: Windows has a macro of that name
	static_assert(std::ranges::all_of(CHOICES, [](const Choice& a_choice) { return a_choice.sides.size() >= 2; }));

	inline constexpr std::uint8_t NO_SIDE = 0xFF;
	inline constexpr auto         HOLD_FOR = std::chrono::seconds(60);

	[[nodiscard]] constexpr bool Is(std::uint8_t a_choice, std::uint8_t a_side) { return a_choice < CHOICES.size() && a_side < CHOICES[a_choice].sides.size(); }

	struct Place
	{
		std::uint8_t  choice = 0;
		std::uint8_t  side = 0;
		Stage::Asked  asked = Stage::Asked::kYes;
	};

	// Which side of which choice a stage belongs to. a_quest: an Id.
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
			if (!CHOICES[a_choice].again || row.by != a_player) {
				if (row.stands != NO_SIDE && SideDone(a_choice, row.stands, a_done)) {
					return { row.stands, row.by };
				}
				for (std::uint8_t other = 0; other < CHOICES[a_choice].sides.size(); ++other) {
					if (SideDone(a_choice, other, a_done)) {
						return { other, row.doneBy[other] };
					}
				}
			}
			if (row.side != NO_SIDE && row.side != a_side && std::ranges::any_of(row.holders, [&](const Holder& h) { return h.player != a_player; })) {
				if (!std::ranges::contains(row.refused, a_player)) {
					row.refused.push_back(a_player);
				}
				return { row.side, std::ranges::find_if(row.holders, [&](const Holder& h) { return h.player != a_player; })->player };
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
			if (row.side != NO_SIDE && row.side != place->side) {
				const auto it = std::ranges::find_if(row.holders, [&](const Holder& h) { return h.player != a_player; });
				if (it != row.holders.end()) {
					against = it->player;
				}
			}
			if (row.doneBy[place->side] == 0) {
				row.doneBy[place->side] = a_player;
			}
			row.stands = place->side;
			row.by = a_player;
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
			std::array<std::uint32_t, MAX_SIDES> doneBy{};
			std::uint8_t                 stands = NO_SIDE;  // the last one done in this run of the server, and by whom
			std::uint32_t                by = 0;
		};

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
