#pragma once

#include "game/StageRules.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

// Stages that start a long script of the quest's own in each game, and what a friend's stages must not do to it. A stage's
// own waits are StageRules' wait column (25 s at most, and every other quest stands still for them). These run on in a
// quest script's timer for much longer, and they hold up their own quest alone. Kept free of the game so it can be tested.
//
// Last Voyage of the U.S.S. Constitution (MS11): its 950 starts ms11script's launch timer. 3.5 s later the ship at the bank
// goes and the flying one plays its launch, 28.5 s after 950 the damaged tower comes in, 32.5 s after it the landed ship,
// and 48.5 s after it the script hands the flying ship over to be taken away and sets 975, whose script waits 3 s and stops
// the quest. A stopped quest's aliases are empty, and the launch reaches every one of its ships and markers through them. So
// a friend's 975 set on the heels of a 950 (a player who joins after the launch gets both in one go) ends the launch before
// it began: the ship stays at the bank for good, with nothing at the landing place.
namespace LongScripts
{
	using Clock = std::chrono::steady_clock;

	// A friend's stage that ends what the script still needs.
	struct EndRow
	{
		StageRules::File     file;
		std::uint32_t        quest;   // in its file
		std::uint16_t        stage;   // the stage that ends the quest
		std::uint16_t        starts;  // the stage that starts the script
		std::chrono::seconds runs;    // how long the script runs from there, in play
	};
	inline constexpr std::array END_ROWS{
		EndRow{ StageRules::File::kFallout4, 0x022A02, 975, 950, std::chrono::seconds(51) },  // MS11: the launch, 48.5 s
	};

	inline const EndRow* FindEnd(StageRules::File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto it = std::ranges::find_if(END_ROWS, [&](const EndRow& a_row) { return a_row.file == a_file && a_row.quest == a_quest && a_row.stage == a_stage; });
		return it != END_ROWS.end() ? &*it : nullptr;
	}

	// The time such stages have waited here. Counted from the first look at the stage, not from the script's start, which this
	// game doesn't always see (its own copy of the countdown can have set 950). In a game whose script runs to its end that
	// costs nothing: the script sets the stage itself, and the friend's is dropped as done.
	class Waits
	{
	public:
		// The longest time one look counts for: a loading screen or a menu between two looks is no play, and no script runs in it.
		static constexpr auto MAX_LOOK = std::chrono::seconds(1);

		// One look at the stage. a_started: the stage that starts the script is done here. True while the stage is to wait. One
		// that waited its time never waits again (until Clear: a load, another session): it can still be held for another
		// reason, a fight say, and is looked at again after it.
		bool Look(std::uint64_t a_key, const EndRow& a_row, bool a_started, Clock::time_point a_now)
		{
			if (!a_started) {
				kept.erase(a_key);
				return false;
			}
			auto& wait = kept.try_emplace(a_key, Wait{ {}, a_now }).first->second;
			if (wait.played >= a_row.runs) {
				return false;
			}
			wait.played += (std::min)(a_now - wait.seen, Clock::duration(MAX_LOOK));
			wait.seen = a_now;
			return wait.played < a_row.runs;
		}

		void Clear() { kept.clear(); }

	private:
		struct Wait
		{
			Clock::duration   played{};
			Clock::time_point seen{};
		};
		std::map<std::uint64_t, Wait> kept;
	};

	// A stage whose script kills the player where something comes down. In play they see it coming. A player who is caught up
	// to it (they joined or loaded a save long after) may be standing there for reasons of their own, so it waits until they
	// are clear. One that comes live is set at once: their own game shows the ship fly in, as it does for the friend who did it.
	struct DangerRow
	{
		StageRules::File file;
		std::uint32_t    quest;
		std::uint16_t    stage;
		std::uint32_t    worldspace;  // its form ID here (Fallout4.esm is always the first file)
		float            x, y, z;
		float            radius;  // the script's own reach and some room
	};
	inline constexpr std::array DANGER_ROWS{
		// MS11: the launch kills a player within 3000 units of the flying ship's linked reference (001C01D4), 28.5 s in.
		DangerRow{ StageRules::File::kFallout4, 0x022A02, 950, 0x00003C, 27600.0f, -1824.0f, 5328.0f, 4000.0f },
	};

	inline const DangerRow* FindDanger(StageRules::File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto it = std::ranges::find_if(DANGER_ROWS, [&](const DangerRow& a_row) { return a_row.file == a_file && a_row.quest == a_quest && a_row.stage == a_stage; });
		return it != DANGER_ROWS.end() ? &*it : nullptr;
	}

