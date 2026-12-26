#include "oldgame/SteamProbe.h"

#include "oldgame/SteamProbeRules.h"
#include "steam/SteamApi.h"

#include <atomic>
#include <cstring>
#include <filesystem>
#include <optional>
#include <span>
#include <string>

#include <Windows.h>

namespace OldGame::SteamProbe
{
	namespace
	{
		using namespace SteamProbeRules;

		enum class Step
		{
			kWaiting,   // for the game to have started Steam
			kWatching,  // the relay network's status
			kSettling,  // ready: a moment for its callback to come
			kOver,
		};

		constexpr int FAILED_EVENT = 1252;  // SteamNetworkingMessagesSessionFailed_t (SessionRequest is 1251)
		constexpr int FAILED_EVENT_SIZE = 696;  // its SteamNetConnectionInfo_t, never looked into
		constexpr int STATUS_EVENT = 1281;  // SteamRelayNetworkStatus_t
		constexpr int STATUS_EVENT_SIZE = 272;
		constexpr auto SETTLE = std::chrono::seconds(5);
		constexpr int FLAG_REGISTERED = 1;  // CCallbackBase's k_ECallbackFlagsRegistered

		// Only counts: what comes with one names a player, so it is not even read. On whichever thread the game asks Steam.
		class Counter final : public SteamApi::CallbackBase
		{
		public:
			explicit Counter(int a_size) :
				size(a_size) {}

			void Run(void*) override { ++came; }
			void Run(void*, bool, std::uint64_t) override { ++came; }
			int  GetCallbackSizeBytes() override { return size; }

			[[nodiscard]] bool Registered() const { return (flags & FLAG_REGISTERED) != 0; }
			[[nodiscard]] int  Came() const { return came.load(); }

		private:
			int              size;
			std::atomic<int> came{ 0 };
		};

		// Never deleted: Steam keeps the pointers.
		Counter& requests = *new Counter{ sizeof(SteamApi::SessionRequest) };
		Counter& failures = *new Counter{ FAILED_EVENT_SIZE };
		Counter& statuses = *new Counter{ STATUS_EVENT_SIZE };

		using StatusFn = int (*)(void*, void*);
		using StartFn = bool (*)(void*, float);
		using SetFn = bool (*)(void*, int, int, std::intptr_t, int, const void*);
		using GetFn = int (*)(void*, int, int, std::intptr_t, int*, void*, std::size_t*);

		Step              step = Step::kWaiting;
		Clock::time_point since{};
		Handed            utils;
		Watch             watch;
		bool              ready = false;

		template <class T>
		T Export(HMODULE a_module, const char* a_name)
		{
			return reinterpret_cast<T>(::GetProcAddress(a_module, a_name));
		}

		// The file name of the module an address is in, or "" for none.
		std::string ModuleOf(const void* a_address)
		{
			HMODULE module = nullptr;
			if (!a_address || !::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(a_address), &module)) {
				return {};
			}
			wchar_t    path[1024]{};
			const auto length = ::GetModuleFileNameW(module, path, static_cast<DWORD>(std::size(path)));
			return length == 0 || length >= std::size(path) ? "a module" : std::filesystem::path{ path }.filename().string();
		}

		template <class T>
		T At(void* a_interface, const Slot& a_slot)
		{
			const auto table = *static_cast<const std::byte* const*>(a_interface);
			void*      function = nullptr;
			std::memcpy(&function, table + a_slot.at, sizeof(function));
			return reinterpret_cast<T>(function);
		}

		// Asks the client for one, and looks whether its table is a module's and has a function at each place we know.
		Handed Ask(HMODULE a_library, std::string_view a_version, std::span<const Slot> a_slots)
		{
			const auto client = Export<void* (*)()>(a_library, "SteamClient")();
			const auto user = Export<int (*)()>(a_library, "SteamAPI_GetHSteamUser")();
			const auto pipe = Export<int (*)()>(a_library, "SteamAPI_GetHSteamPipe")();
			// The utils belong to no user, and 1.11.240's library asks for them so.
			const auto pointer = Export<void* (*)(void*, int, int, const char*)>(a_library, "SteamAPI_ISteamClient_GetISteamGenericInterface")(
				client, a_version == UTILS ? 0 : user, pipe, a_version.data());
			if (!pointer) {
				REX::WARN("Old game: Steam check: {} did not come back", a_version);
				return {};
			}
			const auto home = ModuleOf(*static_cast<void* const*>(pointer));
			if (home.empty()) {
				REX::WARN("Old game: Steam check: {} came back, but its table is in no module, so it is not used", a_version);
				return {};
			}
			for (const auto& slot : a_slots) {
				if (ModuleOf(At<void*>(pointer, slot)).empty()) {
					REX::WARN("Old game: Steam check: {} came back, but has no function at +{:X}, so it is not used", a_version, slot.at);
					return {};
				}
			}
			REX::INFO("Old game: Steam check: {} came back (from {})", a_version, home);
			return { a_version, pointer };
		}

