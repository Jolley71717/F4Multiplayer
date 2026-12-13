#include "game/SlowLoad.h"

#include "game/SlowLoadRules.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <string>

namespace SlowLoad
{
	namespace
	{
		using Clock = SlowLoadRules::Clock;
		using SlowLoadRules::Role;

		// A leaf lock: nothing is called out of it but the game's frame count (fast loading's lock may be held around it).
		std::mutex            lock;
		SlowLoadRules::Screen screen;
		// Set by the main thread each frame of game work; read as a screen opens (the UI's thread).
		std::atomic<Role> role{ Role::kNone };
		// The frame's quick test: a slow screen closed and its follow-up is awaited.
		std::atomic<bool> awaiting{ false };

		// Frames the game has drawn: the count the frame watch reads too (main.cpp, RunFrameWatch). It goes on under a
		// loading screen (the frame watch counted 1.3 million in one stuck 735 s: FastLoadCap.h).
		std::uint32_t Drawn()
		{
			const auto state = RE::BSGraphics::State::GetSingleton();
			return state ? state->frameCount : 0u;
		}

		SlowLoadRules::Back BackOf(FastLoadCap::Change a_why)
		{
			switch (a_why) {
			case FastLoadCap::Change::kOnLimit:
				return SlowLoadRules::Back::kLimit;
			case FastLoadCap::Change::kOnStalled:
				return SlowLoadRules::Back::kStalled;
			default:
				return SlowLoadRules::Back::kClosed;
			}
		}
	}

	void Opened(bool a_fastLoading)
	{
		const auto       drawn = Drawn();
		std::scoped_lock l{ lock };
		screen.Opened(Clock::now(), drawn, a_fastLoading, role.load());
		awaiting = false;
	}

	void Closed()
	{
		const auto                           drawn = Drawn();
		std::optional<SlowLoadRules::Report> report;
		{
			std::scoped_lock l{ lock };
			report = screen.Closed(Clock::now(), drawn);
			awaiting = screen.AwaitingFrame();
		}
		if (report) {
			REX::INFO("{}", SlowLoadRules::Line(*report));
		}
	}

	void VsyncOff(bool a_ours)
	{
		const auto       drawn = Drawn();
		std::scoped_lock l{ lock };
		screen.VsyncOff(Clock::now(), drawn, a_ours);
	}

	void VsyncBack(FastLoadCap::Change a_why)
	{
		const auto       drawn = Drawn();
		std::scoped_lock l{ lock };
		screen.VsyncBack(Clock::now(), drawn, BackOf(a_why));
	}

	void SaveWritten(std::string_view a_label, long long a_ms)
	{
		std::scoped_lock l{ lock };
		screen.SaveWritten(std::string{ a_label }, a_ms);
	}

	void NoteRole(bool a_hosting, bool a_joined)
	{
		role.store(a_hosting ? Role::kHosting : a_joined ? Role::kJoined : Role::kNone, std::memory_order_relaxed);
	}

	void FrameWorked(Clock::time_point a_began)
	{
		if (!awaiting.load(std::memory_order_relaxed)) {
			return;
		}
		std::optional<std::string> line;
		{
			std::scoped_lock l{ lock };
			line = screen.FrameWorked(a_began, Clock::now());
			awaiting = screen.AwaitingFrame();
		}
		if (line) {
			REX::INFO("{}", *line);
		}
	}
}
