#pragma once

#include <chrono>
#include <optional>
#include <string_view>

// A piece a friend builds at our settlement is placed by our game (WorkshopSync's FinishPiece), so its scripts run here. A mod's
// script may want to know whether a player placed it: Sim Settlements 2's plot asks "is this game's player in workshop mode?" when
// the placed event comes, keeps the answer in its own property bPlacedByPlayer, and gives itself a foundation and a power pole
// (and picks its plan and its settler) only when it is true. Our player isn't in workshop mode while a friend builds, so a
// friend's plot stood without the two (issue 1290). A player did place it, so we write that in the property ourselves, on a
// friend's piece alone, right before its placed event. Never the workshop's own "in workshop mode": doors, HUD and quests read
// that as our player building. By the property's name and type, never by a mod's form ids. Such a script only ever sets the
// property to true, and it is saved with the piece. Kept free of the game so the rule can be tested.
namespace PlacedByPlayer
{
	inline constexpr std::string_view PROPERTY = "bPlacedByPlayer";

	// How long a piece whose scripts aren't bound yet is looked at again. A plot reads the property half a second after its
	// start, which can't come before the scripts are bound; past that a set is still made, and said to be late.
	inline constexpr std::chrono::milliseconds IN_TIME{ 500 };
	inline constexpr std::chrono::seconds      GIVE_UP{ 10 };

	// What a look at the piece found.
	struct Look
	{
		bool                carries = false;  // its base carries scripts
		bool                bound = false;    // a script is bound to it (a plain ObjectReference object is none)
		std::optional<bool> value;            // the property, when a bound script has one of that name that is a Bool
	};

	enum class Do
	{
		kNothing,  // no such property, or true already
		kSet,
		kSetLate,  // set, but later than IN_TIME after the piece was placed: the script may have read it by then
		kWait,     // its scripts aren't bound yet: look again
		kGiveUp,   // nor after GIVE_UP
	};

	[[nodiscard]] constexpr Do Next(const Look& a_look, std::chrono::steady_clock::duration a_since)
	{
		if (a_look.value) {
			return *a_look.value ? Do::kNothing : a_since > IN_TIME ? Do::kSetLate : Do::kSet;
		}
		if (a_look.bound || !a_look.carries) {
			return Do::kNothing;
		}
		return a_since >= GIVE_UP ? Do::kGiveUp : Do::kWait;
	}
}
