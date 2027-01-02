#pragma once

#include "Name.h"
#include "NpcNames.h"
#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A raid's goals and its end, for the friends of the one who raids (docs/DESIGN.md, "A raid's goals and its end").
//
// The raid is the raider's alone: a friend's game never gets its quest. So the raider's game tells which goals its quest shows, and
// how the raid ended, and the others say so in a notice each. Nothing of it is kept in a save.
//
// Kept free of the game so it can be tested: tests/RaidNewsTests.cpp.
namespace RaidNews
{
	using Clock = std::chrono::steady_clock;
	using End = Protocol::RaidEnd;

	// The stages that say how a raid ended, the same in all four kinds of it.
	inline constexpr std::uint16_t WON = 100;            // the settlement is an outpost or a vassal
	inline constexpr std::uint16_t THROWN_OUT = 850;     // the raiders want no more of the player
	inline constexpr std::uint16_t SPOKESMAN_LOST = 860;  // the one to talk to is dead (two of the kinds have it)

	struct Stages
	{
		bool won = false;
		bool failed = false;

		bool operator==(const Stages&) const = default;
	};

	// Won first: a raider may be thrown out long after the settlement was taken, while the raid's quest still waits for its flag.
	[[nodiscard]] constexpr End EndOf(Stages a_stages) { return a_stages.won ? End::kWon : a_stages.failed ? End::kFailed : End::kCalledOff; }

	// An end as the log says it, and as our player is told it (TextEnglish.h).
	[[nodiscard]] constexpr std::string_view Name(End a_end)
	{
		switch (a_end) {
		case End::kWon:
			return "won";
		case End::kFailed:
			return "failed";
		case End::kCalledOff:
			return "called off";
		case End::kForgotten:
			return "not in this world any more";
		case End::kUnderway:
			break;
		}
		return "underway";
	}

	[[nodiscard]] constexpr std::string_view KeyOf(End a_end) { return a_end == End::kWon ? "raid.won" : a_end == End::kFailed ? "raid.failed" : "raid.called_off"; }

	// A raid of our player's as its quest stands now.
	struct Now
	{
		std::uint32_t                   bench = 0;
		std::uint32_t                   quest = 0;
		Stages                          stages;
		std::vector<Protocol::RaidGoal> goals;  // shown and not done
	};

	// The raider's side: what is new to tell.
	class Teller
	{
	public:
		// The raids underway now. a_last reads the stages of one that is over from its quest: they are marked just before it stops, maybe
		// since the last look. Those the last look saw count too.
		template <class Last>
		[[nodiscard]] std::vector<Protocol::RaidGoals> Look(std::vector<Now> a_now, Last&& a_last)
		{
			std::vector<Protocol::RaidGoals> out;
			for (auto it = told.begin(); it != told.end();) {
				const auto& [bench, was] = *it;
				if (std::ranges::any_of(a_now, [&](const Now& a_raid) { return a_raid.bench == bench && a_raid.quest == was.quest; })) {
					++it;
					continue;
				}
				auto end = End::kForgotten;  // the save loaded since has no such raid: that is no end of it
				if (!loaded) {
					Stages stages = a_last(was.quest);
					stages.won |= was.stages.won;
					stages.failed |= was.stages.failed;
					end = EndOf(stages);
				}
				out.push_back({ .bench = bench, .quest = was.quest, .end = end });
				it = told.erase(it);
			}
			for (auto& raid : a_now) {
				std::ranges::sort(raid.goals, {}, &Protocol::RaidGoal::index);
				const auto [first, last] = std::ranges::unique(raid.goals, {}, &Protocol::RaidGoal::index);
				raid.goals.erase(first, last);
				if (raid.goals.size() > Protocol::MAX_RAID_GOALS) {
					raid.goals.resize(Protocol::MAX_RAID_GOALS);
				}
				const auto it = told.find(raid.bench);
				if (loaded || it == told.end() || it->second.goals != raid.goals) {  // (after a load the server may have let go of it)
					out.push_back({ .bench = raid.bench, .quest = raid.quest, .goals = raid.goals });
				}
				const auto bench = raid.bench;
				told.insert_or_assign(bench, std::move(raid));
			}
			loaded = false;
			return out;
		}

		// Another save is loaded: a raid it doesn't have isn't over.
		void OnGameLoaded() { loaded = true; }

		// Another session, or none: its server knows nothing of ours.
		void Clear() { *this = {}; }

		[[nodiscard]] std::size_t Size() const { return told.size(); }

	private:
		std::map<std::uint32_t, Now> told;  // by workbench
		bool                         loaded = false;
	};

