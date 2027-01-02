#pragma once

#include "Protocol.h"
#include "game/RadiantRules.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// A settlement won by a friend's Minutemen job is every connected player's, each in their own save.
//
// A job is shared by its run (RadiantRules.h). A game that holds the run wins the settlement by its own quest. One that couldn't
// take the run (a job of its own is offered, a target isn't there) got nothing of it: it remembers which settlement the
// friend's run is for (Book) and hands it over itself when the run is won (HandOver; src/game/JobSettlements.cpp).
//
// - Once for each run, and never where the run is shared: the quest's own stage gives it there, and the caps with it.
// - A run that was won before this player came gives them nothing. When anybody joins, each run and its stages are told again
//   to everyone, so its winning stage comes to them too: what tells it apart is that the run's first start here had it done.
// - A save from before the win is loaded: what was won in the session is handed over again in it, where it isn't the player's.
//   Their quest may never do the run again there, so this goes for those it gave as well.
// - Nothing is ever taken away.
//
// Kept free of the game so it can be tested: tests/JobSettlementsTests.cpp.
namespace JobSettlements
{
	using Clock = std::chrono::steady_clock;
	using RadiantRules::Run;

	// The stage that wins a job, the same in all of them.
	inline constexpr std::uint16_t WON = 400;

	// A job (Fallout4.esm's) and an alias that holds the workbench of a settlement it wins; one that wins two has two rows.
	struct Won
	{
		std::uint32_t quest = 0;
		std::uint32_t alias = 0;
	};

	// Their aliases for the workbench the player walked into (EventWorkshop) win nothing and aren't here.
	inline constexpr std::array WINS{
		Won{ 0x11B36E, 9 },   // MinRecruit00
		Won{ 0x098136, 9 },   // MinRecruit01
		Won{ 0x099848, 1 },   // MinRecruit02
		Won{ 0x106F05, 9 },   // MinRecruit03
		Won{ 0x157CA5, 9 },   // MinRecruit04
		Won{ 0x15F03F, 9 },   // MinRecruit05: the settlement that asked
		Won{ 0x15F03F, 20 },  // ... and the hostile one
		Won{ 0x15F040, 20 },  // MinRecruit06
		Won{ 0x186642, 9 },   // MinRecruit07
		// MinRecruit08 (157577) has no alias for a settlement, so it wins none.
		Won{ 0x164167, 20 },  // MinRecruit09
	};

	[[nodiscard]] constexpr bool IsJob(std::uint32_t a_quest)
	{
		return std::ranges::any_of(WINS, [&](const Won& a_won) { return a_won.quest == a_quest; });
	}

	// The workbenches a run of the job wins, by its fills.
	[[nodiscard]] inline std::vector<std::uint32_t> SettlementsOf(std::uint32_t a_quest, std::span<const Protocol::RadiantFill> a_fills)
	{
		std::vector<std::uint32_t> out;
		for (const auto& won : WINS) {
			if (won.quest != a_quest) {
				continue;
			}
			for (const auto& fill : a_fills) {
				if (fill.alias == won.alias && fill.kind == 0 && Protocol::IsShareableRef(fill.form) && !std::ranges::contains(out, fill.form)) {
					out.push_back(fill.form);
				}
			}
		}
		return out;
	}

	// The friends' runs, and what each wins.
	class Book
	{
	public:
		static constexpr std::size_t MOST = 64;  // the one heard of first goes

		// A run's start came, or came again with newer fills. a_won: its winning stage is done in it already.
		void Heard(std::uint32_t a_quest, const Run& a_run, std::vector<std::uint32_t> a_settlements, bool a_won)
		{
			if (const auto it = Find(a_quest, a_run); it != entries.end()) {
				it->settlements = std::move(a_settlements);
				it->before = it->before && a_won;  // not won any more: its owner went back to an older save
				return;
			}
			if (entries.size() >= MOST) {
				entries.erase(entries.begin());
			}
			entries.push_back({ .quest = a_quest, .run = a_run, .settlements = std::move(a_settlements), .before = a_won });
		}

		// The run's winning stage came: the workbenches to hand over here.
		std::vector<std::uint32_t> Won(std::uint32_t a_quest, const Run& a_run, bool a_sharedHere)
		{
			const auto it = Find(a_quest, a_run);
			if (it == entries.end() || it->before || it->given) {
				return {};
			}
			it->given = true;
			return a_sharedHere ? std::vector<std::uint32_t>{} : it->settlements;
		}

		// The workbenches of every run won since we heard of it, each once: for a save just loaded.
		[[nodiscard]] std::vector<std::uint32_t> Given() const
		{
			std::vector<std::uint32_t> out;
			for (const auto& entry : entries) {
				for (const auto bench : entry.settlements) {
					if (entry.given && !std::ranges::contains(out, bench)) {
						out.push_back(bench);
					}
				}
			}
			return out;
		}

