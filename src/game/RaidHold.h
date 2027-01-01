#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

// Nuka-World's raids on a settlement, and whose it is meanwhile (docs/DESIGN.md, "A settlement under a raid").
//
// A raider boss's player can raid a settlement they own themselves. The raid takes it from them as it begins (the workbench has no
// owner any more) and gives it back only at the end, if it becomes an outpost. To the session that would be a settlement lost: a
// friend who owns the same place would become its runner as soon as nobody stood there, the player's pieces would leave the
// session, and the shared storage would close, all of it to be turned round again an hour later. So while the raid goes on, the
// raider's game goes on naming the settlement as theirs, and nothing changes hands before it is over.
//
// Read from the raid's own quest a few times a second (Reading) and never saved, so a save loaded in the middle says the same. Kept free of the game
// so it can be tested: tests/RaidHoldTests.cpp.
namespace RaidHold
{
	// The script every raid's own extends, and what it holds: the alias of the raided workbench, and whether the settlement was the
	// player's as the raid was agreed. A raid is known by these, so one another plugin makes out of the same script is one too.
	inline constexpr std::string_view SCRIPT = "DLC04:DLC04RaidParentScript";
	inline constexpr std::string_view WORKSHOP = "Workshop";
	inline constexpr std::string_view WAS_OWNED = "bLocationPlayerOwned";

	// The raid takes the settlement from the player at BEGUN (the stage is marked done before its script clears the owner), and
	// every way out ends at OVER: an outpost (the player owns it again well before), a vassal or a failure (nobody's).
	inline constexpr std::uint16_t BEGUN = 20;
	inline constexpr std::uint16_t OVER = 1000;

	// A raid's quest as it is now.
	struct Raid
	{
		std::uint32_t bench = 0;  // the raided workbench (0: can't be read)
		bool          running = false;
		bool          begun = false;
		bool          over = false;
		bool          wasOwned = false;  // the settlement was the player's before it: one that wasn't is no more theirs for the raid
		bool          ownedNow = false;  // the workbench's owner was the player as this was read
		std::uint32_t quest = 0;         // the raid's own quest
	};

	[[nodiscard]] constexpr bool Underway(const Raid& a_raid) { return a_raid.running && a_raid.begun && !a_raid.over; }

	[[nodiscard]] constexpr bool Holds(const Raid& a_raid, std::uint32_t a_bench)
	{
		return a_bench != 0 && a_raid.bench == a_bench && a_raid.wasOwned && Underway(a_raid);
	}

	// Whether the settlement counts as the player's: its workbench's owner says so, or a raid of theirs on it goes on.
	[[nodiscard]] constexpr bool Owns(bool a_ownerIsPlayer, std::uint32_t a_bench, std::span<const Raid> a_raids)
	{
		return a_ownerIsPlayer || std::ranges::any_of(a_raids, [&](const Raid& a_raid) { return Holds(a_raid, a_bench); });
	}

	// The raids as the main thread last read them, for every thread that asks whose a settlement is: the quests and their scripts
	// are read once in EVERY, not for every workbench asked about, and every thread gets the same answer.
	class Reading
	{
	public:
		using Clock = std::chrono::steady_clock;

		static constexpr auto EVERY = std::chrono::milliseconds(250);
		static constexpr auto FRESH = std::chrono::seconds(1);  // Underway's: some readings old at most

		[[nodiscard]] bool Due(Clock::time_point a_now) const
		{
			const std::scoped_lock l{ lock };
			return !raids || a_now - at >= EVERY;
		}

		// a_raids: every raid whose quest runs, one agreed and not begun included.
		void Take(std::vector<Raid> a_raids, Clock::time_point a_now)
		{
			const std::scoped_lock l{ lock };
			raids = std::move(a_raids);
			at = a_now;
		}

		// All of them. None: nothing is read yet.
		[[nodiscard]] std::optional<std::vector<Raid>> All() const
		{
			const std::scoped_lock l{ lock };
			return raids;
		}

		// The world is another: nothing read before holds.
		void Clear()
		{
			const std::scoped_lock l{ lock };
			raids.reset();
		}

		// Whether the settlement counts as the player's. a_ownerIsPlayer is read as it is asked, the raids a moment ago: a raid that
		// hadn't begun then, on a settlement that was the player's then and no longer is, has begun since. None: nothing is read yet.
		[[nodiscard]] std::optional<bool> Owns(bool a_ownerIsPlayer, std::uint32_t a_bench) const
		{
			if (a_ownerIsPlayer) {
				return true;
			}
			const std::scoped_lock l{ lock };
			if (!raids) {
				return std::nullopt;
			}
			return std::ranges::any_of(*raids, [&](Raid a_raid) {
				a_raid.begun = a_raid.begun || a_raid.ownedNow;
				return Holds(a_raid, a_bench);
			});
		}

		// Whether that quest is a raid of our player's underway. No without a fresh reading: none is taken while a save loads, and the
		// last one is of the world before it.
		[[nodiscard]] bool Underway(std::uint32_t a_quest, Clock::time_point a_now) const
		{
			const std::scoped_lock l{ lock };
			return a_quest != 0 && raids && a_now - at <= FRESH && std::ranges::any_of(*raids, [&](const Raid& a_raid) { return a_raid.quest == a_quest && RaidHold::Underway(a_raid); });
		}

	private:
		mutable std::mutex               lock;
		std::optional<std::vector<Raid>> raids;
		Clock::time_point                at{};
	};
}
