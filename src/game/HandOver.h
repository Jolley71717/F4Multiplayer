#pragma once

#include "StoryWire.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The places and people a planned quest that runs once picks as it starts, the same in every game (docs/MOD-QUEST-SHARING.md,
// "Picks a quest makes as it starts"): what this game does about each such quest, without the game itself (StoryHandOver has
// that). The game whose play starts a quest tells its picks. A game where a friend's stage would start it holds the start
// until they are here, and starts it with them or not at all. Any number of players: the server keeps the first set.
namespace HandOver
{
	using Clock = std::chrono::steady_clock;
	using Protocol::RadiantFill;
	using Protocol::StoryPicks;

	inline constexpr std::chrono::seconds ASK_AFTER{ 5 };      // a held start's picks not here: may we pick?
	inline constexpr std::chrono::seconds PICKER_TIME{ 30 };   // another was to pick and says nothing: we do

	enum class State : std::uint8_t
	{
		kStopped,
		kBusy,     // starting or stopping
		kRunning,
		kOver,     // it ran here and is done
	};

	// ---- what a friend's picks are here ----

	struct Forced
	{
		std::vector<RadiantFill> forces;       // as this game's forms, 0 for one that stays empty
		std::string              waits;        // not taken yet: what isn't here (the player isn't near it)
		std::string              refused;      // never can be
	};

	// a_resolve(fill): this game's form for it, none if it isn't here now.
	template <class Resolve>
	Forced ForcesFor(const std::vector<RadiantFill>& a_fills, Resolve&& a_resolve)
	{
		Forced out;
		for (const auto& fill : a_fills) {
			if (fill.form == 0) {
				out.forces.push_back(fill);
				continue;
			}
			if (fill.form == Protocol::RADIANT_UNSHARED_REF) {
				out.refused = std::format("alias {} is something only their game has", fill.alias);
				return out;
			}
			const std::optional<std::uint32_t> here = a_resolve(fill);
			if (here && *here != 0) {
				out.forces.push_back({ fill.alias, fill.kind, *here });
			} else if (fill.kind != 0) {
				out.refused = std::format("alias {} is the place {:08X}, which this game doesn't have", fill.alias, fill.form);
				return out;
			} else if (out.waits.empty()) {
				out.waits = std::format("alias {} is {:08X}, which isn't loaded here", fill.alias, fill.form);  // the game reads most references with their cell
			}
		}
		return out;
	}

	// The first pick of a running quest here that isn't the one everybody has, or none.
	template <class Resolve>
	std::optional<std::uint32_t> Differs(const std::vector<RadiantFill>& a_theirs, const std::vector<RadiantFill>& a_here, Resolve&& a_resolve)
	{
		for (const auto& fill : a_theirs) {
			const auto it = std::ranges::find(a_here, fill.alias, &RadiantFill::alias);
			if (it == a_here.end() || it->form == fill.form || it->form == Protocol::RADIANT_UNSHARED_REF || fill.form == Protocol::RADIANT_UNSHARED_REF) {
				continue;
			}
			// one the quest has let go of since is no other pick
			if (it->form == 0 || fill.form == 0) {
				continue;
			}
			const std::optional<std::uint32_t> here = a_resolve(fill);
			if (!here || *here != it->form) {
				return fill.alias;
			}
		}
		return std::nullopt;
	}

	// ---- the quests ----

	enum class Do : std::uint8_t
	{
		kAsk,       // ask the server whether we may pick
		kReport,    // it runs here: tell its picks
		kCompare,   // it runs here, and everybody's picks came: are they ours?
		kStart,     // start it with everybody's picks
		kStartOwn,  // start it with ours, which are then everybody's
		kRelease,   // nothing keeps its scripts and stages any more
		kWait,      // said once: its picks can't be taken here yet
	};

	struct Step
	{
		std::uint32_t quest = 0;
		Do            what = Do::kRelease;

		bool operator==(const Step&) const = default;
	};

	class Book
	{
	public:
		// The quests shared here now with picks to hand over, but those that run again (RadiantSync's). What is known of one stays.
		void SetQuests(const std::vector<std::uint32_t>& a_quests)
		{
			std::erase_if(_quests, [&](const auto& e) { return std::ranges::find(a_quests, e.first) == a_quests.end(); });
			for (const auto quest : a_quests) {
				auto& entry = _quests[quest];
				if (const auto early = _early.find(quest); early != _early.end()) {
					entry.picks = early->second;
				}
			}
		}

		void SetUs(std::uint32_t a_player) { _us = a_player; }

		// From the server. They may come before the plan is checked here.
		void OnPicks(const StoryPicks& a_picks)
		{
			_early[a_picks.quest] = a_picks;
			const auto it = _quests.find(a_picks.quest);
			if (it == _quests.end()) {
				return;
			}
			auto& entry = it->second;
			entry.picks = a_picks;
			entry.compared = false;
			entry.asked.reset();
			entry.waiting = false;
			entry.refused = false;
			if (a_picks.fills.empty()) {
				entry.pickerSince.reset();
			}
		}

