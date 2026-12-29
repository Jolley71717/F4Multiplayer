#include "game/EngineTrace.h"

#include "Config.h"
#include "DevChannel.h"
#include "EngineCheck.h"
#include "Log.h"
#include "game/RemotePlayers.h"
#include "trace/Trace.h"

#include <Windows.h>

#include <fstream>
#include <vector>

// wingdi.h defines ERROR, which collides with REX::ERROR.
#undef ERROR

namespace EngineTrace
{
	namespace
	{
		constexpr int PLAYERS_EVERY = 30;  // frames between refreshes of the players filter's list

		// a_size bytes of our own, executable, within a jump's reach (1.5 GB either way) of the game's code. Not the shared
		// trampoline (F4SE::Init's 2048 bytes, mostly spoken for: main.cpp): the trace's stubs need up to 64 KB of their own.
		std::uintptr_t AllocateNear(std::uintptr_t a_image, std::size_t a_size)
		{
			SYSTEM_INFO info{};
			GetSystemInfo(&info);
			const std::uintptr_t     grain = info.dwAllocationGranularity;
			constexpr std::uintptr_t REACH = 0x60000000;
			const auto               up = [&](std::uintptr_t a_at) { return (a_at + grain - 1) / grain * grain; };
			std::uintptr_t           at = a_image > REACH ? up(a_image - REACH) : grain;
			const std::uintptr_t     end = a_image + REACH;
			while (at < end) {
				MEMORY_BASIC_INFORMATION region{};
				if (VirtualQuery(reinterpret_cast<const void*>(at), &region, sizeof(region)) != sizeof(region)) {
					return 0;
				}
				const auto base = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
				const auto next = base + region.RegionSize;
				if (region.State == MEM_FREE) {
					const auto start = up(base);
					if (start + a_size <= next) {
						if (const auto got = VirtualAlloc(reinterpret_cast<void*>(start), a_size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)) {
							return reinterpret_cast<std::uintptr_t>(got);
						}
					}
				}
				at = next > at ? next : at + grain;
			}
			return 0;
		}

		class PluginHost final : public Trace::Host
		{
		public:
			std::uintptr_t StubMemory(std::size_t a_size) override { return AllocateNear(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)), a_size); }

			void Info(std::string_view a_line) override { REX::INFO("{}", a_line); }
			void Warn(std::string_view a_line) override { REX::WARN("{}", a_line); }
			void Flush() override { Log::Flush(); }

			bool WriteRows(std::string_view a_name, std::span<const std::string> a_lines) override
			{
				const auto path = Log::Path().empty() ? DevChannel::DevFile(a_name) : Log::Path().parent_path() / a_name;
				if (path.empty()) {
					return false;
				}
				std::ofstream file{ path, std::ios::trunc };
				for (const auto& line : a_lines) {
					file << line << '\n';
				}
				return static_cast<bool>(file);
			}
		};

		PluginHost  host;
		int         playersIn = 0;
		std::string pending;  // sEngineTrace's probes, put in at the first frame on the main thread
		DWORD       mainThread = 0;
	}

	void Install()
	{
		mainThread = GetCurrentThreadId();  // F4SE loads the plugin on the game's main thread
		Trace::Init(host, static_cast<std::uint32_t>(mainThread));
		const auto& list = Config::Get().engineTrace;
		if (list.empty()) {
			return;
		}
		// Game code is patched only for a developer or the rig, as the dev channel's other probes are: a player's ini with
		// the key copied from the docs, or a rig ini not put back, patches nothing.
		if (!Config::Get().devChannel) {
			REX::WARN("EngineTrace: sEngineTrace = {} is ignored: it needs bDevChannel=1", list);
			return;
		}
		// Not now: at the first frame, once every plugin has hooked what it hooks at load. A probe's place another plugin
		// has patched by then is refused (its bytes checked first); one patched later copies our jump, not the game's.
		REX::WARN("EngineTrace: sEngineTrace = {}: these probes are put in at the first frame and record from then", list);
		pending = list;
	}

	void Frame()
	{
		// Only on the main thread: RunFrame also runs on a job thread before the window is hooked, and patching suspends
		// every thread but the caller.
		if (!pending.empty() && GetCurrentThreadId() == mainThread) {
			REX::INFO("EngineTrace: sEngineTrace: {}", Trace::Command("on " + pending));
			pending.clear();
		}
		if (Trace::WantsPlayers() && playersIn-- <= 0) {
			playersIn = PLAYERS_EVERY;
			std::vector<std::uint32_t> ids{ 0x14 };  // our own player
			for (const auto& info : RemotePlayers::List()) {
				if (info.actor) {
					ids.push_back(info.actor->GetFormID());
				}
			}
			Trace::SetPlayers(ids);
		}
		Trace::Tick();
	}

	std::string Command(std::string_view a_args)
	{
		if (!EngineCheck::On(EngineIds::Feature::kEngineTrace)) {
			return "error: the engine trace is off in this game version (its log says why)";
		}
		if (a_args.find("players") != std::string_view::npos) {
			playersIn = 0;  // the list at once, not up to PLAYERS_EVERY frames on
		}
		return Trace::Command(a_args);
	}
}
