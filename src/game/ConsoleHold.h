#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A console command queued while the engine runs its console queue crashed the game (the rig, a console `load` in the
// middle of an encounter: OutputInfoStream::Seek on freed memory) or was silently lost. Read from disk in 1.11.240:
// - Console_ExecuteCommand (Address Library ID 2248537, +1036250) runs nothing: it splits the line and appends one
//   0x100-byte entry (two Script objects, at +0x00 and +0x80) per command to a global BSTArray (data at +3312828, its
//   capacity at +3312830, its size at +3312838) through BSTArrayBase::AddUninitialized (2267911, +1659940), which grows a
//   full array to exactly size + 1: the capacity is never more than the most commands ever queued at once.
// - Console_RunQueuedCommands (2248538, +1036880) reads the array's start and end once, then runs each entry in place
//   (Script_CompileAndRun, 2204287, +5B2690, on the entry itself). After the walk it destroys as many entries as the
//   size says now and sets the size to 0.
// - Main::OnIdle (2228917, +C339D0) calls it once a frame, at +C34794 (its +0xDC4), its only caller.
// - A console `save` or `load` runs inside that walk (the SaveGame command's handler +5EFCE0 calls SaveGame +BF9330 at
//   +5EFDBB), so F4SE's save and load messages, and everything we do in them, run inside it; so does any event sink an
//   engine command we queued raises (a kill, an equip, a stage).
// So a command queued inside the walk either grows the full array (the usual case: a lone `save` or `load` fills it),
// freeing the buffer the running Script lives in, or lands past the end the walk read and is destroyed unrun.
// ConsoleQueue's hook on the +C34794 call marks the walk; a command asked for inside it is held here and handed to the
// engine once the walk returns (the queue empty then), to run in the next frame's walk: the latency every queued command
// already has, one frame more. One asked for off the main thread is handed to the main thread (MainThread::Post), as the
// array is the main thread's. Kept free of the game so it can be tested; ConsoleQueue.cpp puts it to the engine.
namespace ConsoleHold
{
	// Main::OnIdle's call of Console_RunQueuedCommands (E8 rel32), from the function's start.
	inline constexpr std::size_t WALK_CALL = 0xDC4;

	enum class Route
	{
		kNow,   // to the engine's queue at once (the main thread, outside the walk)
		kHold,  // held until the walk returns (the main thread, inside it)
		kPost,  // handed to the main thread (any other thread)
	};

	// Where a command goes. a_mainRuns: work handed to the main thread will run there (its window is hooked or will be);
	// where it never will (the hook failed: multiplayer is off this run) a command from another thread goes to the engine at
	// once, as it always did, rather than wait for ever.
	constexpr Route RouteFor(bool a_onMain, bool a_inWalk, bool a_mainRuns)
	{
		if (!a_onMain) {
			return a_mainRuns ? Route::kPost : Route::kNow;
		}
		return a_inWalk ? Route::kHold : Route::kNow;
	}

	constexpr std::string_view Name(Route a_route)
	{
		switch (a_route) {
		case Route::kNow:
			return "now";
		case Route::kHold:
			return "held";
		case Route::kPost:
			return "posted";
		}
		return "?";
	}

	// The commands held in one walk, in the order they were asked for; and what was held over the session, for net status.
	// The main thread's alone (only it holds and takes).
	class Held
	{
	public:
		void Hold(std::string a_command)
		{
			lines_.push_back(std::move(a_command));
			++held_;
			most_ = (std::max)(most_, lines_.size());
		}

		// The held commands, oldest first; none are held after.
		[[nodiscard]] std::vector<std::string> Take()
		{
			std::vector<std::string> out;
			out.swap(lines_);
			if (!out.empty()) {
				++walks_;
			}
			return out;
		}

		[[nodiscard]] std::size_t Waiting() const { return lines_.size(); }

		// Commands held so far, the walks that held any, and the most one walk held.
		[[nodiscard]] std::uint64_t Total() const { return held_; }
		[[nodiscard]] std::uint64_t Walks() const { return walks_; }
		[[nodiscard]] std::size_t   Most() const { return most_; }

	private:
		std::vector<std::string> lines_;
		std::uint64_t            held_ = 0;
		std::uint64_t            walks_ = 0;
		std::size_t              most_ = 0;
	};
}
