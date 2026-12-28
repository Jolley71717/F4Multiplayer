#pragma once

#include "game/StageRules.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

// A quest that counts what became of a few people in its own script's variables, where only the game of the player who did
// it counts: the four synths of The Battle of Bunker Hill (Inst302). A line of dialogue sends one back or lets it go, a
// kill counts for the player who made it, and the stage that ends the search needs all four in one game. Two players who
// shared them out never got there.
//
// So each game says what its player did to whom (a fate), once, and brings its own variables up to what the session knows
// (Reconcile). The fates are a set and the variables only ever go up to it, so the same fate heard twice, a late joiner's
// whole list and a loaded save all come to the same.
//
// A fate goes as a stage of the quest, one of a range of numbers no quest has (a mark): the session keeps it, tells whoever
// joins, writes it in its file and takes it back with the host's save, as it does any stage. It is never set as one: Read
// tells the two apart, and is asked before anything looks at a stage as a stage (StageAuthority::Judge on the server,
// QuestSync::Apply in a game). Free of the game, for the tests.
namespace QuestTally
{
	using Clock = std::chrono::steady_clock;

	inline constexpr std::size_t PARTS = 4;

	enum class Fate : std::uint8_t
	{
		kReset,   // sent back: its State is 1, and it counts as returned
		kFreed,   // let go: it counts as freed, and has no State
		kKilled,  // by a player: its State is 1, and it counts as killed
	};
	inline constexpr std::size_t FATES = 3;

	// ---- the quests and their marks ----

	// A person: the quest's alias that holds them, the script's variable of their State, and the line that lets them go.
	struct Part
	{
		std::uint32_t    alias = 0;
		std::string_view state;
		std::uint32_t    freedLine = 0;  // in the quest's file
	};

	struct Row
	{
		StageRules::File            file{};
		std::uint32_t               quest = 0;
		std::string_view            script;
		std::array<Part, PARTS>     parts;
		std::string_view            returned, freed, killed, done;
		std::uint16_t               from = 0;    // the stage the search begins at
		std::uint16_t               ends = 0;    // the stage all four settled set
		std::array<std::int32_t, 2> objectives;  // completed, where shown, once four are counted
	};

	inline constexpr std::array ROWS{
		// The Battle of Bunker Hill: B2-57, F6-33, Y9-15 and Z3-22.
		Row{ StageRules::File::kFallout4, 0x0A8258, "Inst302QuestScript",
			{ Part{ 5, "B2State", 0x0D60BE }, Part{ 6, "F6State", 0x0D60EC }, Part{ 7, "Y9State", 0x0D611A }, Part{ 8, "Z3State", 0x0D60EF } },
			"SynthsReturned", "SynthsFreed", "SynthsKilled", "DoneWithSynths", 60, 90, { 60, 110 } },
	};

	[[nodiscard]] constexpr const Row* Find(StageRules::File a_file, std::uint32_t a_quest)
	{
		const auto it = std::ranges::find_if(ROWS, [&](const Row& a_row) { return a_row.file == a_file && a_row.quest == a_quest; });
		return it != ROWS.end() ? std::to_address(it) : nullptr;
	}

	// The marks' numbers, far above any stage of the game's own quests (a row whose quest has one there is off: QuestTallies).
	inline constexpr std::uint16_t FIRST_MARK = 60000;
	inline constexpr std::uint16_t LAST_MARK = 60999;

	[[nodiscard]] constexpr bool IsMarkNumber(std::uint16_t a_stage) { return a_stage >= FIRST_MARK && a_stage <= LAST_MARK; }

	[[nodiscard]] constexpr std::uint16_t MarkOf(std::size_t a_part, Fate a_fate)
	{
		return static_cast<std::uint16_t>(FIRST_MARK + a_part * FATES + std::to_underlying(a_fate));
	}

	struct Mark
	{
		std::size_t part = 0;
		Fate        fate{};
	};

	enum class Kind : std::uint8_t
	{
		kStage,    // a stage as any other
		kMark,     // one of a row's marks
		kUnknown,  // a mark's number, but no row's: taken from nobody
	};

	struct Meaning
	{
		Kind       kind = Kind::kStage;
		const Row* row = nullptr;
		Mark       mark;
	};

	// What a stage of one of the game's own quests is. (A quest mod's may have any number: never asked of one.)
	[[nodiscard]] constexpr Meaning Read(std::optional<StageRules::File> a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		if (!IsMarkNumber(a_stage)) {
			return {};
		}
		const auto        row = a_file ? Find(*a_file, a_quest) : nullptr;
		const std::size_t at = a_stage - FIRST_MARK;
		if (!row || at >= PARTS * FATES) {
			return { Kind::kUnknown, nullptr, {} };
		}
		return { Kind::kMark, row, { at / FATES, static_cast<Fate>(at % FATES) } };
	}

	// ---- the count ----

	// The script does several things as it counts one (its State, the person's package, the counter), over some frames. A
	// State seen new is told, and the counters written, only after this.
	inline constexpr std::chrono::milliseconds SETTLES{ 3000 };

	// The quest script's variables.
	struct Counts
	{
		std::array<std::int32_t, PARTS> state{};
		std::int32_t                    returned = 0;
		std::int32_t                    freed = 0;
		std::int32_t                    killed = 0;
		bool                            done = false;  // DoneWithSynths

		bool operator==(const Counts&) const = default;
	};

