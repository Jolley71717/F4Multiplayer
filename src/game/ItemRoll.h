#pragma once

#include "game/SharedRoll.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

// The leveled items a container, an NPC's inventory, its outfit and its death items start with, the same in every game
// (docs/SHARED-ROLLS.md, "Leveled items").
//
// Fallout 4 rolls a holder's leveled items (LVLI) as its inventory is first made or reset: a chest as its cell loads, an
// NPC's inventory and outfit as it is built, its death items as it dies. Every roll goes through the engine's resolver
// (TESLeveledList::CalculateCurrentFormList) with the game's one random generator and the level its caller reads, which
// is that game's player's. So two games filled the same chest and the same body with different things, and the shared
// loot (LootSync: takes and puts) only moved items between two different rolls.
//
// The engine's resolver is left to run on the game's own data. What changes is its dice and its level: while a holder's
// roll runs (a Context armed on that thread, ItemRollHook.cpp), every draw the engine makes comes from a Stream seeded
// by the session, the holder's stable key (its plugin's name and its id there, SharedRoll::StableKey), what is rolled
// (Kind) and the respawn epoch; and each list the roll reads starts again from a seed of its own (the list's key and how
// many times this roll has read it), so a draw one game makes and another doesn't (a list only one game's mods change)
// changes that list's items alone. With the same lists, every game makes the same roll, whenever it makes it.
//
// Pure, so it can be tested without the game: tests/ItemRollTests.cpp.
namespace ItemRoll
{
	// What is rolled: the three are seeded apart, so a holder's outfit is not its inventory's first draws again.
	enum class Kind : std::uint8_t
	{
		kNone = 0,
		kInventory = 1,  // a reference's inventory made or reset from its base's container (a chest, an NPC's inventory)
		kOutfit = 2,     // an NPC's outfit put on (also when the engine puts it on again)
		kDeath = 3,      // an NPC's death items
	};