	// Whether the stage waits for a player there. a_worldspace: the player's (0 indoors).
	[[nodiscard]] constexpr bool InDanger(const DangerRow& a_row, bool a_live, std::uint32_t a_worldspace, float a_x, float a_y, float a_z)
	{
		const float dx = a_x - a_row.x;
		const float dy = a_y - a_row.y;
		const float dz = a_z - a_row.z;
		return !a_live && a_worldspace == a_row.worldspace && dx * dx + dy * dy + dz * dz < a_row.radius * a_row.radius;
	}

	// The launch as the script leaves it for a player who stands where the ship comes down: it kills them, for the save they load
	// then to have none of it, and does nothing more. In a session they are helped up, or their god mode keeps them, and the launch
	// is over for good: the tower is broken, and the ship is neither in it nor gone from the bank with all that is fastened to it.
	// For a player far away the script goes on. What it does then is done here, once they are clear of the place, as it was for the
	// far one, whom the ship doesn't come down on either:
	//   the lifeboat and the rest fastened to the ship at the bank, and what its radar mended there, are switched off;
	//   the landed ship is switched on;
	//   the flying one goes, once the player is 2000 away from it (its handler's own script);
	//   the stage that ends the quest is set, which puts Ironsides and his navigator on the landed ship;
	//   and what followers say something at is switched on.
	struct LandingRow
	{
		StageRules::File             file;
		std::uint32_t                quest;
		std::uint16_t                starts;    // the stage that starts the script
		std::uint16_t                ends;      // the stage its far way ends with
		std::uint32_t                broken;    // switched on in both ways, some seconds before the script asks a second time where the player is
		std::uint32_t                fastened;  // switched off in the far way alone, before all else
		std::uint32_t                landed;    // switched on in the far way alone, 4 s after that
		std::array<std::uint32_t, 3> off;
		std::string_view             script;  // the quest's own, which names one more to switch on
		std::string_view             alsoOn;  // ... by this property
	};
	inline constexpr LandingRow LANDING{ StageRules::File::kFallout4, 0x022A02, 950, 975, 0x2469BC, 0x249CF2, 0x2496C7, { 0x249CF2, 0x0640B8, 0x107992 }, "MS11Script", "FollowerCommentMarker" };

	// How the launch stands in this game.
	struct LandingFacts
	{
		bool known = false;     // the quest and its three references are in this game
		bool started = false;   // LandingRow::starts is done
		bool broken = false;    // the references that are switched on
		bool fastened = false;
		bool landed = false;
	};
	// As the way that kills leaves it. The far way passes through it too, when the player left the place in its last seconds.
	[[nodiscard]] constexpr bool CutShort(const LandingFacts& a_facts)
	{
		return a_facts.known && a_facts.started && a_facts.broken && a_facts.fastened && !a_facts.landed;
	}

	// When the rest of a launch that was cut short is done.
	class Landing
	{
	public:
		// The far way is past it after 9 s; the rest is for a game that runs slowly.
		static constexpr auto STANDS_FOR = std::chrono::seconds(20);
		static constexpr auto MAX_LOOK = std::chrono::seconds(1);  // as Waits

		enum class Act
		{
			kNone,
			kWaits,   // cut short, and the player is not clear of it: said once
			kFinish,  // the rest is to be done now
		};

		// a_clear: the player is up, in the world, and away from where the ship comes down. a_paused: no script runs.
		Act Look(const LandingFacts& a_facts, bool a_clear, bool a_paused, Clock::time_point a_now)
		{
			if (!CutShort(a_facts)) {
				Clear();
				return Act::kNone;
			}
			if (seen && !a_paused) {
				played += (std::min)(a_now - *seen, Clock::duration(MAX_LOOK));
			}
			seen = a_now;
			if (played < STANDS_FOR) {
				return Act::kNone;
			}
			if (a_clear) {
				Clear();  // should it be so again, the time is counted anew
				return Act::kFinish;
			}
			return std::exchange(told, true) ? Act::kNone : Act::kWaits;
		}

		void Clear() { *this = {}; }

	private:
		Clock::duration                  played{};
		std::optional<Clock::time_point> seen;
		bool                             told = false;
	};

	// Whether a player is clear of where a_row's script brings something down. Indoors and in other worlds they are.
	[[nodiscard]] constexpr bool ClearOf(const DangerRow& a_row, std::uint32_t a_worldspace, float a_x, float a_y, float a_z)
	{
		return !InDanger(a_row, false, a_worldspace, a_x, a_y, a_z);
	}
}
