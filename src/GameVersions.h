#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <string_view>

// Which Fallout 4 versions the plugin runs in (StartupCheck.h acts on it, EngineCheck.h checks each but the tested one).
// One DLL serves them all: the game's functions are named by Address Library ID, and the numbers are kept from patch to
// patch within a family of versions. Pure, so it is unit tested.
namespace GameVersions
{
	struct Version
	{
		std::uint16_t major = 0;
		std::uint16_t minor = 0;
		std::uint16_t build = 0;
		std::uint16_t sub = 0;

		auto operator<=>(const Version&) const = default;
	};

	// The versions whose Address Library numbers belong together. The code names everything by the Anniversary number.
	// An ID with another number in another family has a row in EngineIds.h (FamilyId), and only those need one.
	enum class Family : std::uint8_t
	{
		kOldGen,       // up to 1.10.163: every number differs (not supported, FamilyId has room for it)
		kNextGen,      // 1.10.980 and 1.10.984: functions have the Anniversary's numbers, most of the global data does not
		kAnniversary,  // 1.11.137 and later
	};

	enum class Support : std::uint8_t
	{
		kRefused,       // the mod stays off
		kLookedAt,      // the mod stays off after EngineCheck has compared the game's code and written what it found to the log
		kExperimental,  // it runs after EngineCheck has looked at the game's code, and says so in the log and the game
		kTested,        // the version the mod is built for and tested in
	};

	// The tested version (CommonLibF4's RUNTIME_LATEST, which Startup.cpp checks).
	inline constexpr Version TESTED{ 1, 11, 240, 0 };
	// Old-gen's last version. The plugin as such is refused there; with a setting on, a small core of its own runs instead
	// (oldgame/OldGame.h, asked before anything below is).
	inline constexpr Version OLD_GAME{ 1, 10, 163, 0 };
	inline constexpr std::string_view OLD_GAME_SETTING = "bExperimentalOldGame";  // the setting that turns it on
	inline constexpr Version FIRST_NEXT_GEN{ 1, 10, 980, 0 };
	inline constexpr Version FIRST_ANNIVERSARY{ 1, 11, 137, 0 };

	// The others it may run in. A version that is not here is refused, however close: nobody has looked at its Address
	// Library file (tests/EngineIdsTests.cpp does, for each of these). Not 1.11.137 and 1.11.159, each the newest for about a
	// week: their code passes the check too, but F4SE's builds for them can't be had, so they can't be played.
	inline constexpr std::array EXPERIMENTAL{
		Version{ 1, 11, 169, 0 },
		Version{ 1, 11, 191, 0 },
		Version{ 1, 11, 221, 0 },
	};

	// Next-gen, which it can't run in yet. The functions are there, but some structures are laid out otherwise (the frame
	// timer, the message box, the script machine), and the plugin reads and writes all of them as 1.11.240 has them. A launch
	// there writes to the log which functions differ, which is what the work on it needs.
	inline constexpr std::array LOOKED_AT{
		Version{ 1, 10, 980, 0 },
		Version{ 1, 10, 984, 0 },
	};

	[[nodiscard]] constexpr Family FamilyOf(const Version& a_version)
	{
		return a_version < FIRST_NEXT_GEN ? Family::kOldGen : a_version < FIRST_ANNIVERSARY ? Family::kNextGen : Family::kAnniversary;
	}

	[[nodiscard]] constexpr Support SupportOf(const Version& a_version)
	{
		if (a_version == TESTED) {
			return Support::kTested;
		}
		for (const auto& one : EXPERIMENTAL) {
			if (one == a_version) {
				return Support::kExperimental;
			}
		}
		for (const auto& one : LOOKED_AT) {
			if (one == a_version) {
				return Support::kLookedAt;
			}
		}
		return Support::kRefused;
	}
}
