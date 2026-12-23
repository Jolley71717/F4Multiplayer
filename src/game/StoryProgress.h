#pragma once

#include "SessionListing.h"

#include <algorithm>
#include <array>
#include <cstdint>

// How far a game's main story is, in the few steps a listing tells anyone (SessionListing::Story): the last of these stages
// that is done. Each is one the game awards an achievement for (AchievementStages.h), so every way through the story passes
// it. Free of the game, so it can be tested; Story::Progress asks the loaded game.
namespace StoryProgress
{
	struct Milestone
	{
		std::uint32_t         quest;  // Fallout4.esm
		std::uint16_t         stage;
		SessionListing::Story step;
	};
	inline constexpr std::array MILESTONES{
		Milestone{ 0x01F25E, 210, SessionListing::Story::kEarly },      // MQ104: Unlikely Valentine
		Milestone{ 0x0229E9, 320, SessionListing::Story::kMiddle },     // MQ202: Dangerous Minds
		Milestone{ 0x0229EC, 200, SessionListing::Story::kLate },       // MQ207: Institutionalized
		Milestone{ 0x0229EE, 1000, SessionListing::Story::kFinished },  // MQ302: The Nuclear Option
		Milestone{ 0x0BAD00, 200, SessionListing::Story::kFinished },   // Inst308: Nuclear Family, the Institute's ending
	};

	static_assert(std::ranges::is_sorted(MILESTONES, {}, &Milestone::step));

	// a_done(quest, stage): that stage is done. A later step counts whether or not the ones before it are done (a mod may
	// skip some).
	template <class Done>
	[[nodiscard]] constexpr SessionListing::Story Of(Done&& a_done)
	{
		auto story = SessionListing::Story::kStart;
		for (const auto& [quest, stage, step] : MILESTONES) {
			if (a_done(quest, stage)) {
				story = step;
			}
		}
		return story;
	}
}
