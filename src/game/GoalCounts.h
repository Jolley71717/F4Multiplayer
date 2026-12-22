#pragma once

#include "Protocol.h"
#include "game/ResourceMirror.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_map>

// How far along a settlement goal is ("Build sheltered beds for Sanctuary settlers (60%)"), the same for every player of a
// session. The game-free half (SettlementGoals.cpp runs it; docs/DESIGN.md "A settlement's quest objectives").
//
// Each game counts such a goal on its own workbench (WorkshopParentScript.UpdateWorkshopObjectivesSpecific, on each
// workshop event there): when its own rating differs from the goal's count global, it moves the count there and sets the
// percent global, the one the objective's text shows and the next talk's conditions read (Sturges: at least 100). So:
//
// - Only the percent is ever written here, never the count. The count stays the game's own, so the script finds no
//   difference of our making: it neither shows the goal again nor takes a completion back because of us. When its own
//   rating does change, it sets its own percent, and the next look puts the session's there again (Book).
// - The count the session goes by (Count): at a settlement the host's game tells the figures of (WorkshopNumbers.h), the
//   host's. Elsewhere each game's own with friends' pieces: the script reads their food, water, defense and power on our
//   workbench (ResourceMirror.h) but not their beds, which are put on none. No friend's piece there: the game's own count,
//   untouched.
// - A goal whose done stage is done reads 100 in every game, whoever's count met it.
// - The percent is on loan: the game's own goes back before a save, when the session ends, and when there is nothing to go
//   by any more. A finished goal keeps its 100, as it keeps its stage and its completed objective.
namespace GoalCounts
{
	using Clock = std::chrono::steady_clock;
	using ResourceMirror::Kind;

	inline constexpr float FULL = 100.0f;

	// WorkshopParentScript's rating indices (WorkshopRatingFood and the rest) as our kinds; none for a rating that is no
	// count of pieces (Nuka-World's outposts, 20, the happiness target).
	[[nodiscard]] constexpr std::optional<Kind> KindOf(std::int32_t a_rating)
	{
		switch (a_rating) {
		case 0:
			return ResourceMirror::kFood;
		case 3:
			return ResourceMirror::kSafety;
		case 4:
			return ResourceMirror::kWater;
		case 5:
			return ResourceMirror::kPower;
		case 6:
			return ResourceMirror::kBeds;
		default:
			return std::nullopt;
		}
	}

	[[nodiscard]] constexpr float FigureOf(const Protocol::BenchFigures& a_figures, Kind a_kind)
	{
		switch (a_kind) {
		case ResourceMirror::kFood:
			return a_figures.food;
		case ResourceMirror::kWater:
			return a_figures.water;
		case ResourceMirror::kSafety:
			return a_figures.defense;
		case ResourceMirror::kBeds:
			return a_figures.beds;
		case ResourceMirror::kPower:
			return a_figures.power;
		case ResourceMirror::kPowerNeeded:
			return a_figures.powerUsed;
		}
		return 0.0f;
	}

	// The count the session goes by for a goal of that kind at one settlement, or none: the game's own, left alone.
	// a_host: the host's figures there, if it is the host's. a_fixedTarget: the goal's target is the plugin's; one worked
	// out in play from this game's own settlement (the Minutemen's food, water and power jobs) can't be held against the
	// host's figures. a_own: this game's rating without friends' pieces. a_friends: what friends' pieces count for there.
	[[nodiscard]] inline std::optional<float> Count(Kind a_kind, const std::optional<Protocol::BenchFigures>& a_host, bool a_fixedTarget, std::optional<float> a_own,
		const ResourceMirror::Values& a_friends)
	{
		if (a_host) {
			return a_fixedTarget ? std::optional{ FigureOf(*a_host, a_kind) } : std::nullopt;
		}
		if (!a_own || a_friends[a_kind] < ResourceMirror::EPSILON) {
			return std::nullopt;
		}
		return std::floor(*a_own + a_friends[a_kind] + ResourceMirror::EPSILON);
	}