		void OnPlayerLeft(std::uint32_t a_player)
		{
			for (auto* map : { &_early }) {
				std::erase_if(*map, [&](const auto& e) { return e.second.playerId == a_player && e.second.fills.empty(); });
			}
			for (auto& [quest, entry] : _quests) {
				if (entry.picks && entry.picks->fills.empty() && entry.picks->playerId == a_player) {
					entry.picks.reset();  // they never picked: we ask at once
					entry.asked.reset();
				}
			}
		}

		bool Has(std::uint32_t a_quest) const { return _quests.contains(a_quest); }

		// Whether everybody's picks are here, so no start of it may make its own.
		bool Known(std::uint32_t a_quest) const
		{
			const auto it = _quests.find(a_quest);
			return it != _quests.end() && it->second.picks && !it->second.picks->fills.empty();
		}

		const std::vector<RadiantFill>* Fills(std::uint32_t a_quest) const { return Known(a_quest) ? &_quests.at(a_quest).picks->fills : nullptr; }

		// A start of it waits here: a script's, or a friend's stage of it.
		void Hold(std::uint32_t a_quest, Clock::time_point a_now)
		{
			if (const auto it = _quests.find(a_quest); it != _quests.end() && !it->second.heldSince) {
				it->second.heldSince = a_now;
			}
		}

		bool Held(std::uint32_t a_quest) const
		{
			const auto it = _quests.find(a_quest);
			return it != _quests.end() && it->second.heldSince;
		}

		bool Refused(std::uint32_t a_quest) const
		{
			const auto it = _quests.find(a_quest);
			return it != _quests.end() && it->second.refused;
		}

		// How a kStart went: it can't be taken here now (it stays held), or never.
		void CannotYet(std::uint32_t a_quest) { _quests[a_quest].notYet = true; }
		void Refuse(std::uint32_t a_quest)
		{
			_quests[a_quest].refused = true;
			_quests[a_quest].heldSince.reset();
		}

		// a_state(quest). What to do now, one thing a quest at most.
		template <class StateOf>
		std::vector<Step> Poll(Clock::time_point a_now, StateOf&& a_state)
		{
			std::vector<Step> steps;
			for (auto& [quest, entry] : _quests) {
				const State state = a_state(quest);
				if (state == State::kBusy) {
					continue;
				}
				const bool known = entry.picks && !entry.picks->fills.empty();
				if (state != State::kStopped) {
					if (entry.heldSince) {
						entry.heldSince.reset();
						entry.waiting = entry.notYet = false;
						steps.push_back({ quest, Do::kRelease });
					} else if (state == State::kRunning && known && !entry.compared) {
						entry.compared = entry.reported = true;
						steps.push_back({ quest, Do::kCompare });
					} else if (state == State::kRunning && !known && !entry.reported) {
						entry.reported = true;
						steps.push_back({ quest, Do::kReport });
					}
					continue;
				}
				entry.reported = entry.compared = false;
				if (!entry.heldSince) {
					continue;
				}
				if (known) {
					if (std::exchange(entry.notYet, false) && !std::exchange(entry.waiting, true)) {
						steps.push_back({ quest, Do::kWait });
					} else {
						steps.push_back({ quest, Do::kStart });
					}
					continue;
				}
				if (entry.picks) {  // someone is to pick
					if (entry.picks->playerId == _us) {
						steps.push_back({ quest, Do::kStartOwn });
						continue;
					}
					if (!entry.pickerSince) {
						entry.pickerSince = a_now;
					} else if (a_now - *entry.pickerSince >= PICKER_TIME) {
						steps.push_back({ quest, Do::kStartOwn });  // the server takes the first set that comes
					}
					continue;
				}
				if (a_now - *entry.heldSince >= ASK_AFTER && (!entry.asked || a_now - *entry.asked >= PICKER_TIME)) {
					entry.asked = a_now;
					steps.push_back({ quest, Do::kAsk });
				}
			}
			return steps;
		}

		// A save was loaded: what ran, runs otherwise or not at all. Everybody's picks stand.
		void Loaded()
		{
			for (auto& [quest, entry] : _quests) {
				entry = Entry{ entry.picks };
			}
		}

		void Clear()
		{
			_quests.clear();
			_early.clear();
		}

		std::vector<std::uint32_t> Quests() const
		{
			std::vector<std::uint32_t> all;
			for (const auto& [quest, entry] : _quests) {
				all.push_back(quest);
			}
			return all;
		}

	private:
		struct Entry
		{
			std::optional<StoryPicks>        picks;        // everybody's, or who is to make them (no fills)
			std::optional<Clock::time_point> heldSince;
			std::optional<Clock::time_point> asked;
			std::optional<Clock::time_point> pickerSince;
			bool                             reported = false, compared = false;
			bool                             waiting = false, notYet = false, refused = false;
		};

		std::uint32_t                       _us = 0;
		std::map<std::uint32_t, Entry>      _quests;
		std::map<std::uint32_t, StoryPicks> _early;
	};
}