		// The run's owner's quest is over. One won is kept for a save from before the win (Given).
		void Over(std::uint32_t a_quest, const Run& a_run)
		{
			if (const auto it = Find(a_quest, a_run); it != entries.end() && !it->given) {
				entries.erase(it);
			}
		}

		void Clear() { entries.clear(); }

		[[nodiscard]] std::size_t Size() const { return entries.size(); }

	private:
		struct Entry
		{
			std::uint32_t              quest = 0;
			Run                        run;
			std::vector<std::uint32_t> settlements;
			bool                       before = false;  // won before we heard of it
			bool                       given = false;   // handed over here, or by the quest itself
		};

		std::vector<Entry>::iterator Find(std::uint32_t a_quest, const Run& a_run)
		{
			return std::ranges::find_if(entries, [&](const Entry& a_entry) { return a_entry.quest == a_quest && a_entry.run == a_run; });
		}

		std::vector<Entry> entries;  // as they were heard of
	};

	inline constexpr auto LOOK_EVERY = std::chrono::seconds(1);
	inline constexpr auto CALL_TAKES = std::chrono::seconds(10);    // by then a call has run, or never will
	inline constexpr auto UNREAD_FOR = std::chrono::minutes(5);     // a workbench that can't be read is dropped after this
	inline constexpr auto MAX_GAP = std::chrono::seconds(1);        // between two frames: longer is a hitch, in which no script ran
	inline constexpr int  MOST_CALLS = 3;

	// How a workbench stands in this game.
	enum class Seen : std::uint8_t
	{
		kUnread,  // it, or its script, isn't there to read
		kNotOurs,
		kOurs,
	};

	enum class Do : std::uint8_t
	{
		kWait,
		kCall,     // make it the player's; the call counts as made
		kDone,     // the player's: off the list
		kGaveUp,   // off the list, after MOST_CALLS
		kDropped,  // off the list, never read for UNREAD_FOR
	};

	// The settlements still to hand over. All times are of the game running: no script runs while it is stopped.
	class HandOver
	{
	public:
		void Add(std::uint32_t a_bench) { waiting.try_emplace(a_bench, Wait{ .read = played }); }

		// Each frame. a_stopped: the game stands still, or nothing may be handed over now.
		void Tick(Clock::time_point a_now, bool a_stopped)
		{
			const auto before = std::exchange(last, a_now);
			stopped = a_stopped;
			if (before && !stopped) {
				played += (std::min<Clock::duration>)(a_now - *before, MAX_GAP);
			}
		}

		// The workbenches to look at in this frame: all of them once in LOOK_EVERY, none while the game is stopped.
		std::vector<std::uint32_t> Due()
		{
			std::vector<std::uint32_t> out;
			if (stopped || waiting.empty() || played < nextLook) {
				return out;
			}
			nextLook = played + LOOK_EVERY;
			for (const auto& [bench, wait] : waiting) {
				out.push_back(bench);
			}
			return out;
		}

		Do Look(std::uint32_t a_bench, Seen a_seen)
		{
			const auto it = waiting.find(a_bench);
			if (it == waiting.end()) {
				return Do::kDone;
			}
			auto& wait = it->second;
			if (a_seen == Seen::kOurs) {
				waiting.erase(it);
				return Do::kDone;
			}
			if (a_seen == Seen::kUnread) {
				if (played - wait.read < UNREAD_FOR) {
					return Do::kWait;
				}
				waiting.erase(it);
				return Do::kDropped;
			}
			wait.read = played;
			if (wait.calls != 0 && played - wait.called < CALL_TAKES) {
				return Do::kWait;
			}
			if (wait.calls >= MOST_CALLS) {
				waiting.erase(it);
				return Do::kGaveUp;
			}
			++wait.calls;
			wait.called = played;
			return Do::kCall;
		}

		[[nodiscard]] int Calls(std::uint32_t a_bench) const
		{
			const auto it = waiting.find(a_bench);
			return it != waiting.end() ? it->second.calls : 0;
		}

		// A save was loaded: what was asked of the world before it is gone, so what is still to hand over is asked afresh.
		void Loaded()
		{
			played = {};
			nextLook = {};
			last.reset();
			for (auto& [bench, wait] : waiting) {
				wait = {};
			}
		}

		void Clear() { waiting.clear(); }

		[[nodiscard]] std::size_t Size() const { return waiting.size(); }

	private:
		struct Wait
		{
			int             calls = 0;
			Clock::duration called{};  // when the last call was made
			Clock::duration read{};    // when it was last read, or put on the list
		};

		std::map<std::uint32_t, Wait>    waiting;
		Clock::duration                  played{};
		Clock::duration                  nextLook{};
		std::optional<Clock::time_point> last;
		bool                             stopped = true;
	};
}
