#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// Which plugins are the game's own (Official.h asks), kept free of the game so it can be tested.
//
// The game's own rule (1.11.240): +22B4830 (ID 4506389) says a plugin is the game's own when it is one of the add-on
// masters it names in a table (+22B4730, ID 4506387, reads it: DLCRobot.esm, DLCworkshop01.esm, DLCCoast.esm,
// DLCworkshop02.esm, DLCworkshop03.esm, DLCNukaWorld.esm, DLCUltraHighResolution.esm, DLCDummy10thAnniversary.esm),
// or a Creation: +22B44F0 (ID 4506384), the names the game read from Fallout4.ccc in the game's folder (+22B52A0,
// ID 4506405) and those its Creations menu adds (+22B4410, ID 4506382). The "is this game modded" test (+2EF920,
// ID 2192358) asks the same two. So a Creation is told by what the game itself lists, not by its file name: a
// Bethesda Creation of the Anniversary Edition or a later one counts once the game lists it, and a mod named cc*.esl
// does not.
//
// A Creation the host lets differ (sIgnoredPlugins) is not counted: one game may not have it, so its quests and lines
// are not the session's to share.
namespace OfficialFiles
{
	namespace detail
	{
		constexpr char Lower(char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c - 'A' + 'a') : a_c; }
	}

	constexpr bool SameName(std::string_view a_a, std::string_view a_b)
	{
		return std::ranges::equal(a_a, a_b, [](char a, char b) { return detail::Lower(a) == detail::Lower(b); });
	}

	// Fallout4.esm and the add-on masters the game names (+2F999F0, the table +22B4730 reads).
	inline constexpr std::array<std::string_view, 9> GAME_MASTERS{ "Fallout4.esm", "DLCRobot.esm", "DLCworkshop01.esm", "DLCCoast.esm",
		"DLCworkshop02.esm", "DLCworkshop03.esm", "DLCNukaWorld.esm", "DLCUltraHighResolution.esm", "DLCDummy10thAnniversary.esm" };

	constexpr bool IsGameMaster(std::string_view a_name)
	{
		return std::ranges::any_of(GAME_MASTERS, [&](std::string_view a_master) { return SameName(a_name, a_master); });
	}

	// Whether a plugin is the game's own: a game master, or a Creation (a_creation: the game lists it, ID 4506384) that
	// the host does not let differ (a_letDiffer: sIgnoredPlugins, any case).
	inline bool IsOfficial(std::string_view a_name, bool a_creation, std::span<const std::string> a_letDiffer)
	{
		if (a_name.empty()) {
			return false;
		}
		if (IsGameMaster(a_name)) {
			return true;
		}
		return a_creation && std::ranges::none_of(a_letDiffer, [&](const std::string& a_differs) { return SameName(a_name, a_differs); });
	}

	// A form's id as its own plugin numbers it (no load order's index). The inverse of what the game does to each form id
	// it reads from a plugin (+2F91C0, ID 2192549): a light plugin's (flag 0x200, kSmallFile) becomes FE, its light
	// index in the next 12 bits, and the id's own last 12 bits; any other's gets the plugin's index in its top byte.
	constexpr std::uint32_t LocalId(std::uint32_t a_formId, bool a_light)
	{
		return a_formId & (a_light ? 0x00000FFFu : 0x00FFFFFFu);
	}
}