	// What the session knows of each of them.
	class Fates
	{
	public:
		// False for one known already.
		bool Add(std::size_t a_part, Fate a_fate)
		{
			if (a_part >= PARTS || std::to_underlying(a_fate) >= FATES) {
				return false;
			}
			auto& known = has[a_part][std::to_underlying(a_fate)];
			return !std::exchange(known, true);
		}

		[[nodiscard]] bool Has(std::size_t a_part, Fate a_fate) const { return a_part < PARTS && has[a_part][std::to_underlying(a_fate)]; }

		// Sent back or killed: the script's State is 1.
		[[nodiscard]] bool Settled(std::size_t a_part) const { return Has(a_part, Fate::kReset) || Has(a_part, Fate::kKilled); }

		// How many count as a_fate. One reset in one game and killed in another at the same moment lies dead: killed alone.
		// (One let go and killed after counts as both, as the script has it.)
		[[nodiscard]] std::int32_t Count(Fate a_fate) const
		{
			std::int32_t count = 0;
			for (std::size_t part = 0; part < PARTS; ++part) {
				count += Has(part, a_fate) && !(a_fate == Fate::kReset && Has(part, Fate::kKilled));
			}
			return count;
		}

		[[nodiscard]] bool Any() const
		{
			return std::ranges::any_of(has, [](const auto& a_part) { return std::ranges::any_of(a_part, std::identity{}); });
		}

		void Clear() { has = {}; }

	private:
		std::array<std::array<bool, FATES>, PARTS> has{};
	};

	// What our own player did, read from the script's variables: a State of 1 the session doesn't know of.
	class Watch
	{
	public:
		// The fate to tell of a_part now, if any. a_dead: they lie dead here (only a player's kill sets the State of a dead one).
		// a_hosting: the host's world is the session's, so what its save has counted is told too; a joiner's own earlier play
		// is not, only what happens from the first look on.
		std::optional<Fate> See(std::size_t a_part, std::int32_t a_state, bool a_dead, bool a_hosting, const Fates& a_known, Clock::time_point a_now)
		{
			if (a_part >= PARTS) {
				return std::nullopt;
			}
			auto& since = seen[a_part];
			if (!std::exchange(looked[a_part], true)) {
				before[a_part] = a_state == 1;
			}
			if (a_state != 1 || a_known.Settled(a_part)) {
				since.reset();
				before[a_part] = false;
				return std::nullopt;
			}
			if (before[a_part] && !a_hosting) {
				return std::nullopt;
			}
			if (!since) {
				since = a_now;
			}
			if (a_now - *since < SETTLES) {
				return std::nullopt;
			}
			since.reset();
			return a_dead ? Fate::kKilled : Fate::kReset;
		}

		// Our player is saying the line that lets a_part go (seen at each look it is said): it counts as it ends. a_freed: the
		// script's count now.
		void Line(std::size_t a_part, std::int32_t a_freed, Clock::time_point a_now)
		{
			if (!line || line->part != a_part) {
				line = Letting{ a_part, a_freed, a_now };
			}
			line->last = a_now;
		}

		// Whom our player let go, once the script counted it. A line that counted nothing is forgotten after SETTLES.
		std::optional<std::size_t> Freed(std::int32_t a_freed, Clock::time_point a_now)
		{
			if (!line) {
				return std::nullopt;
			}
			const auto said = *line;
			if (a_freed > said.freed) {
				line.reset();
				return said.part;
			}
			if (a_now - said.last >= SETTLES) {
				line.reset();
			}
			return std::nullopt;
		}

		// The script is still counting one: the counters are left alone, or its own += 1 would come on top of ours.
		[[nodiscard]] bool Counting() const
		{
			return line || std::ranges::any_of(seen, [](const auto& a_since) { return a_since.has_value(); });
		}

		void Clear() { *this = {}; }

	private:
		struct Letting
		{
			std::size_t       part = 0;
			std::int32_t      freed = 0;
			Clock::time_point last{};
		};

		std::array<std::optional<Clock::time_point>, PARTS> seen{};
		std::array<bool, PARTS>                             looked{};
		std::array<bool, PARTS>                             before{};  // counted at the first look already
		std::optional<Letting>                              line;
	};

	// The script's variables as the session's fates have them. Nothing goes down: what this game counted before stays.
	[[nodiscard]] inline Counts Reconcile(Counts a_here, const Fates& a_known)
	{
		for (std::size_t part = 0; part < PARTS; ++part) {
			if (a_known.Settled(part)) {
				a_here.state[part] = 1;
			}
		}
		a_here.returned = (std::max)(a_here.returned, a_known.Count(Fate::kReset));
		a_here.freed = (std::max)(a_here.freed, a_known.Count(Fate::kFreed));
		a_here.killed = (std::max)(a_here.killed, a_known.Count(Fate::kKilled));
		return a_here;
	}

	// What the script's own check does with those variables, but for the courser's scene, which plays where the player freed one.
	struct Ending
	{
		bool allSettled = false;  // the stage that ends the search
		bool objectives = false;  // the search's objectives completed, where shown
		bool done = false;        // DoneWithSynths

		bool operator==(const Ending&) const = default;
	};

	[[nodiscard]] inline Ending Check(const Counts& a_counts)
	{
		Ending out;
		out.allSettled = std::ranges::all_of(a_counts.state, [](std::int32_t a_state) { return a_state == 1; }) && a_counts.killed < 2;
		out.objectives = a_counts.returned + a_counts.killed + a_counts.freed >= static_cast<std::int32_t>(PARTS);
		out.done = out.allSettled || out.objectives;
		return out;
	}
}
