#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <utility>

// When a player's game is given Vault 88's workbench, and its build areas, that another player's control board opened.
//
// The vault isn't given by a stage: the press that takes the board makes the workbench the player's, or opens the area, and
// then sets the stage. Only the stage is shared. So a game whose own quest has that stage done, and whose vault isn't its
// player's, makes the same call itself (src/game/VaultShare.cpp).
//
// - By what the save holds, not by the stage's arrival: one who joins late, and a save from before this, are mended alike.
// - Nothing is taken away, and a vault the player had and lost (an unhappy settlement, a raid) isn't given back.
// - An area's call is made once until the next load: it adds to the workbench's build budget, and says that the area is open
//   only as it ends, so a second one behind it would add the same again, for good. The workbench's may be made again, as
//   it does nothing the second time.
// - One call at a time, as two areas' calls read the budget and write it back. The time a call is given is time played: no script
//   runs while a menu has the game stopped.
//   A press of the player's own in the very moment our call for that area runs could still add it twice: known, and left.
// - No area in the first seconds played after a load: a call that was under way in the save goes on from there.
// - An area only while the player's game has it loaded: its call turns on what is placed around it.
//
// Kept free of the game so it can be tested: tests/VaultRulesTests.cpp.
namespace VaultRules
{
	using Clock = std::chrono::steady_clock;

	inline constexpr auto CALL_TAKES = std::chrono::seconds(30);  // played: by then a call has run, or never will
	inline constexpr auto SETTLES = std::chrono::seconds(20);     // played: by then a call from before the load has run
	inline constexpr auto MAX_GAP = std::chrono::seconds(1);      // between two frames: longer is a hitch, in which no script ran
	inline constexpr int  BENCH_CALLS = 3;                        // until the next load
	inline constexpr int  AREA_CALLS = 1;

	// The workbench, or one build area.
	struct Place
	{
		std::uint32_t ref = 0;
		bool          bench = false;   // the workbench, not an area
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

	[[nodiscard]] constexpr int CallsFor(const Place& a_place) { return a_place.bench ? BENCH_CALLS : AREA_CALLS; }

	class Calls
	{
	public:
		// Each frame. a_stopped: a menu has the game stopped, or a loading screen is up.
		void Tick(Clock::time_point a_now, bool a_stopped)
		{
			const auto before = std::exchange(last, a_now);
			if (before && !a_stopped) {
				played += std::min<Clock::duration>(a_now - *before, MAX_GAP);
			}
		}

		// The place whose call is to be made now: the first that wants one. It counts as made.
		std::optional<std::uint32_t> Next(std::span<const Place> a_places)
		{
			if (running != 0) {
				for (const auto& place : a_places) {
					if (place.ref == running && place.theirs) {
						running = 0;
					}
				}
				if (running != 0 && played - since < CALL_TAKES) {
					return std::nullopt;
				}
				running = 0;
			}
			for (const auto& place : a_places) {
				if (!Wants(place) || place.busy || !place.ready || (!place.bench && played < SETTLES)) {
					continue;
				}
				auto& count = made[place.ref];
				if (count >= CallsFor(place)) {
					continue;
				}
				++count;
				running = place.ref;
				since = played;
				return running;
			}
			return std::nullopt;
		}

		[[nodiscard]] int Made(std::uint32_t a_ref) const
		{
			const auto it = made.find(a_ref);
			return it != made.end() ? it->second : 0;
		}

		// A load: what was asked before it is gone, but for what the save itself holds (SETTLES).
		void Loaded()
		{
			made.clear();
			running = 0;
			played = {};
			last.reset();
		}

	private:
		std::map<std::uint32_t, int> made;
		std::uint32_t                running = 0;
		Clock::duration              played{};  // since the load
		Clock::duration              since{};   // ... as the running call was made
		std::optional<Clock::time_point> last;
	};
}
