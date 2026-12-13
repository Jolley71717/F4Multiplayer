#include "game/ConsoleQueue.h"

#include "MainThread.h"
#include "game/ConsoleHold.h"
#include "game/TextureFlush.h"

#include <array>
#include <atomic>
#include <cstring>
#include <format>
#include <utility>

namespace ConsoleQueue
{
	namespace
	{
		// 1.11.240, by Address Library ID (ConsoleHold.h: how each was read).
		constexpr REL::ID     ON_IDLE{ 2228917 };  // Main::OnIdle (+C339D0): calls the walk at +0xDC4 (+C34794)
		constexpr REL::ID     WALK{ 2248538 };     // Console_RunQueuedCommands (+1036880)
		constexpr std::size_t CALL_STUB = 14;      // what a write_call<5> takes of the trampoline

		using WalkFn = void (*)();
		WalkFn originalWalk = nullptr;

		std::atomic<bool> installed{ false };
		bool              inWalk = false;  // the main thread's alone: set only around the walk, which runs on it
		ConsoleHold::Held held;            // the main thread's alone

		// For net status, from any thread.
		std::atomic<std::uint64_t> heldCount{ 0 };
		std::atomic<std::uint64_t> heldWalks{ 0 };
		std::atomic<std::size_t>   heldMost{ 0 };
		std::atomic<std::uint64_t> postedCount{ 0 };
		std::atomic<bool>          heldLogged{ false };
		std::atomic<bool>          postedLogged{ false };

		void Execute(const std::string& a_command)
		{
			RE::Console::ExecuteCommand(a_command.c_str());
		}

		// Replaces Main::OnIdle's call of Console_RunQueuedCommands (+C34794): what is asked for inside the walk is held,
		// and handed to the engine's queue, in order, once the walk is over (the queue empty then: growing it is safe).
		void WalkHook()
		{
			inWalk = true;
			originalWalk();
			inWalk = false;
			// An exception must never escape into the game's frame loop.
			try {
				auto lines = held.Take();
				if (lines.empty()) {
					return;
				}
				heldWalks.store(held.Walks(), std::memory_order_relaxed);
				REX::DEBUG("ConsoleQueue: {} command(s) held in the console queue's walk go to it now", lines.size());
				for (const auto& line : lines) {
					Execute(line);
				}
			} catch (...) {
				REX::ERROR("ConsoleQueue: handing the held commands to the console failed");
			}
		}

		bool MainRuns()
		{
			return std::strcmp(MainThread::HookState(), "failed") != 0;
		}
	}

	bool Install()
	{
		if (installed) {
			return true;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("ConsoleQueue: no room for the hook ({} bytes free); a console command asked for in a console save or load can still crash the game",
				trampoline.free_size());
			return false;
		}
		const auto                  site = ON_IDLE.address() + ConsoleHold::WALK_CALL;
		std::array<std::uint8_t, 5> bytes{};
		std::memcpy(bytes.data(), reinterpret_cast<const void*>(site), bytes.size());
		if (TextureFlush::CallTarget(bytes, site) != WALK.address()) {
			REX::WARN("ConsoleQueue: Main::OnIdle doesn't call the console queue's walk where 1.11.240 does (another plugin's patch?); left as it is");
			return false;
		}
		originalWalk = reinterpret_cast<WalkFn>(trampoline.write_call<5>(site, &WalkHook));
		installed = true;
		REX::INFO("ConsoleQueue: the console queue's walk (+{:X}+{:X}) is marked; our commands asked for inside it wait for its end", ON_IDLE.offset(),
			ConsoleHold::WALK_CALL);
		return true;
	}

	namespace
	{
		// a_handedOver: a command another thread asked for, run where the main thread's work runs (counted and logged when
		// it was handed over, not again).
		void Dispatch(std::string a_command, bool a_handedOver)
		{
			const bool onMain = MainThread::IsMain();
			switch (ConsoleHold::RouteFor(onMain, onMain && inWalk, MainRuns())) {
			case ConsoleHold::Route::kNow:
				Execute(a_command);
				return;
			case ConsoleHold::Route::kHold:
				if (!heldLogged.exchange(true)) {
					REX::INFO("ConsoleQueue: '{}' asked for while the console queue runs (a console save or load?): held until it returns, as is every "
					          "one after (net status counts them)",
						a_command);
				}
				held.Hold(std::move(a_command));
				heldCount.store(held.Total(), std::memory_order_relaxed);
				heldMost.store(held.Most(), std::memory_order_relaxed);
				return;
			case ConsoleHold::Route::kPost:
				if (!a_handedOver) {
					if (!postedLogged.exchange(true)) {
						REX::INFO("ConsoleQueue: '{}' asked for off the main thread: handed to it, as is every one after (net status counts them)", a_command);
					}
					postedCount.fetch_add(1, std::memory_order_relaxed);
				}
				// A frame before the game window is hooked runs off the main thread too: it hands the command on again.
				MainThread::Post([command = std::move(a_command)]() mutable { Dispatch(std::move(command), true); });
				return;
			}
		}
	}

	void Run(std::string a_command)
	{
		Dispatch(std::move(a_command), false);
	}

	std::string Describe()
	{
		return std::format("consoleGuard={} consoleHeld={} consoleHeldWalks={} consoleHeldMost={} consolePosted={}", installed ? "on" : "off",
			heldCount.load(std::memory_order_relaxed), heldWalks.load(std::memory_order_relaxed), heldMost.load(std::memory_order_relaxed),
			postedCount.load(std::memory_order_relaxed));
	}
}
