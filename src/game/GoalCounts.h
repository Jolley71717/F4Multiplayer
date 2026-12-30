#pragma once

#include "Protocol.h"
#include "game/ResourceMirror.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>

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
// - A goal whose target is worked out in play (the Minutemen's food, water and power jobs) can't be held against the host's
//   figures, and its percent can't be worked out from count and target either: its script starts it at 0 with the count
//   already near the target. There the host's game tells the very percent it shows (JobWord), and friends read that.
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
		case ResourceMirror::kArtillery:
			break;  // no figure of the workshop bar's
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

	// The kinds a job with a target of its own may ask for, as the host's game tells them (Protocol::BenchFigures).
	[[nodiscard]] constexpr bool IsJobKind(Kind a_kind)
	{
		return a_kind == ResourceMirror::kFood || a_kind == ResourceMirror::kWater || a_kind == ResourceMirror::kPower;
	}

	// Whether a goal's target is the plugin's, the same in every game. a_asInPlugin: it has the plugin's value now, which a job's
	// target can have by chance. a_radiant: the quest is a radiant (RadiantSync::IsRadiant).
	[[nodiscard]] constexpr bool FixedTarget(bool a_asInPlugin, bool a_radiant, Kind a_kind)
	{
		return a_asInPlugin && !(a_radiant && IsJobKind(a_kind));
	}

	// A job's percent as the wire has it: whole, 100 only at 100, plus 1 (0 says there is no job).
	[[nodiscard]] inline std::uint8_t JobWord(float a_percent)
	{
		return std::isfinite(a_percent) ? static_cast<std::uint8_t>(std::clamp(std::floor(a_percent), 0.0f, FULL) + 1.0f) : std::uint8_t{ 0 };
	}

	// The host's jobs open at one settlement, as its game tells them (JobWord).
	struct Jobs
	{
		std::uint8_t food = 0;
		std::uint8_t water = 0;
		std::uint8_t power = 0;

		void Set(Kind a_kind, std::uint8_t a_word)
		{
			if (a_kind == ResourceMirror::kFood) {
				food = a_word;
			} else if (a_kind == ResourceMirror::kWater) {
				water = a_word;
			} else if (a_kind == ResourceMirror::kPower) {
				power = a_word;
			}
		}

		void PutOn(Protocol::BenchFigures& a_figures) const
		{
			a_figures.foodJob = food;
			a_figures.waterJob = water;
			a_figures.powerJob = power;
		}
	};

	// The percent the host's game shows of its job of that kind there; none: it told no such job.
	[[nodiscard]] inline std::optional<float> JobPercent(const std::optional<Protocol::BenchFigures>& a_host, Kind a_kind)
	{
		const std::uint8_t word = !a_host ? 0 : a_kind == ResourceMirror::kFood ? a_host->foodJob : a_kind == ResourceMirror::kWater ? a_host->waterJob : a_kind == ResourceMirror::kPower ? a_host->powerJob : 0;
		return word > 0 ? std::optional{ static_cast<float>(word - 1) } : std::nullopt;
	}

	// Which of the goals that share one percent global the global shows (the food and the water job are two goals of one
	// quest, with the same globals; the script starts one): the highest, the first of equals. a_told: the host tells a job of
	// its kind there.
	[[nodiscard]] constexpr int Rank(bool a_started, bool a_told) { return !a_started ? 0 : a_told ? 2 : 1; }

	// How many running quests a look reads for goals for the first time. Only one with its scripts bound counts, as it is read once
	// and kept: a quest without a script comes up again at every look, and the game runs about a hundred of them, so counting those
	// left the ones after them (the settlement jobs) unread for good.
	class NewQuests
	{
	public:
		constexpr explicit NewQuests(std::size_t a_most) : left(a_most) {}

		[[nodiscard]] constexpr bool Room() const { return left > 0; }

		constexpr void Read(bool a_bound)
		{
			if (a_bound && left > 0) {
				--left;
			}
		}

	private:
		std::size_t left;
	};

	// A goal without a done stage of its own is left alone: a script's struct reads 0 for a stage its author left out (none of
	// the game's goals has stage 0), and stage 0 being done would read as the goal met.
	[[nodiscard]] constexpr bool HasDoneStage(std::int32_t a_doneStage) { return a_doneStage > 0 && a_doneStage <= 0xFFFF; }

	// How a goal's script counts it: the global it keeps its own count in, and where the count starts and ends.
	struct Script
	{
		std::uint32_t counter = 0;  // the count global's form ID
		float         start = 0.0f;
		float         target = 0.0f;
	};

	// The percent the script sets at that count of its own (UpdateWorkshopObjectivesSpecific): not rounded, at most 100, and
	// none where start and target leave nothing to count.
	[[nodiscard]] inline std::optional<float> ScriptPercent(const Script& a_script, float a_count)
	{
		const auto span = a_script.target - a_script.start;
		return span > 0.0f ? std::optional{ (std::min)((a_count - a_script.start) / span * FULL, FULL) } : std::nullopt;
	}

	// The percent globals on loan, by form ID. One lock over everything, the globals' reads and writes with it: a load's own
	// thread may put them back beside a frame still at work (main.cpp's RunBeforeSaveOrLoad), and that must fall wholly before
	// or wholly after a look.
	//
	// a_read(global) -> std::optional<float> and a_write(global, value) are the engine's. They are called under the lock and
	// must not come back here.
	class Book
	{
	public:
		struct Step
		{
			std::optional<float> wrote;        // the percent written now, if any
			float                had = 0.0f;   // what was there before
			bool                 say = false;  // higher than what the player last saw: show the goal again
		};

		// One look. a_want: the session's percent, or none (the game's own goes back). a_done: the goal's done stage is done.
		// Nothing happens if a_read gives none.
		template <class Read, class Write>
		Step Look(std::uint32_t a_global, const Script& a_script, std::optional<float> a_want, bool a_done, Read&& a_read, Write&& a_write)
		{
			const std::scoped_lock     l{ lock };
			const std::optional<float> current = a_read(a_global);
			const std::optional<float> count = a_read(a_script.counter);
			if (!current || !count) {
				return {};
			}
			const auto [it, added] = entries.try_emplace(a_global);
			auto& entry = it->second;
			entry.script = a_script;
			if (added || *current != entry.left) {
				// The game counted again (or this is the first look): what is there is its own, and what the player saw last.
				entry.lent = false;
				entry.own = entry.left = entry.said = *current;
				entry.count = *count;
			} else {
				Recount(entry, *count);
			}
			Step step;
			step.had = *current;
			const auto write = [&](float a_value) {
				entry.left = a_value;
				a_write(a_global, a_value);
				step.wrote = a_value;
			};
			if (a_done) {
				entry.lent = false;  // for good: no save and no session's end takes it back
				entry.own = entry.said = FULL;
				if (*current < FULL) {
					write(FULL);
				}
			} else if (!a_want) {
				if (std::exchange(entry.lent, false) && entry.own != *current) {
					entry.said = entry.own;
					write(entry.own);
				}
			} else if (*a_want != *current) {
				entry.lent = true;
				step.say = *a_want > entry.said;
				entry.said = *a_want;
				write(*a_want);
			}
			return step;
		}

		// Before a save, or as the session ends: every percent on loan has the game's own back. A percent the game has set
		// since stays. How many went back.
		template <class Read, class Write>
		std::size_t PutBack(Read&& a_read, Write&& a_write)
		{
			const std::scoped_lock l{ lock };
			std::size_t            back = 0;
			for (auto& [global, entry] : entries) {
				if (!entry.lent) {
					continue;
				}
				if (const std::optional<float> now = a_read(global); now && *now == entry.left) {
					if (const std::optional<float> count = a_read(entry.script.counter)) {
						Recount(entry, *count);
					}
					a_write(global, entry.own);
					entry.left = entry.own;  // what the player last saw stays: the next look puts it on again without a word
					++back;
				}
				entry.lent = false;
			}
			return back;
		}

		void Clear()
		{
			const std::scoped_lock l{ lock };
			entries.clear();
		}

		[[nodiscard]] std::size_t Lent() const
		{
			const std::scoped_lock l{ lock };
			return static_cast<std::size_t>(std::ranges::count_if(entries, [](const auto& a_entry) { return a_entry.second.lent; }));
		}

		// The game's own percent of a goal, as a save now would hold it; none if it isn't on loan. For the dev command.
		[[nodiscard]] std::optional<float> Own(std::uint32_t a_global) const
		{
			const std::scoped_lock l{ lock };
			const auto             it = entries.find(a_global);
			return it != entries.end() && it->second.lent ? std::optional{ it->second.own } : std::nullopt;
		}

	private:
		struct Entry
		{
			Script script;
			float  own = 0.0f;    // the game's own percent
			float  count = 0.0f;  // the script's own count when own was last right
			float  left = 0.0f;   // what the last look left there
			float  said = 0.0f;   // the percent the player last saw
			bool   lent = false;
		};

		// The script's own count moved and yet the percent reads what we lent: the script set the very same (its own beds came up
		// to the session's count, the usual way). Its own percent is then that of its count. One already taken from the global
		// itself stays if it fits the count: the script sets the percent a moment before the count, and from a rating that may
		// hold a half (a crop's food) where the count is whole.
		static void Recount(Entry& a_entry, float a_count)
		{
			if (std::exchange(a_entry.count, a_count) == a_count || !a_entry.lent) {
				return;
			}
			const auto least = ScriptPercent(a_entry.script, a_count);
			const auto next = ScriptPercent(a_entry.script, a_count + 1.0f);
			if (least && next && (a_entry.own < *least || a_entry.own >= *next)) {
				a_entry.own = *least;
			}
		}

		mutable std::mutex                       lock;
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
