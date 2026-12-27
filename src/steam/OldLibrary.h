#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "steam/SteamApi.h"

// Steam on old Fallout 4 (1.10.163), whose steam_api64.dll has no ISteamNetworkingMessages, which carries the mod's messages
// between players. The Steam client that runs beside the game has it, whatever the game's library is, and the old library can
// ask that client for an interface by its version name. The rules here need no game and no Steam, so they are unit tested.
namespace SteamApi::OldLibrary
{
	// The version names the mod uses on 1.11.240 (SteamApi.cpp, by the accessors that end in the same numbers).
	inline constexpr std::string_view MESSAGES = "SteamNetworkingMessages002";
	inline constexpr std::string_view UTILS = "SteamNetworkingUtils004";

	// The place of a function in an interface's table, in bytes. Each is where 1.11.240's steam_api64.dll goes for the export
	// of the same name, which tests/OldLibraryTests.cpp reads in that file where it is there.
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
	inline constexpr Slot SEND{ "SteamAPI_ISteamNetworkingMessages_SendMessageToUser", 0x00 };
	inline constexpr Slot RECEIVE{ "SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel", 0x08 };
	inline constexpr Slot ACCEPT{ "SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser", 0x10 };
	inline constexpr Slot CLOSE{ "SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser", 0x18 };
	inline constexpr Slot CONNECTION_INFO{ "SteamAPI_ISteamNetworkingMessages_GetSessionConnectionInfo", 0x28 };
	inline constexpr std::array MESSAGES_SLOTS{ SEND, RECEIVE, ACCEPT, CLOSE, CONNECTION_INFO };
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

	// What GetConfigValue answered for the relay-only rule (CONFIG_ICE_ENABLE).
	struct ReadBack
	{
		int          result = 0;  // ESteamNetworkingGetConfigValueResult: above 0 when there is a value
		int          type = 0;
		std::size_t  size = 0;
		std::int32_t value = ICE_DEFAULT;
	};

	// No connection may tell the other side our address: the rule was taken, and it reads back as it was set.
	[[nodiscard]] constexpr bool RelayOnlyHolds(bool a_set, const ReadBack& a_back)
	{
		return a_set && a_back.result > 0 && a_back.type == CONFIG_TYPE_INT32 && a_back.size == sizeof(a_back.value) && a_back.value == ICE_DISABLE;
	}

	// A message lets go of itself, by the function it came with: what SteamAPI_SteamNetworkingMessage_t_Release does in
	// 1.11.240's library.
	inline void Release(NetworkingMessage* a_message)
	{
		if (a_message && a_message->release) {
			reinterpret_cast<void (*)(NetworkingMessage*)>(a_message->release)(a_message);
		}
	}

	enum class Answer
	{
		kNotYet,  // the game has not started Steam
		kReady,
		kNever,   // something is missing: Steam is off this run, and a_why says what
	};

	// Asks the client for both interfaces and fills in what the mod calls of them. a_library: the game's steam_api64.dll.
	// Nothing in a_api is touched unless both came, by the names asked for, with a function at every place the mod uses.
	Answer Fill(Api& a_api, void* a_library, std::string& a_why);
}
