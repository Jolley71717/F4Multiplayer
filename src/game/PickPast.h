#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

// The crosshair on a friend who stands in front of something: what is behind them wins. Players who loot together stand in
// each other's way, and E on the friend opened the window to give them something, where the chest was meant. The engine's
// own pick finds what is behind: it goes through all its cast met and passes over an actor that doesn't count, so it is run
// a second time with the friends' stand-ins not counting, and reach, walls, small things and the prompt stay the game's.
// PressPast.h is the older way for a door alone, after the press. It still serves a door the pick itself doesn't meet.
//
// The choice only, free of the game, so it is tested (tests/PickPastTests.cpp).
namespace PickPast
{
	// The friend the first pick ended on, and our player.
	struct Friend
	{
		bool standIn = false;   // the pick is on a friend's stand-in at all
		bool downed = false;    // E is for helping them up
		bool rides = false;     // in a vertibird or a vehicle, or our player is: E is for that (Rides::PressOn)
		bool building = false;  // our player is in workshop mode
		bool targeting = false; // ... or in VATS
	};

	// What is done with the crosshair on them: looked past, or left on them and why.
	enum class Word : std::uint8_t
	{
		kPast,
		kNoFriend,
		kDowned,
		kRides,
		kBuilding,
		kTargeting,
		kCount
	};

	[[nodiscard]] constexpr Word WordOn(const Friend& a_friend)
	{
		return !a_friend.standIn   ? Word::kNoFriend
		     : a_friend.downed    ? Word::kDowned
		     : a_friend.rides     ? Word::kRides
		     : a_friend.building  ? Word::kBuilding
		     : a_friend.targeting ? Word::kTargeting
		                          : Word::kPast;
	}

	// Whether to look behind them.
	[[nodiscard]] constexpr bool Looks(const Friend& a_friend) { return WordOn(a_friend) == Word::kPast; }

	// The word on each friend's stand-in, by its form ID. The game picks in a job of its own, on whichever thread takes it,
	// and what we know of the friends is the main thread's: so that writes the words down once a frame, and the pick reads
	// them here. One frame old at most. The lock is held for a copy or a search of a few numbers and nothing else.
	class Words
	{
	public:
		struct Entry
		{
			std::uint32_t figure = 0;
			Word          word = Word::kNoFriend;
		};

		// In place of all there were.
		void Set(std::span<const Entry> a_entries)
		{
			const std::scoped_lock l{ lock };
			entries.assign(a_entries.begin(), a_entries.end());
			any.store(!entries.empty(), std::memory_order_release);
		}

		// Whether there is any: asked at every pick, without the lock.
		[[nodiscard]] bool Any() const { return any.load(std::memory_order_acquire); }

		[[nodiscard]] Word On(std::uint32_t a_figure) const
		{
			const std::scoped_lock l{ lock };
			const auto             it = std::ranges::find(entries, a_figure, &Entry::figure);
			return it != entries.end() ? it->word : Word::kNoFriend;
		}

	private:
		mutable std::mutex lock;
		std::vector<Entry> entries;
		std::atomic<bool>  any{ false };
	};

	// What the second pick ended on, as the engine gives it.
	struct Found
	{
		bool something = false;  // it ended on a reference at all
		bool container = false;  // the settlement's workbench is one too
		bool item = false;       // a thing that lies there and can be taken
		bool workbench = false;  // furniture to craft at. A seat or a bed is none
		bool door = false;
		bool actor = false;
		bool dead = false;  // ... and dead
	};

	// Whether what is behind takes the friend's place under the crosshair. A closed list: a seat, a button or a living person
	// behind a friend isn't what was meant with the friend in front.
	[[nodiscard]] constexpr bool Wins(const Found& a_found)
	{
		if (!a_found.something) {
			return false;
		}
		if (a_found.actor) {
			return a_found.dead;
		}
		return a_found.container || a_found.item || a_found.workbench || a_found.door;
	}

	// One look of the picker, which is run once or twice and whose result is kept back meanwhile: so the game hears of one
	// result a look, and of none in between. Lives no longer than the look. Result: what the picker stores.
	template <class Result>
	class Look
	{
	public:
		// The picker stores a_result.
		void Keep(const Result& a_result) { (second ? behind : front) = a_result; }

		// From here on it is the run that looks behind the friend.
		void LookBehind() { second = true; }
		[[nodiscard]] bool LooksBehind() const { return second; }

		[[nodiscard]] const std::optional<Result>& Front() const { return front; }
		[[nodiscard]] const std::optional<Result>& Behind() const { return behind; }

		// The one to store: what is behind if it wins, else the first run's. None only when the picker stored none.
		[[nodiscard]] const std::optional<Result>& Choose(bool a_wins) const { return a_wins && behind ? behind : front; }

	private:
		std::optional<Result> front;
		std::optional<Result> behind;
		bool                  second = false;
	};

	// The picker of the crosshair (+994B80) and where it is called (the player's update, +D70BE0).
	inline constexpr std::uint64_t PLAYER_UPDATE = 2233116;
	inline constexpr std::size_t   PICK_CALL = 0x12D;
	inline constexpr std::uint64_t PICKER = 2219554;
	// Its question whether an actor counts (+997330): of each actor its cast met, and of the one the player's own side names.
	inline constexpr std::uint64_t COUNTS = 2219556;
	inline constexpr std::array    COUNTS_CALLS{ std::size_t{ 0xB40 }, std::size_t{ 0x1C93 } };
	// Where it stores its result (+994570).
	inline constexpr std::uint64_t STORE = 2219550;
	inline constexpr std::size_t   STORE_CALL = 0x225B;
}
