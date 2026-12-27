#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

// Message boxes a friend's quest stage would open here, left out. Kept free of the game so it can be tested; the hook is
// StageBoxes.cpp's.
//
// A friend's stage set here runs its script as it ran in their game. Some tell the player what they just did with their own
// hands, in a message box: "You replace the broken cable with a new power cable" (The Last Voyage of the U.S.S.
// Constitution's 521 to 526, GitHub #1302). Here it stops the game over something another player did.
//
// Message.Show (+1114F30, ID 2252172) makes a box of a message with flag 1, and the script sleeps until its button is pressed
// and gets that button's number. Without the flag it is a line in the corner, which stops nobody and stays. A box with no
// button of its own, or one, has one answer, 0: left out, the script is told that at once and does the rest of its work. One with a choice
// is the player's to make, and is never left out.
namespace StageBoxes
{
	using Clock = std::chrono::steady_clock;

	// A stage's script runs a moment after the stage is set, later on a game that lags behind on its scripts, and may wait
	// before it shows its box (AchievementGate's marks are kept as long).
	inline constexpr auto MARK_FOR = std::chrono::minutes(5);

	inline constexpr std::uint32_t BOX = 1;  // BGSMessage::flags: a message box, not a line in the corner

	// Whether a message is a box that asks nothing.
	[[nodiscard]] constexpr bool AsksNothing(std::uint32_t a_flags, std::size_t a_buttons)
	{
		return (a_flags & BOX) != 0 && a_buttons <= 1;
	}

	// The stages set here for a friend, each until MARK_FOR after.
	class Marks
	{
	public:
		void Set(std::uint32_t a_quest, std::uint16_t a_stage, Clock::time_point a_now)
		{
			std::erase_if(marks, [&](const Mark& a_mark) { return a_now - a_mark.at >= MARK_FOR || (a_mark.quest == a_quest && a_mark.stage == a_stage); });
			marks.push_back({ a_quest, a_stage, a_now });
		}

		[[nodiscard]] bool Friends(std::uint32_t a_quest, std::uint16_t a_stage, Clock::time_point a_now) const
		{
			return std::ranges::any_of(marks, [&](const Mark& a_mark) { return a_mark.quest == a_quest && a_mark.stage == a_stage && a_now - a_mark.at < MARK_FOR; });
		}

		void Clear() { marks.clear(); }

		[[nodiscard]] std::size_t Size() const { return marks.size(); }

	private:
		struct Mark
		{
			std::uint32_t     quest;
			std::uint16_t     stage;
			Clock::time_point at;
		};

		std::vector<Mark> marks;
	};

	// A friend's stage is set here: its boxes are left out. Main thread.
	void StageSet(std::uint32_t a_quest, std::uint16_t a_stage);

	// A save was loaded: what its scripts show is this game's own.
	void OnGameLoaded();

	// Main thread, in the world: keeps the hook on Message.Show.
	void Keep();
}