	// The script's own percent of that count, a whole number, 100 only once the target is reached.
	[[nodiscard]] inline float Percent(float a_count, float a_start, float a_target)
	{
		if (a_count >= a_target) {
			return FULL;
		}
		const auto span = a_target - a_start;
		return span > 0.0f ? std::clamp(std::floor((a_count - a_start) * FULL / span), 0.0f, FULL - 1.0f) : 0.0f;
	}

	// The percent globals on loan, by form ID. Written on the main thread, but for PutBack before a save.
	class Book
	{
	public:
		struct Step
		{
			std::optional<float> write;        // the percent to write now, if any
			bool                 say = false;  // higher than what the player last saw: show the goal again
		};

		// One look. a_current: the global now. a_want: the session's percent, or none (the game's own goes back). a_done: the
		// goal's done stage is done.
		Step Look(std::uint32_t a_global, float a_current, std::optional<float> a_want, bool a_done)
		{
			const auto [it, added] = entries.try_emplace(a_global);
			auto& entry = it->second;
			if (added || a_current != entry.left) {
				// The game counted again (or this is the first look): what is there is its own, and what the player saw last.
				entry.lent = false;
				entry.own = entry.left = entry.said = a_current;
			}
			if (a_done) {
				entry.lent = false;  // for good: no save and no session's end takes it back
				if (a_current >= FULL) {
					return {};
				}
				entry.own = entry.left = entry.said = FULL;
				return { FULL, false };
			}
			if (!a_want) {
				if (!entry.lent) {
					return {};
				}
				entry.lent = false;
				entry.left = entry.said = entry.own;
				return { entry.own, false };
			}
			if (*a_want == a_current) {
				return {};
			}
			entry.lent = true;
			entry.left = *a_want;
			const bool say = *a_want > entry.said;
			entry.said = *a_want;
			return { *a_want, say };
		}

		// Before a save, or as the session ends: every percent on loan has the game's own back. a_read(global) and
		// a_write(global, value) are the engine's. A percent the game has set since stays. How many went back.
		template <class Read, class Write>
		std::size_t PutBack(Read&& a_read, Write&& a_write)
		{
			std::size_t back = 0;
			for (auto& [global, entry] : entries) {
				if (!entry.lent) {
					continue;
				}
				entry.lent = false;
				if (const std::optional<float> now = a_read(global); now && *now == entry.left) {
					a_write(global, entry.own);
					entry.left = entry.own;  // what the player last saw stays: the next look puts it on again without a word
					++back;
				}
			}
			return back;
		}

		void Clear() { entries.clear(); }

		[[nodiscard]] std::size_t Lent() const
		{
			return static_cast<std::size_t>(std::ranges::count_if(entries, [](const auto& a_entry) { return a_entry.second.lent; }));
		}

	private:
		struct Entry
		{
			float own = 0.0f;   // the game's own percent
			float left = 0.0f;  // what the last look left there
			float said = 0.0f;  // the percent the player last saw
			bool  lent = false;
		};
		std::unordered_map<std::uint32_t, Entry> entries;
	};

	// A goal the session's count has met with no game's own script setting its done stage: no one player has enough pieces of
	// their own, or the host's quest isn't at this goal. After GRACE (the host's own count, and its stage, come first) the
	// quest is asked to set it, as its script would; again after RETRY while it isn't done, TRIES times in all.
	inline constexpr auto     GRACE = std::chrono::seconds(10);
	inline constexpr auto     RETRY = std::chrono::seconds(30);
	inline constexpr unsigned TRIES = 3;

	class Reached
	{
	public:
		// a_key: the goal (its percent global). a_met: the session's count is at the target, the start stage done, the done
		// stage not. Whether to ask now.
		bool Ask(std::uint32_t a_key, bool a_met, Clock::time_point a_now)
		{
			if (!a_met) {
				waits.erase(a_key);
				return false;
			}
			const auto [it, added] = waits.try_emplace(a_key, Wait{ a_now + GRACE, 0 });
			if (added || a_now < it->second.next || it->second.tries >= TRIES) {
				return false;
			}
			++it->second.tries;
			it->second.next = a_now + RETRY;
			return true;
		}

		void Clear() { waits.clear(); }

	private:
		struct Wait
		{
			Clock::time_point next;
			unsigned          tries = 0;
		};
		std::unordered_map<std::uint32_t, Wait> waits;
	};
}
