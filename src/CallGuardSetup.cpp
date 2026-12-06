#include "CallGuardSetup.h"

#include "CallGuard.h"
#include "Config.h"

#include <Windows.h>

#include <array>

// wingdi.h defines ERROR, which collides with REX::ERROR.
#undef ERROR

namespace CallGuardSetup
{
	namespace
	{
		void Log(bool a_warn, std::string_view a_line)
		{
			if (a_warn) {
				REX::WARN("{}", a_line);
			} else {
				REX::INFO("{}", a_line);
			}
		}
	}

	void Install()
	{
		if (!Config::Get().callGuard) {
			CallGuard::Disable();
			REX::INFO("Call guard: off (bCallGuard): the mod's calls into Windows' network and timer functions are not checked");
			return;
		}
		CallGuard::SetLog(&Log);
		if (!CallGuard::Ready()) {
			REX::WARN("Call guard: not in (this build has none, or its stubs are not as built); the mod's calls into Windows are not checked");
			return;
		}
		HMODULE self = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&Install), &self) || !self) {
			REX::WARN("Call guard: not in (the mod's own module not found)");
			return;
		}
		// ENet's sockets, its clock (timeGetTime) and the timer resolution it sets; the standard library's clock
		// (QueryPerformanceCounter, through steady_clock) and its sleeps. Steam's flat API is guarded where it is looked
		// up (SteamApi.cpp).
		constexpr std::array<std::string_view, 3> timers{ "timeGetTime", "timeBeginPeriod", "timeEndPeriod" };
		constexpr std::array<std::string_view, 3> clock{ "QueryPerformanceCounter", "QueryPerformanceFrequency", "Sleep" };
		const auto network = CallGuard::GuardImports(self, "ws2_32.dll");
		const auto timing = CallGuard::GuardImports(self, "winmm.dll", timers) + CallGuard::GuardImports(self, "kernel32.dll", clock);
		REX::INFO("Call guard: {} network and {} timer functions of Windows the mod calls are checked at every call: a register one of them changes and does not put back is put back and logged (bCallGuard)",
			network, timing);
		LookForHooks("at load");
	}

	void LookForHooks(std::string_view a_when)
	{
		for (const auto& line : CallGuard::CheckHooks()) {
			REX::WARN("Call guard ({}): {}", a_when, line);
		}
	}
}
