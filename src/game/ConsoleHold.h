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
// - A console `save` runs inside that walk (the SaveGame command's handler +5EFCE0 calls SaveGame +BF9330 at +5EFDBB), so
//   F4SE's save messages, and everything we do in them, run inside it; so does a console `load` (below), and any event
//   sink an engine command we queued raises (a kill, an equip, a stage).
// So a command queued inside the walk either grows the full array (the usual case: a lone `save` or `load` fills it),
// freeing the buffer the running Script lives in, or lands past the end the walk read and is destroyed unrun.
// ConsoleQueue's hook on the +C34794 call marks the walk; a command asked for inside it is held here and handed to the
// engine once the walk returns (the queue empty then), to run in the next frame's walk: the latency every queued command
// already has, one frame more. One asked for off the main thread is handed to the main thread (MainThread::Post), as the
// array is the main thread's.
// A console `load` runs inside the walk too: its handler (2205414, +5EFDF0) calls the save-load manager at +5EFED0
// (2228039, +BF98D0), which starts the load on a thread of its own (+C023A0 calls the load, 2228040 +BF9980) and keeps the
// main thread pumping window messages (2228916, +C33950) until it ends. Our frame message runs in that pump, so the work
// F4SE's pre-load message hands the main thread (the session's end: stopquest, removeallitems, the faction commands, a
// stand-in's evp) runs inside the walk and is held. Those name the world the load replaces: run after the walk they would
// land in the save just loaded. So every command carries the count of loads ended when it was asked for (ConsoleQueue
// counts F4SE's post-load and new-game messages), and the walk's end drops the held ones asked for before a load that
// ended since (counted); what the after-load work asks for runs as usual. Before, all of them were lost unrun or crashed.
// Kept free of the game so it can be tested; ConsoleQueue.cpp puts it to the engine.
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

	// The first LOGGED_WALKS walks that hold any command log them (at INFO), and the STREAK-th walk in a row to hold some is
	// warned of: a command whose own effect asks for another (an event sink answering it) would run once a frame for ever,
	// where before the walk dropped it.
	inline constexpr std::uint64_t LOGGED_WALKS = 5;
	inline constexpr std::uint32_t STREAK = 10;

	// The commands held in one walk, in the order they were asked for; and what was held over the session, for net status.
	// The main thread's alone (only it holds and takes).
	class Held
	{
	public:
		// a_loads: how many loads had ended when the command was asked for.
		void Hold(std::string a_command, std::uint64_t a_loads)
		{
			lines_.push_back({ a_loads, std::move(a_command) });
			++held_;
			most_ = (std::max)(most_, lines_.size());
		}

		// After every walk, with how many loads have ended now: the held commands asked for since the last of them, oldest
		// first; the older ones are dropped (LastDropped). None are held after. The streak counts the walks in a row that
		// handed some back (a walk that handed none back ends it).
		[[nodiscard]] std::vector<std::string> Take(std::uint64_t a_loads)
		{
			std::vector<std::string> out;
			lastDropped_ = 0;
			for (auto& line : lines_) {
				if (line.loads < a_loads) {
					++lastDropped_;
				} else {
					out.push_back(std::move(line.text));
				}
			}
			lines_.clear();
			dropped_ += lastDropped_;
			if (out.empty()) {
				streak_ = 0;
			} else {
				++walks_;
				++streak_;
			}
			return out;
		}

		[[nodiscard]] std::size_t Waiting() const { return lines_.size(); }

		// Commands held so far, the walks that handed any back, the most one walk held, those dropped at a load (all, and
		// in the last Take), and the walks in a row that handed some back (up to the last Take).
		[[nodiscard]] std::uint64_t Total() const { return held_; }
		[[nodiscard]] std::uint64_t Walks() const { return walks_; }
		[[nodiscard]] std::size_t   Most() const { return most_; }
		[[nodiscard]] std::uint64_t Dropped() const { return dropped_; }
		[[nodiscard]] std::size_t   LastDropped() const { return lastDropped_; }
		[[nodiscard]] std::uint32_t Streak() const { return streak_; }

		// Whether the last Take's commands are among the first LOGGED_WALKS walks' (logged), and whether its walk was the
		// STREAK-th in a row to hand some back (warned of).
		[[nodiscard]] bool Logged() const { return streak_ > 0 && walks_ <= LOGGED_WALKS; }
		[[nodiscard]] bool Looping() const { return streak_ == STREAK; }

	private:
		struct Line
		{
			std::uint64_t loads = 0;
			std::string   text;
		};

		std::vector<Line> lines_;
		std::uint64_t     held_ = 0;
		std::uint64_t     walks_ = 0;
		std::size_t       most_ = 0;
		std::uint64_t     dropped_ = 0;
		std::size_t       lastDropped_ = 0;
		std::uint32_t     streak_ = 0;
	};

	// Work to do once the commands the main thread asked for before it have run (ConsoleQueue::AfterLanding): a command
	// queued outside the walk runs in this frame's walk, so its work is due when that walk ends; one asked for inside the
	// walk is held and runs in the next walk, so its work waits one walk more. Work asked for before a load that ended since
	// is dropped, as the held commands are (Held::Take): it names the world the load replaced. The main thread's alone.
	template <class Work>
	class Afters
	{
	public:
		// a_inWalk: asked for inside the walk. a_loads: how many loads had ended then.
		void Add(Work a_work, bool a_inWalk, std::uint64_t a_loads)
		{
			items_.push_back({ a_inWalk ? 2u : 1u, a_loads, std::move(a_work) });
		}

		// At the end of every outermost walk, with how many loads have ended now: the work due, oldest first (the rest wait
		// for the next walk).
		[[nodiscard]] std::vector<Work> Take(std::uint64_t a_loads)
		{
			std::vector<Work>  due;
			std::vector<Entry> left;
			for (auto& item : items_) {
				if (item.loads < a_loads) {
					++dropped_;
				} else if (--item.walks == 0) {
					due.push_back(std::move(item.work));
				} else {
					left.push_back(std::move(item));
				}
			}
			items_ = std::move(left);
			return due;
		}

		[[nodiscard]] std::size_t   Waiting() const { return items_.size(); }
		[[nodiscard]] std::uint64_t Dropped() const { return dropped_; }

	private:
		struct Entry
		{
			std::uint32_t walks = 1;  // walk ends still to come before it is due
			std::uint64_t loads = 0;
			Work          work;
		};

		std::vector<Entry> items_;
		std::uint64_t      dropped_ = 0;
	};
}
