#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>

// When a player's game is given Vault 88's workbench, and its build areas, that another player's control board opened.
//
// The vault isn't given by a stage: the press that takes the board makes the workbench the player's, or opens the area, and
// then sets the stage. Only the stage is shared. So a game whose own quest has that stage done, and whose vault isn't its
// player's, makes the same call itself (src/game/VaultShare.cpp).
//
// - By what the save holds, not by the stage's arrival: one who joins late, and a save from before this, are mended alike.
// - Nothing is taken away, and a vault the player had and lost (an unhappy settlement, a raid) isn't given back.
// - One call at a time, and none asked again while it may still run: an area's call adds to the workbench's build budget, by
//   reading it and writing it back.
// - An area only while the player's game has it loaded: its call turns on what is placed around it.
//
// Kept free of the game so it can be tested: tests/VaultRulesTests.cpp.
namespace VaultRules
{
	using Clock = std::chrono::steady_clock;

	inline constexpr auto CALL_TAKES = std::chrono::seconds(30);  // by then a call has run, or never will
	inline constexpr int  MAX_CALLS = 3;                          // for one place, until the next load

	// The workbench, or one build area.
	struct Place
	{
		std::uint32_t ref = 0;
		bool          done = false;    // the stage that its press sets is done in this game
		bool          theirs = false;  // this game's player has it
		bool          lost = false;    // ... or had it, and lost it
		bool          busy = false;    // its script is at a press just now
		bool          ready = false;   // it can be given where it stands now
	};

	// Whether it is to be given.
	[[nodiscard]] constexpr bool Wants(const Place& a_place)
	{
		return a_place.ref != 0 && a_place.done && !a_place.theirs && !a_place.lost;
	}

	class Calls
	{
	public:
		// The place whose call is to be made now: the first that wants one. It counts as made.
		std::optional<std::uint32_t> Next(std::span<const Place> a_places, Clock::time_point a_now)
		{
			if (running != 0) {
				for (const auto& place : a_places) {
					if (place.ref == running && place.theirs) {
						running = 0;
					}
				}
				if (running != 0 && a_now - since < CALL_TAKES) {
					return std::nullopt;
				}
				running = 0;
			}
			for (const auto& place : a_places) {
				if (!Wants(place) || place.busy || !place.ready) {
					continue;
				}
				auto& count = made[place.ref];
				if (count >= MAX_CALLS) {
					continue;
				}
				++count;
				running = place.ref;
				since = a_now;
				return running;
			}
			return std::nullopt;
		}

		[[nodiscard]] int Made(std::uint32_t a_ref) const
		{
			const auto it = made.find(a_ref);
			return it != made.end() ? it->second : 0;
		}

		// A load: no call outlives it.
		void Loaded()
		{
			made.clear();
			running = 0;
		}

	private:
		std::map<std::uint32_t, int> made;
		std::uint32_t                running = 0;
		Clock::time_point            since{};
	};
}
