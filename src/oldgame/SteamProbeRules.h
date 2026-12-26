#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>

// What the Steam check on old Fallout 4 (SteamProbe.cpp) goes by. No game and no Steam needed, so it is unit tested.
//
// The old game's steam_api64.dll has no ISteamNetworkingMessages, which carries the mod's messages between players. The
// Steam client that runs beside the game has it, whatever the game's library is. The old library can ask that client for an
// interface by its version name, and the check finds out whether it is handed out.
namespace SteamProbeRules
{
	using Clock = std::chrono::steady_clock;

	// The version names the mod uses on 1.11.240 (steam/SteamApi.cpp, by the accessors that end in the same numbers).
	inline constexpr std::string_view MESSAGES = "SteamNetworkingMessages002";
	inline constexpr std::string_view UTILS = "SteamNetworkingUtils004";

	// The place of a function in an interface's table, in bytes. Each is where 1.11.240's steam_api64.dll goes for the export
	// of the same name, which tests/SteamProbeTests.cpp reads in that file where it is there.
	struct Slot
	{
		std::string_view name;
		std::size_t      at = 0;
	};
	inline constexpr Slot RELAY_STATUS{ "SteamAPI_ISteamNetworkingUtils_GetRelayNetworkStatus", 0x08 };
	inline constexpr Slot START_RELAY{ "SteamAPI_ISteamNetworkingUtils_CheckPingDataUpToDate", 0x38 };
	inline constexpr Slot SET_CONFIG{ "SteamAPI_ISteamNetworkingUtils_SetConfigValue", 0x80 };
	inline constexpr Slot GET_CONFIG{ "SteamAPI_ISteamNetworkingUtils_GetConfigValue", 0x88 };
	inline constexpr std::array UTILS_SLOTS{ RELAY_STATUS, START_RELAY, SET_CONFIG, GET_CONFIG };
	// The messages' own, which the check never calls. It only looks whether the table has functions there.
	inline constexpr std::array MESSAGES_SLOTS{
		Slot{ "SteamAPI_ISteamNetworkingMessages_SendMessageToUser", 0x00 },
		Slot{ "SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel", 0x08 },
		Slot{ "SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser", 0x10 },
		Slot{ "SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser", 0x18 },
		Slot{ "SteamAPI_ISteamNetworkingMessages_GetSessionConnectionInfo", 0x28 },
	};
	// SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess has no place of its own: it is CheckPingDataUpToDate with this age.
	inline constexpr float ANY_AGE = 1e10f;

	// An interface as it was handed out, with the name it was asked for by. Only As lets go of the pointer, and only for that
	// very name, so nothing is called through one that did not come or that is another version's.
	class Handed
	{
	public:
		constexpr Handed() = default;
		constexpr Handed(std::string_view a_version, void* a_pointer) :
			version(a_version), pointer(a_pointer) {}

		[[nodiscard]] constexpr void* As(std::string_view a_version) const { return !a_version.empty() && a_version == version ? pointer : nullptr; }

	private:
		std::string_view version;
		void*            pointer = nullptr;
	};

	// ESteamNetworkingAvailability.
	inline constexpr int READY = 100;
	[[nodiscard]] constexpr std::string_view StatusName(int a_status)
	{
		switch (a_status) {
		case -102:
			return "cannot try";
		case -101:
			return "failed";
		case -100:
			return "was ready, is not now";
		case -10:
			return "trying again";
		case 0:
			return "unknown";
		case 1:
			return "never tried";
		case 2:
			return "waiting for something else";
		case 3:
			return "trying";
		case READY:
			return "ready";
		default:
			return "a status without a name here";
		}
	}

	// The relay network's status is logged as it changes, until it is ready or the time is up.
	inline constexpr auto WAIT = std::chrono::seconds(30);
	struct Watch
	{
		enum class Say
		{
			kNothing,
			kChanged,
			kReady,
			kTimeUp,
		};

		Clock::time_point since{};
		int               last = 0;
		bool              told = false;

		Say Next(int a_status, Clock::time_point a_now)
		{
			if (a_status == READY) {
				return Say::kReady;
			}
			if (a_now - since >= WAIT) {
				return Say::kTimeUp;
			}
			if (told && a_status == last) {
				return Say::kNothing;
			}
			last = a_status;
			told = true;
			return Say::kChanged;
		}
	};
}