		void Listen(HMODULE a_library)
		{
			const auto listen = Export<void (*)(SteamApi::CallbackBase*, int)>(a_library, "SteamAPI_RegisterCallback");
			listen(&requests, SteamApi::kSessionRequest);
			listen(&failures, FAILED_EVENT);
			listen(&statuses, STATUS_EVENT);
			const auto say = [](const Counter& a_counter) { return a_counter.Registered() ? "registered" : "NOT registered"; };
			REX::INFO("Old game: Steam check: callbacks: session request {}, session failed {}, relay status {}", say(requests), say(failures), say(statuses));
		}

		// Everything through Valve's relays, so that no player is told another's address, and the setting read back.
		void RelayOnly(void* a_utils)
		{
			const std::int32_t off = SteamApi::ICE_DISABLE;
			const bool         set = At<SetFn>(a_utils, SET_CONFIG)(a_utils, SteamApi::CONFIG_ICE_ENABLE, SteamApi::CONFIG_SCOPE_GLOBAL, 0, SteamApi::CONFIG_TYPE_INT32, &off);
			std::int32_t       value = -1;
			int                type = 0;
			std::size_t        size = sizeof(value);
			const int          result = At<GetFn>(a_utils, GET_CONFIG)(a_utils, SteamApi::CONFIG_ICE_ENABLE, SteamApi::CONFIG_SCOPE_GLOBAL, 0, &type, &value, &size);
			const bool         holds = set && result > 0 && type == SteamApi::CONFIG_TYPE_INT32 && size == sizeof(value) && value == off;
			REX::INFO("Old game: Steam check: relay-only rule {}, read back {} (result {}, type {}): {}", set ? "set" : "refused", value, result, type, holds ? "it holds" : "it does NOT hold");
		}

		void Begin(HMODULE a_library, Clock::time_point a_now)
		{
			const auto messages = Ask(a_library, MESSAGES, MESSAGES_SLOTS);
			utils = Ask(a_library, UTILS, UTILS_SLOTS);
			const auto pointer = utils.As(UTILS);
			if (!messages.As(MESSAGES) || !pointer) {
				REX::WARN("Old game: Steam check: over, not both came back, so nothing more was tried");
				step = Step::kOver;
				return;
			}
			RelayOnly(pointer);
			Listen(a_library);
			At<StartFn>(pointer, START_RELAY)(pointer, ANY_AGE);
			REX::INFO("Old game: Steam check: the relay network was asked to start");
			watch.since = a_now;
			step = Step::kWatching;
		}

		void Wait(Clock::time_point a_now)
		{
			if (since == Clock::time_point{}) {
				since = a_now;
				REX::INFO("Old game: Steam check: whether the Steam client gives this game what the mod's messages go over. Nothing is sent to anyone");
			}
			const auto library = ::GetModuleHandleW(L"steam_api64.dll");
			if (library) {
				for (const auto name : { "SteamClient", "SteamAPI_GetHSteamUser", "SteamAPI_GetHSteamPipe", "SteamAPI_ISteamClient_GetISteamGenericInterface", "SteamAPI_RegisterCallback" }) {
					if (!::GetProcAddress(library, name)) {
						REX::WARN("Old game: Steam check: over, the game's steam_api64.dll has no {}", name);
						step = Step::kOver;
						return;
					}
				}
				if (Export<int (*)()>(library, "SteamAPI_GetHSteamPipe")() != 0 && Export<int (*)()>(library, "SteamAPI_GetHSteamUser")() != 0 && Export<void* (*)()>(library, "SteamClient")()) {
					Begin(library, a_now);
					return;
				}
			}
			if (a_now - since >= WAIT) {
				REX::WARN("Old game: Steam check: over, {}", library ? "the game has not started Steam" : "the game has no steam_api64.dll loaded");
				step = Step::kOver;
			}
		}

		void Look(Clock::time_point a_now)
		{
			const auto pointer = utils.As(UTILS);
			if (!pointer) {
				step = Step::kOver;
				return;
			}
			const int  status = At<StatusFn>(pointer, RELAY_STATUS)(pointer, nullptr);
			const auto seconds = std::chrono::duration<float>(a_now - watch.since).count();
			const auto say = watch.Next(status, a_now);
			if (say == Watch::Say::kNothing) {
				return;
			}
			REX::INFO("Old game: Steam check: relay network after {:.1f} s: {} ({})", seconds, StatusName(status), status);
			if (say == Watch::Say::kChanged) {
				return;
			}
			ready = say == Watch::Say::kReady;
			since = a_now;
			step = Step::kSettling;
		}

		void End(Clock::time_point a_now)
		{
			if (a_now - since < SETTLE) {
				return;
			}
			REX::INFO("Old game: Steam check: over, the relay network is {}. Callbacks that came: relay status {}, session request {}, session failed {}",
				ready ? "ready" : "NOT ready after 30 s", statuses.Came(), requests.Came(), failures.Came());
			REX::INFO("Old game: Steam check: that session requests and failures arrive can't be shown by one player alone. It needs a second one");
			step = Step::kOver;
		}
	}

	void Frame()
	{
		const auto now = Clock::now();
		if (step == Step::kWaiting) {
			Wait(now);
		} else if (step == Step::kWatching) {
			Look(now);
		} else if (step == Step::kSettling) {
			End(now);
		}
	}
}
