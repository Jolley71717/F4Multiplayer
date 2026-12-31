#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

// The script calls that take the player somewhere, or take their controls or their screen: one list for the classifier,
// which looks for them in the scripts (QuestClassifier.cpp), and for the hooks that leave them out of a friend's stage set
// here long after or far away (src/game/StoryNatives.cpp). What one knows the other does: a call told as a move and then
// not left out would move a late joiner all the same.
namespace PlayerCalls
{
	enum class Kind : std::uint8_t
	{
		kMoves,   // takes the player somewhere
		kTakes,   // takes their controls or their screen
		kAsks,    // asks whether something stands where the others are: a script loops on it (StoryRuns::Asked)
		kGives,   // takes an item of the player's: only caps count (each player would pay for the one who did it)
	};

	// Whom it is done to.
	enum class On : std::uint8_t
	{
		kSelf,   // the player is what it is called on
		kFirst,  // the player is its first argument (Activate's)
		kAll,    // it has no reference: the player's screen or controls
		kAny,    // whatever it is called on
	};

	// What its arguments must be for it to count: a call that gives back what another took is never left out, nor told as a
	// move. Left out, it would keep a player's screen or controls taken by something that wasn't left out.
	enum class When : std::uint8_t
	{
		kAlways,
		kTrue,     // the first, or left out where the script's own default is true
		kFalse,    // the first
		kAnyTrue,  // DisablePlayerControls: each true takes something, each false leaves it as it is (+112D330, ID 2252674)
	};

	// What a call gives back as it takes: done all the same when the call is left out.
	enum class GivesBack : std::uint8_t
	{
		kNothing,
		kItself,     // PopTo takes its own effect off before it puts the other on (+11465F0, ID 2253148). Told as no move: what it takes off was one
		kCrossFade,  // ApplyCrossFade takes the last one's place
	};

	struct Call
	{
		std::string_view type, name;
		bool             global = false;
		Kind             kind = Kind::kMoves;
		On               on = On::kSelf;
		When             when = When::kAlways;
		bool             travels = false;  // far enough for the others to be brought along (a scene's or a line's)
		GivesBack        back = GivesBack::kNothing;
	};

	// Whether a call with these arguments counts. One that isn't known (none) may be either.
	constexpr bool Counts(const Call& a_call, std::span<const std::optional<bool>> a_args)
	{
		switch (a_call.when) {
		case When::kTrue:
			return a_args.empty() || a_args[0].value_or(true);
		case When::kFalse:
			return !a_args.empty() && !a_args[0].value_or(false);
		case When::kAnyTrue:
			return a_args.empty() || std::ranges::any_of(a_args, [](const auto& a) { return a.value_or(true); });
		default:
			return true;
		}
	}

	inline constexpr std::array CALLS{
		Call{ "ObjectReference", "MoveTo", false, Kind::kMoves, On::kSelf, When::kAlways, true },
		Call{ "Game", "FastTravel", true, Kind::kMoves, On::kAll, When::kAlways, true },
		Call{ "Game", "FadeOutGame", true, Kind::kTakes, On::kAll, When::kTrue },
		Call{ "InputEnableLayer", "DisablePlayerControls", false, Kind::kTakes, On::kAll, When::kAnyTrue },
		Call{ "ObjectReference", "MoveToNode", false, Kind::kMoves, On::kSelf, When::kAlways, true },
		Call{ "ObjectReference", "MoveToMyEditorLocation", false, Kind::kMoves, On::kSelf, When::kAlways, true },
		Call{ "ObjectReference", "MoveToNearestNavmeshLocation" },
		Call{ "ObjectReference", "SetPosition" },
		Call{ "ObjectReference", "TranslateTo" },
		Call{ "ObjectReference", "SplineTranslateTo" },
		Call{ "ObjectReference", "SplineTranslateToRefNode" },
		Call{ "Actor", "SnapIntoInteraction" },
		Call{ "ObjectReference", "Activate", false, Kind::kMoves, On::kFirst },
		Call{ "InputEnableLayer", "EnableMovement", false, Kind::kTakes, On::kAll, When::kFalse },
		Call{ "Game", "SetPlayerAIDriven", true, Kind::kTakes, On::kAll, When::kTrue },
		Call{ "Actor", "SetRestrained", false, Kind::kTakes, On::kSelf, When::kTrue },
		Call{ "ImageSpaceModifier", "Apply", false, Kind::kTakes, On::kAll },
		Call{ "ImageSpaceModifier", "ApplyCrossFade", false, Kind::kTakes, On::kAll, When::kAlways, false, GivesBack::kCrossFade },
		Call{ "ImageSpaceModifier", "PopTo", false, Kind::kTakes, On::kAll, When::kAlways, false, GivesBack::kItself },
		Call{ "ObjectReference", "RemoveItem", false, Kind::kGives },
		Call{ "ObjectReference", "Is3DLoaded", false, Kind::kAsks, On::kAny },
		Call{ "ObjectReference", "WaitFor3DLoad", false, Kind::kAsks, On::kAny },
	};
	// The first four are what a caught-up stage can't be set without having watched; the rest are watched as their scripts load.
	inline constexpr std::size_t NEEDED = 4;

	constexpr bool Same(std::string_view a, std::string_view b)
	{
		const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
		return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](char x, char y) { return lower(x) == lower(y); });
	}

	// The call of this name, a script's own function (a_global: Game.FadeOutGame) or a reference's.
	constexpr const Call* Find(std::string_view a_name, bool a_global)
	{
		const auto it = std::ranges::find_if(CALLS, [&](const Call& c) { return c.global == a_global && Same(c.name, a_name); });
		return it == CALLS.end() ? nullptr : &*it;
	}
}