	// The raider's own text of a goal as our HUD may show it. It comes from another player's game, so nothing in it may be read as
	// markup, a key of the game's texts, a format or a line break, whatever the server let through.
	[[nodiscard]] inline std::string Clean(std::string_view a_text)
	{
		constexpr std::size_t MAX_SHOWN = 120;  // characters
		std::string           kept;
		kept.reserve(a_text.size());
		for (std::size_t at = 0; at < a_text.size(); ++at) {
			const char c = a_text[at];
			if (c == '$' || c == '%' || (c == '&' && a_text.find(';', at) != std::string_view::npos)) {
				continue;  // as in an NPC's name (NpcNames::Clean)
			}
			kept.push_back(c);
		}
		return Name::Sanitize(Name::Sanitize(kept, MAX_SHOWN), MAX_SHOWN);  // a cut may end in a space
	}

	// What to show of a goal: our own game's text of it, in our language, unless it has a part the game fills in from the running quest
	// ("<Alias=...>"), which isn't running here; else the raider's. "": nothing that can be shown.
	[[nodiscard]] inline std::string TextOf(std::string_view a_ours, std::string_view a_theirs)
	{
		if (!a_ours.empty() && a_ours.find('<') == std::string_view::npos) {
			return std::string{ a_ours };
		}
		return Clean(a_theirs);
	}

	// A notice for our player: a goal of somebody's raid, or how it ended.
	struct Notice
	{
		std::uint32_t      raider = 0;
		std::uint32_t      bench = 0;
		std::uint32_t      quest = 0;  // 0: our game lacks its plugin
		End                end = End::kUnderway;
		Protocol::RaidGoal goal;  // while underway
	};

	// The friends' side: what our player is to be told, and when.
	class Listener
	{
	public:
		static constexpr std::size_t AT_ONCE = 3;                        // the most goals of a raid shown of one message: the last ones
		static constexpr auto        APART = std::chrono::seconds(3);  // between two notices of ours

		// a_away: our player's world isn't there to show anything in (a load, the main menu). Goals wait for it; an end doesn't.
		void Take(const Protocol::RaidGoals& a_news, bool a_away)
		{
			const Key key{ a_news.raider, a_news.bench };
			if (a_news.end != End::kUnderway) {
				const bool heard = raids.erase(key) > 0;
				if (heard && !a_away && a_news.end != End::kForgotten && ends.size() < AT_ONCE) {
					ends.push_back({ .raider = a_news.raider, .bench = a_news.bench, .quest = a_news.quest, .end = a_news.end });
				}
				return;
			}
			if (!raids.contains(key) && raids.size() >= Protocol::MAX_RAIDS) {
				return;
			}
			auto& raid = raids[key];
			if (raid.quest != a_news.quest) {
				raid = { .quest = a_news.quest };  // another raid there
			}
			// A goal that waits and is done or hidden by now is dropped, and may be shown if it comes back.
			std::erase_if(raid.waiting, [&](const Protocol::RaidGoal& a_goal) {
				const bool gone = !std::ranges::contains(a_news.goals, a_goal.index, &Protocol::RaidGoal::index);
				if (gone) {
					raid.known.erase(a_goal.index);
				}
				return gone;
			});
			for (const auto& goal : a_news.goals) {
				if (raid.known.insert(goal.index).second) {
					raid.waiting.push_back(goal);
				}
			}
			if (raid.waiting.size() > AT_ONCE) {
				raid.waiting.erase(raid.waiting.begin(), raid.waiting.end() - AT_ONCE);
			}
		}

		// The next notice, if one is due. a_settled: it would be seen now.
		[[nodiscard]] std::optional<Notice> Next(bool a_settled, Clock::time_point a_now)
		{
			if (!a_settled || (last && a_now - *last < APART)) {
				return std::nullopt;
			}
			std::optional<Notice> out;
			if (!ends.empty()) {
				out = ends.front();
				ends.erase(ends.begin());
			} else if (const auto it = std::ranges::find_if(raids, [](const auto& a_entry) { return !a_entry.second.waiting.empty(); }); it != raids.end()) {
				auto& [key, raid] = *it;
				out = Notice{ .raider = key.first, .bench = key.second, .quest = raid.quest, .goal = std::move(raid.waiting.front()) };
				raid.waiting.erase(raid.waiting.begin());
			}
			if (out) {
				last = a_now;
			}
			return out;
		}

		// Our player's world goes: an end not shown yet would be a late one.
		void OnAway() { ends.clear(); }

		void Clear() { *this = {}; }

		[[nodiscard]] std::size_t Size() const { return raids.size(); }

	private:
		using Key = std::pair<std::uint32_t, std::uint32_t>;  // the raider and the workbench

		struct Raid
		{
			std::uint32_t                   quest = 0;
			std::set<std::uint16_t>         known{};    // goals shown, or waiting to be
			std::vector<Protocol::RaidGoal> waiting{};  // in the order of the quest
		};

		std::map<Key, Raid>              raids;
		std::vector<Notice>              ends;
		std::optional<Clock::time_point> last;
	};
}
