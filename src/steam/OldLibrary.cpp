#include "steam/OldLibrary.h"

#include "CallGuard.h"

#include <cstring>
#include <span>

#include <Windows.h>

namespace SteamApi::OldLibrary
{
	namespace
	{
		bool (*startRelay)(void*, float) = nullptr;

		void StartRelay(void* a_utils)
		{
			startRelay(a_utils, ANY_AGE);
		}

		template <class T>
		T Export(HMODULE a_library, const char* a_name)
		{
			return reinterpret_cast<T>(::GetProcAddress(a_library, a_name));
		}

		// The address lies in a loaded module, so it is no leftover of something freed.
		bool InModule(const void* a_address)
		{
			HMODULE module = nullptr;
			return a_address && ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(a_address), &module) && module;
		}

		void* At(void* a_interface, const Slot& a_slot)
		{
			const auto table = *static_cast<const std::byte* const*>(a_interface);
			void*      function = nullptr;
			std::memcpy(&function, table + a_slot.at, sizeof(function));
			return function;
		}

		template <class T>
		void Take(T& a_out, void* a_interface, const Slot& a_slot)
		{
			a_out = reinterpret_cast<T>(CallGuard::Wrap(At(a_interface, a_slot), a_slot.name));
		}

		// Whether it came, and its table is a module's with a function at each place we know. Says in a_why what is wrong.
		bool Usable(void* a_interface, std::string_view a_version, std::span<const Slot> a_slots, std::string& a_why)
		{
			if (!a_interface) {
				a_why = std::format("the Steam client gave no {} (a Steam client too old for it)", a_version);
				return false;
			}
			if (!InModule(*static_cast<void* const*>(a_interface))) {
				a_why = std::format("the Steam client's {} has no table in a module", a_version);
				return false;
			}
			for (const auto& slot : a_slots) {
				if (!InModule(At(a_interface, slot))) {
					a_why = std::format("the Steam client's {} has no function at +{:X}", a_version, slot.at);
					return false;
				}
			}
			return true;
		}
	}

	Answer Fill(Api& a_api, void* a_library, std::string& a_why)
	{
		const auto library = static_cast<HMODULE>(a_library);
		const auto client = Export<void* (*)()>(library, "SteamClient");
		const auto user = Export<int (*)()>(library, "SteamAPI_GetHSteamUser");
		const auto pipe = Export<int (*)()>(library, "SteamAPI_GetHSteamPipe");
		const auto ask = Export<void* (*)(void*, int, int, const char*)>(library, "SteamAPI_ISteamClient_GetISteamGenericInterface");
		if (!client || !user || !pipe || !ask) {
			a_why = std::format("the game's steam_api64.dll has no {}", !client ? "SteamClient" : !user ? "SteamAPI_GetHSteamUser" : !pipe ? "SteamAPI_GetHSteamPipe" : "SteamAPI_ISteamClient_GetISteamGenericInterface");
			return Answer::kNever;
		}
		const int  userHandle = user();
		const int  pipeHandle = pipe();
		void* const steam = userHandle != 0 && pipeHandle != 0 ? client() : nullptr;
		if (!steam) {
			return Answer::kNotYet;
		}
		// The utils belong to no user, and 1.11.240's library asks for them so.
		const Handed messages{ MESSAGES, ask(steam, userHandle, pipeHandle, MESSAGES.data()) };
		const Handed utils{ UTILS, ask(steam, 0, pipeHandle, UTILS.data()) };
		if (!Usable(messages.As(MESSAGES), MESSAGES, MESSAGES_SLOTS, a_why) || !Usable(utils.As(UTILS), UTILS, UTILS_SLOTS, a_why)) {
			return Answer::kNever;
		}
		const auto ours = messages.As(MESSAGES);
		Take(a_api.SendMessageToUser, ours, SEND);
		Take(a_api.ReceiveMessagesOnChannel, ours, RECEIVE);
		Take(a_api.AcceptSessionWithUser, ours, ACCEPT);
		Take(a_api.CloseSessionWithUser, ours, CLOSE);
		Take(a_api.GetSessionConnectionInfo, ours, CONNECTION_INFO);
		a_api.ReleaseMessage = Release;
		const auto network = utils.As(UTILS);
		Take(a_api.GetRelayNetworkStatus, network, RELAY_STATUS);
		Take(a_api.SetConfigValue, network, SET_CONFIG);
		Take(a_api.GetConfigValue, network, GET_CONFIG);
		Take(startRelay, network, START_RELAY);
		a_api.InitRelayNetworkAccess = StartRelay;
		a_api.messages = ours;
		a_api.utils = network;
		return Answer::kReady;
	}
}