	[[nodiscard]] constexpr const char* Name(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kInventory:
			return "inventory";
		case Kind::kOutfit:
			return "outfit";
		case Kind::kDeath:
			return "death items";
		default:
			return "?";
		}
	}

	// ---- The respawn epoch ------------------------------------------------------------------------------------------

	// A respawned holder is rolled again: the engine resets a cell's references no sooner than the game setting
	// iHoursToRespawnCell after it was left (168 game hours, 7 days, in Fallout4.esm; iHoursToRespawnCellCleared, 480 h, for a
	// cleared cell). An epoch is three days, so every respawn is at least one epoch after the roll before it even where a mod
	// or an ini shortens the setting down to 72 h, while two games rolling the same holder seconds apart are in the same
	// epoch. The days are the session's clock (the host's GameDaysPassed: WorldClock::HostDays), not each player's own save's
	// count.
	inline constexpr double EPOCH_DAYS = 3.0;
	inline constexpr std::uint32_t NO_EPOCH = (std::numeric_limits<std::uint32_t>::max)();

	[[nodiscard]] inline std::uint32_t EpochOf(double a_days)
	{
		if (!std::isfinite(a_days) || a_days < 0.0) {
			return NO_EPOCH;
		}
		const double epoch = std::floor(a_days / EPOCH_DAYS);
		return epoch >= static_cast<double>(NO_EPOCH) ? NO_EPOCH - 1 : static_cast<std::uint32_t>(epoch);
	}

	// ---- The level ------------------------------------------------------------------------------------------------

	// The level a holder's lists are read at, from the host's NPC level rule and the session's NPC level (sNpcLevel, 0 until
	// it has come): 0 under `own` (the session's dice, each game's own level); the session's level once it has come; and
	// nothing (no seeded roll: the engine's own, as before) in the window between the welcome and the session's level, as
	// the NPC picks (RollHook) refuse then. Seeded at each game's own level there, a holder would be rolled with the same
	// dice at different levels and kept that roll until it respawned.
	[[nodiscard]] constexpr std::optional<std::uint16_t> RollLevel(bool a_ownRule, std::uint16_t a_sessionLevel)
	{
		if (a_ownRule) {
			return std::uint16_t{ 0 };
		}
		if (a_sessionLevel == 0) {
			return std::nullopt;
		}
		return a_sessionLevel;
	}

	// ---- Seeds ------------------------------------------------------------------------------------------------------

	inline constexpr std::uint64_t ITEM_TAG = 0x4C56'4C49'5445'4D53ull;  // apart from the NPC picks' seeds (SharedRoll::SeedOf)
	inline constexpr std::uint64_t AFTER_TAG = 0x4146'5445'524C'4953ull;  // the draws after a list (its items' mods), apart from the list's own

	// One holder's roll: the session, the holder's key, what is rolled and the epoch.
	[[nodiscard]] constexpr std::uint64_t SeedOf(std::uint64_t a_session, std::uint64_t a_holderKey, Kind a_kind, std::uint32_t a_epoch)
	{
		using SharedRoll::Combine;
		return Combine(Combine(Combine(Combine(ITEM_TAG, a_session), a_holderKey), static_cast<std::uint64_t>(a_kind)), a_epoch);
	}

	// The seed a list read within a roll starts from: the roll's, the list's key (0 for a list with none: one made at run
	// time) and how many times this roll read that list before.
	[[nodiscard]] constexpr std::uint64_t ListSeed(std::uint64_t a_roll, std::uint64_t a_listKey, std::uint32_t a_ordinal)
	{
		using SharedRoll::Combine;
		return Combine(Combine(a_roll, a_listKey), a_ordinal);
	}

	// What the draws after that list (until the next list) start from.
	[[nodiscard]] constexpr std::uint64_t AfterSeed(std::uint64_t a_roll, std::uint64_t a_listKey, std::uint32_t a_ordinal)
	{
		return SharedRoll::Combine(ListSeed(a_roll, a_listKey, a_ordinal), AFTER_TAG);
	}

	// ---- The dice ---------------------------------------------------------------------------------------------------

	// What the engine's generate_canonical<float> gives its callers (1.11.240 +165B6A0): a number in [0, 1). Ours are
	// multiples of 2^-24, never 1, so a caller's "random(n) = floor(u * n)" stays below n.
	struct Stream
	{
		std::uint64_t state = 0;

		constexpr std::uint64_t Next()
		{
			state += 0x9E3779B97F4A7C15ull;  // SplitMix64
			std::uint64_t z = state;
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
			return z ^ (z >> 31);
		}

		constexpr float Canonical()
		{
			return static_cast<float>(Next() >> 40) * (1.0f / 16777216.0f);
		}
	};

	// How many times a roll read each list: the first 16 lists by key, any after them on one shared count (a roll reads a
	// handful). Trivially copyable, so a Context lives in a thread_local without dynamic init.
	class Lists
	{
	public:
		static constexpr std::size_t MAX = 16;

		constexpr std::uint32_t Next(std::uint64_t a_key)
		{
			for (std::size_t i = 0; i < used; ++i) {
				if (keys[i] == a_key) {
					return counts[i]++;
				}
			}
			if (used < MAX) {
				keys[used] = a_key;
				counts[used] = 1;
				++used;
				return 0;
			}
			return MAX + overflow++;  // past MAX lists: still a count of its own, the same in every game that read the same lists
		}

	private:
		std::array<std::uint64_t, MAX> keys{};
		std::array<std::uint32_t, MAX> counts{};
		std::uint32_t                  used = 0;
		std::uint32_t                  overflow = 0;
	};

	// One holder's roll in progress on a thread.
	struct Context
	{
		bool          armed = false;
		Kind          kind = Kind::kNone;
		std::uint32_t ref = 0;       // the holder (our form ID: for the log)
		std::uint32_t epoch = 0;
		std::uint16_t level = 0;     // the session's NPC level (0: each game's own level)
		std::uint64_t seed = 0;      // SeedOf
		Stream        stream;
		Lists         lists;
		std::uint32_t listsRead = 0;
		std::uint32_t draws = 0;
		std::uint32_t levelsSet = 0;

		[[nodiscard]] static constexpr Context Arm(Kind a_kind, std::uint32_t a_ref, std::uint64_t a_seed, std::uint32_t a_epoch, std::uint16_t a_level)
		{
			Context out;
			out.armed = true;
			out.kind = a_kind;
			out.ref = a_ref;
			out.epoch = a_epoch;
			out.level = a_level;
			out.seed = a_seed;
			out.stream.state = a_seed;
			return out;
		}

		// A list is about to be read: its own seed. Returns its ordinal, for After.
		constexpr std::uint32_t BeginList(std::uint64_t a_listKey)
		{
			const auto ordinal = lists.Next(a_listKey);
			stream.state = ListSeed(seed, a_listKey, ordinal);
			++listsRead;
			return ordinal;
		}

		// The list was read: what comes after it (the items' mods, the next entries) starts from a seed of its own too.
		constexpr void EndList(std::uint64_t a_listKey, std::uint32_t a_ordinal)
		{
			stream.state = AfterSeed(seed, a_listKey, a_ordinal);
		}

		constexpr float Draw()
		{
			++draws;
			return stream.Canonical();
		}

		// The player's level the list code reads beside the level it is given (Actor::GetLevel on the player: a list's cap at
		// the player's level and its epic loot's reshape): the session's while a roll at the session's level runs, so a level-5
		// and a level-30 player read a list the same; nothing (each game's own player's) otherwise, `own` included.
		[[nodiscard]] constexpr std::optional<std::uint16_t> PlayerLevel() const
		{
			if (armed && level != 0) {
				return level;
			}
			return std::nullopt;
		}
	};
}
