#include "game/ConsoleQueue.h"

#include "MainThread.h"
#include "game/ConsoleHold.h"
#include "game/TextureFlush.h"

#include <array>
#include <atomic>
#include <cstring>
#include <format>
#include <functional>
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
		// How deep the main thread is in the walk (the main thread's alone). The walk has one caller and never runs
		// itself, but a depth keeps a nested one, should another plugin's pump bring it about, from ending the hold early.
		std::uint32_t     walkDepth = 0;
		ConsoleHold::Held held;  // the main thread's alone
		ConsoleHold::Afters<std::function<void()>> afters;  // the main thread's alone (AfterLanding)

		// Loads ended (F4SE's post-load and new-game messages, from the load's thread): each command carries the count it
		// was asked for at, so a walk that a load ended in drops what it held for the world before (ConsoleHold.h).
		std::atomic<std::uint64_t> loadsEnded{ 0 };

		// For net status, from any thread.
		std::atomic<std::uint64_t> heldCount{ 0 };
		std::atomic<std::uint64_t> heldWalks{ 0 };
		std::atomic<std::size_t>   heldMost{ 0 };
		std::atomic<std::uint64_t> droppedCount{ 0 };
		std::atomic<std::uint64_t> postedCount{ 0 };
		std::atomic<std::uint32_t> loopWarnings{ 0 };
		std::atomic<bool>          postedLogged{ false };

		void Execute(const std::string& a_command)
		{
			RE::Console::ExecuteCommand(a_command.c_str());
		}

		std::string Joined(const std::vector<std::string>& a_lines)
		{
			std::string text;
			for (const auto& line : a_lines) {
				text += text.empty() ? "'" : ", '";
				text += line;
				text += "'";
			}
			return text;
		}

		// The held commands, once the outermost walk is over: those asked for before a load that ended in it are dropped,
		// the rest handed to the engine's queue in order (the queue empty then: growing it is safe).
		void HandOver()
		{
			auto       lines = held.Take(loadsEnded.load(std::memory_order_acquire));
			const auto dropped = held.LastDropped();
			if (dropped > 0) {
				droppedCount.store(held.Dropped(), std::memory_order_relaxed);
				REX::INFO("ConsoleQueue: a load ended in the console queue's walk: {} command(s) held for the world before it dropped", dropped);
			}
			if (lines.empty()) {
				return;
			}
			heldWalks.store(held.Walks(), std::memory_order_relaxed);
			if (held.Logged()) {
				REX::INFO("ConsoleQueue: {} command(s) asked for in the console queue's walk (a console save or load?), held, go to it now: {}{}", lines.size(),
					Joined(lines), held.Walks() == ConsoleHold::LOGGED_WALKS ? " (the last walk logged; net status counts them)" : "");
			}
			if (held.Looping()) {
				loopWarnings.fetch_add(1, std::memory_order_relaxed);
				REX::WARN("ConsoleQueue: {} walks in a row held commands of ours (a command whose effect asks for another, once a frame?); this one: {}",
					ConsoleHold::STREAK, Joined(lines));
			}
			for (const auto& line : lines) {
				Execute(line);
			}
		}

		// The work waiting for commands that have run now (AfterLanding), before the held ones are handed over: theirs waits
		// for the next walk. One that throws is logged, and the rest still run.
		void RunAfters()
		{
			for (auto& work : afters.Take(loadsEnded.load(std::memory_order_acquire))) {
				try {
					work();
				} catch (...) {
					REX::ERROR("ConsoleQueue: work waiting for a console command to land failed");
				}
			}
		}

		// Replaces Main::OnIdle's call of Console_RunQueuedCommands (+C34794): what is asked for inside the walk is held
		// until it is over.
		void WalkHook()
		{
			++walkDepth;
			originalWalk();
			--walkDepth;
			if (walkDepth > 0) {
				return;
			}
			// An exception must never escape into the game's frame loop.
			try {
				RunAfters();
				HandOver();
			} catch (...) {
				REX::ERROR("ConsoleQueue: handing the held commands to the console failed");
			}
		}

		bool MainRuns()
		{
			return std::strcmp(MainThread::HookState(), "failed") != 0;
		}

		// a_loads: the loads ended when the command was asked for. a_handedOver: a command another thread asked for, run
		// where the main thread's work runs (counted and logged when it was handed over, not again).
		void Dispatch(std::string a_command, std::uint64_t a_loads, bool a_handedOver)
		{
			const bool onMain = MainThread::IsMain();
			switch (ConsoleHold::RouteFor(onMain, onMain && walkDepth > 0, MainRuns())) {
			case ConsoleHold::Route::kNow:
				Execute(a_command);
				return;
			case ConsoleHold::Route::kHold:
				held.Hold(std::move(a_command), a_loads);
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
				MainThread::Post([command = std::move(a_command), a_loads]() mutable { Dispatch(std::move(command), a_loads, true); });
				return;
			}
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

	void Run(std::string a_command)
	{
		Dispatch(std::move(a_command), loadsEnded.load(std::memory_order_acquire), false);
	}

	void AfterLanding(std::function<void()> a_work)
	{
		if (!a_work) {
			return;
		}
		if (!MainThread::IsMain()) {
			if (MainRuns()) {
				// Handed over after the commands this thread asked for before it (MainThread::Post keeps the order), so they
				// are queued on the main thread first.
				MainThread::Post([work = std::move(a_work)]() mutable { AfterLanding(std::move(work)); });
			} else {
				a_work();  // its commands went to the engine at once too (ConsoleHold::RouteFor): no walk of ours to wait on
			}
			return;
		}
		if (!installed) {
			// No walk of ours to see end: the next frame's work comes after this frame's walk.
			if (MainRuns()) {
				MainThread::Post(std::move(a_work));
			} else {
				a_work();
			}
			return;
		}
		afters.Add(std::move(a_work), walkDepth > 0, loadsEnded.load(std::memory_order_acquire));
	}

	void OnLoadEnded()
	{
		loadsEnded.fetch_add(1, std::memory_order_acq_rel);
	}

	std::string Describe()
	{
		return std::format("consoleGuard={} consoleHeld={} consoleHeldWalks={} consoleHeldMost={} consoleDropped={} consoleLoops={} consolePosted={}",
			installed ? "on" : "off", heldCount.load(std::memory_order_relaxed), heldWalks.load(std::memory_order_relaxed),
			heldMost.load(std::memory_order_relaxed), droppedCount.load(std::memory_order_relaxed), loopWarnings.load(std::memory_order_relaxed),
			postedCount.load(std::memory_order_relaxed));
	}
}
