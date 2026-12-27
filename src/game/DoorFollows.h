#pragma once

#include "game/StageRules.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

// Doors a quest's stage opens by an animation, and that must stand open once the stage is done. The stage is done once and
// plays the animation once, so a door that didn't take it stands shut for good, whatever the reason: the stage was set with the
// door not loaded (before StageNeedsRef had it, or by this player's own play), or the save was made in that state. Vault 81's
// (Nexus report, 2026-12-26: open for the host after the intercom talk, shut for the friend, and nothing opens it there).
//
// A game can also have passed that stage without doing it (a friend's 55 dropped as behind 100 by an older version) and have gone
// on to a stage nobody reaches but through the door: Vault 81's 1000 is set by 500 alone, 500 by the overseer inside. Either
// stage says that the door stands open. A quest's stages stay done after it stops: the engine clears them as it resets or starts
// a quest (+66BB30, ID 2207747), not as it stops one.
//
// So the door follows the story: its stage done here, the door loaded and standing at its closed pose for a while, its opening
// is played again. Once each time the door loads, and the log says what came of it. Never while the opening the stage itself
// played may still be on its way (OWN_OPENING). The engine's open state is no help: it reads closed for a gear door that is
// open. Its 3D's bound tells the two poses apart, measured in the game. A door at neither (another plugin's model, or one that
// moves) is left alone. Kept free of the game so it can be tested.
namespace DoorFollows
{
	using Clock = std::chrono::steady_clock;

	// A door's 3D as the game bounds it, in the world.
	struct Pose
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
		float radius = 0.0f;
	};

	struct Door
	{
		StageRules::File file;
		std::uint32_t    quest;    // in its file
		std::uint16_t    stage;    // the stage whose script opens it
		std::uint16_t    beyond;   // a later stage that is only reached through it
		std::uint32_t    door;     // in the same file
		std::string_view opening;  // the animation event the script plays on it
		Pose             closed;
		Pose             open;
		std::string_view what;
	};

	inline constexpr std::array DOORS{
		// V81_00_Intro 55 (OpenGearDoor plays "Stage2" on its alias VaultDoor). The poses: the rig, 2026-11-25 (`openstate`).
		Door{ StageRules::File::kFallout4, 0x000B8464, 55, 1000, 0x000A9B71, "Stage2", { 3535, -5326, 386, 776 }, { 3586, -5379, 330, 810 }, "Vault 81's gear door" },
		// DLC03_V118_Intro 100 (OpenGearDoor plays "Stage2" on its alias VaultDoor). 300 ends the talk at the front desk, inside. The
		// poses: the rig, 2026-12-27 (`openstate`).
		Door{ StageRules::File::kCoast, 0x0003389A, 100, 300, 0x000338E0, "Stage2", { -974, -303, 306, 776 }, { -1027, -354, 250, 810 }, "Vault 118's gear door" },
	};

	inline constexpr float POSE_NEAR = 12.0f;  // the two poses of either door are 34 to 56 apart in each number

	inline bool At(const Pose& a_is, const Pose& a_pose)
	{
		return std::abs(a_is.x - a_pose.x) <= POSE_NEAR && std::abs(a_is.y - a_pose.y) <= POSE_NEAR && std::abs(a_is.z - a_pose.z) <= POSE_NEAR &&
		       std::abs(a_is.radius - a_pose.radius) <= POSE_NEAR;
	}

	// Whether the story has the door open. a_done(stage): done in this game.
	template <class Done>
	bool StandsOpen(const Door& a_door, Done&& a_done)
	{
		return a_done(a_door.stage) || a_done(a_door.beyond);
	}

	// One look at a door.
	struct Look
	{
		bool                done = false;    // the story has it open here (StandsOpen)
		bool                paused = false;  // no script runs and nothing moves
		std::optional<Pose> pose;            // none: not loaded, switched off, or not in this game
	};

	enum class Act
	{
		kNone,
		kOpenedItself,  // it stood shut as its stage was done, and the stage's own opening took: said once, for the time it needs
		kPlay,        // stands shut with its stage done: play its opening
		kOpened,      // the opening played took: said once
		kStaysShut,   // it did not: said once, and left until the door loads again
	};

	class Watch
	{
	public:
		static constexpr auto SETTLE = std::chrono::seconds(5);        // shut this long after it loaded, its stage done before
		static constexpr auto OWN_OPENING = std::chrono::seconds(45);  // shut this long after its stage was done beside it: the klaxons go first
		static constexpr auto LONGEST_LOOK = std::chrono::seconds(1);  // a longer gap between two looks counts as this much

		Act See(std::size_t a_door, const Look& a_look, Clock::time_point a_now)
		{
			if (a_door >= DOORS.size()) {
				return Act::kNone;
			}
			auto&      state = states[a_door];
			const auto gap = state.last ? std::min<Clock::duration>(a_now - *state.last, LONGEST_LOOK) : Clock::duration::zero();
			state.last = a_now;
			state.took = a_look.paused ? state.took : state.took + gap;
			if (!a_look.pose) {
				state = {};  // loaded again, it is judged again
				return Act::kNone;
			}
			if (!a_look.done) {
				state = { .last = a_now, .sawUndone = true };
				return Act::kNone;
			}
			if (state.step == Step::kOver) {
				return Act::kNone;
			}
			if (!At(*a_look.pose, DOORS[a_door].closed)) {
				state.shutFor = {};
				if (state.step == Step::kPlayed && At(*a_look.pose, DOORS[a_door].open)) {
					state.step = Step::kOver;
					return Act::kOpened;
				}
				if (state.step == Step::kWatching && state.sawUndone && state.stoodShut && At(*a_look.pose, DOORS[a_door].open)) {
					state.step = Step::kOver;
					return Act::kOpenedItself;
				}
				return Act::kNone;
			}
			state.stoodShut = true;
			if (a_look.paused) {
				return Act::kNone;
			}
			state.shutFor += gap;
			if (state.shutFor < (state.sawUndone || state.step == Step::kPlayed ? OWN_OPENING : SETTLE)) {
				return Act::kNone;
			}
			shut = std::exchange(state.shutFor, {});
			if (state.step == Step::kPlayed) {
				state.step = Step::kOver;
				return Act::kStaysShut;
			}
			state.step = Step::kPlayed;
			state.took = {};
			return Act::kPlay;
		}

		// For the log, of what See just said: how long the door had stood shut (kPlay, kStaysShut), and how long it took from its
		// stage or from the opening played again until it stood open (kOpenedItself, kOpened). Play time.
		[[nodiscard]] Clock::duration Shut() const { return shut; }
		[[nodiscard]] Clock::duration Took(std::size_t a_door) const { return a_door < states.size() ? states[a_door].took : Clock::duration{}; }

		// A load: every door is judged anew.
		void Clear() { states = {}; }

	private:
		enum class Step
		{
			kWatching,
			kPlayed,
			kOver,
		};
		struct State
		{
			std::optional<Clock::time_point> last;
			bool                             sawUndone = false;  // its stage was done since it loaded: the stage's own opening plays
			Clock::duration                  shutFor{};          // at its closed pose with its stage done, in play
			Clock::duration                  took{};             // since its stage was done, or its opening was played again
			bool                             stoodShut = false;  // seen at its closed pose since its stage was done
			Step                             step = Step::kWatching;
		};
		std::array<State, DOORS.size()> states{};
		Clock::duration                 shut{};
	};
}
