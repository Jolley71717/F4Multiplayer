#pragma once

#include "Protocol.h"
#include "StoryWire.h"
#include "game/RadiantRules.h"
#include "game/RadiantWaits.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

// The places and people a planned quest that runs once picks as it starts, the same in every game (docs/MOD-QUEST-SHARING.md,
// "Picks a quest makes as it starts"): what this game does about each such quest, without the game itself (StoryHandOver has
// that). A script's start of such a quest is held in every game until the server has said whose picks count, so two who start it
// at once make one start: the first who asks picks, and the others start theirs with those picks. Any number of players: the
// server keeps the first set.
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
		std::vector<RadiantFill> fromPlace;    // not loaded here: the game takes each from the friend's place itself (PlacePick)
		std::string              waits;        // not taken yet: all that can only be had near it, and why
		std::string              refused;      // never can be
	};

	// a_resolve(fill): this game's form for it, none if it isn't here now. a_needs(alias): the quest can't start without it. The game
	// refuses a start whose alias that must fill stays empty (FillAliases, +66EE80, ID 2207786), so one theirs has let go of
	// since is left to this game's own pick. a_inPlace(fill): whether one that isn't here can be taken from its place.
	template <class Resolve, class Needs, class InPlaceOf>
	Forced ForcesFor(const std::vector<RadiantFill>& a_fills, Resolve&& a_resolve, Needs&& a_needs, InPlaceOf&& a_inPlace)
	{
		using RadiantRules::InPlace;
		Forced out;
		for (const auto& fill : a_fills) {
			if (fill.form == 0) {
				if (a_needs(fill.alias)) {
					continue;
				}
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
			} else if (const auto in = Protocol::IsSpawnRef(fill.form) ? InPlace::kNoPlace : a_inPlace(fill); in == InPlace::kListed) {
				out.fromPlace.push_back(fill);
			} else {
				// the game reads most references with their cell
				out.waits += std::format("{}alias {} is {:08X}, which isn't loaded here, and {}", out.waits.empty() ? "" : "; ", fill.alias, fill.form,
					in == InPlace::kNotListed ? "the friend's place doesn't list it" : "the quest doesn't find it by a place");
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

		// A start of it waits here: a script's (a_script: whose picks count is asked at once), or a friend's stage of it (theirs
		// are on their way).
		void Hold(std::uint32_t a_quest, Clock::time_point a_now, bool a_script = false)
		{
			if (const auto it = _quests.find(a_quest); it != _quests.end()) {
				if (!it->second.heldSince) {
					it->second.heldSince = a_now;
				}
				it->second.script = it->second.script || a_script;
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
		// A script here asks for it anew. What was given up on with nobody's picks known is tried again: the game may start it by
		// now. With everybody's picks it stays refused, as something of theirs isn't in this game.
		void AskedAnew(std::uint32_t a_quest)
		{
			if (const auto it = _quests.find(a_quest); it != _quests.end() && !Known(a_quest)) {
				it->second.refused = false;
			}
		}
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
						entry.script = entry.waiting = entry.notYet = false;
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
				if ((entry.script || a_now - *entry.heldSince >= ASK_AFTER) && (!entry.asked || a_now - *entry.asked >= PICKER_TIME)) {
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
			bool                             script = false;
		};

		std::uint32_t                       _us = 0;
		std::map<std::uint32_t, Entry>      _quests;
		std::map<std::uint32_t, StoryPicks> _early;
	};

	// ---- the scripts whose start is held ----

	// A script's start of a quest, held: the script sleeps until it is let go (StoryNatives).
	struct Held
	{
		std::uint32_t quest = 0;
		std::uint32_t stack = 0;
		int           stage = -1;  // SetCurrentStageID's, -1: Start
	};

	// What scripts here asked for and haven't got: quests to start, and the stages to set in them. Their scripts may have gone
	// on without (none sleeps for long, and no save holds one asleep), so this is what remembers it, in the co-save too: a
	// story of this world whose start was held and then forgotten would never start.
	class Wanted
	{
	public:
		static constexpr std::size_t MAX = 256, MAX_STAGES = 64;

		void Ask(std::uint32_t a_quest, int a_stage, Clock::time_point a_now)
		{
			if (!_quests.contains(a_quest) && _quests.size() >= MAX) {
				return;
			}
			auto& entry = _quests.try_emplace(a_quest, Entry{ {}, a_now }).first->second;
			if (a_stage >= 0 && a_stage <= 0xFFFF && entry.stages.size() < MAX_STAGES) {
				entry.stages.push_back(static_cast<std::uint16_t>(a_stage));
			}
		}

		// The call itself was made for this one: its stage is set by it.
		void Made(std::uint32_t a_quest, int a_stage)
		{
			if (const auto it = _quests.find(a_quest); it != _quests.end()) {
				if (const auto at = std::ranges::find(it->second.stages, a_stage); at != it->second.stages.end()) {
					it->second.stages.erase(at);
				}
			}
		}

		// The quest runs, or is over: the stages still to be set, in the order they were asked for.
		std::vector<std::uint16_t> Take(std::uint32_t a_quest)
		{
			const auto it = _quests.find(a_quest);
			if (it == _quests.end()) {
				return {};
			}
			auto stages = std::move(it->second.stages);
			_quests.erase(it);
			return stages;
		}

		bool Has(std::uint32_t a_quest) const { return _quests.contains(a_quest); }

		// No stage of it is asked for.
		bool Bare(std::uint32_t a_quest) const
		{
			const auto it = _quests.find(a_quest);
			return it != _quests.end() && it->second.stages.empty();
		}

		std::vector<std::pair<std::uint32_t, Clock::time_point>> All() const
		{
			std::vector<std::pair<std::uint32_t, Clock::time_point>> all;
			for (const auto& [quest, entry] : _quests) {
				all.emplace_back(quest, entry.since);
			}
			return all;
		}

		// The co-save's record: each quest, how many stages, the stages.
		std::vector<std::uint8_t> Save() const
		{
			std::vector<std::uint8_t> out;
			const auto                put = [&](std::uint32_t a_value, int a_bytes) {
				for (int k = 0; k < a_bytes; ++k) {
					out.push_back(static_cast<std::uint8_t>(a_value >> (8 * k)));
				}
			};
			for (const auto& [quest, entry] : _quests) {
				put(quest, 4);
				put(static_cast<std::uint32_t>(entry.stages.size()), 1);
				for (const auto stage : entry.stages) {
					put(stage, 2);
				}
			}
			return out;
		}

		// a_resolve(id): the quest's id in this load order, none when its plugin is gone.
		template <class Resolve>
		void Load(std::span<const std::uint8_t> a_bytes, Resolve&& a_resolve, Clock::time_point a_now)
		{
			_quests.clear();
			std::size_t at = 0;
			const auto  get = [&](int a_count) -> std::uint32_t {
				std::uint32_t value = 0;
				for (int k = 0; k < a_count; ++k) {
					value |= static_cast<std::uint32_t>(a_bytes[at++]) << (8 * k);
				}
				return value;
			};
			while (at + 5 <= a_bytes.size()) {
				const auto quest = get(4);
				const auto stages = get(1);
				if (stages > MAX_STAGES || at + 2 * static_cast<std::size_t>(stages) > a_bytes.size()) {
					return;  // damaged: what was read counts
				}
				const std::optional<std::uint32_t> here = a_resolve(quest);
				if (here) {
					Ask(*here, -1, a_now);
				}
				for (std::uint32_t k = 0; k < stages; ++k) {
					const auto stage = static_cast<int>(get(2));
					if (here) {
						Ask(*here, stage, a_now);
					}
				}
			}
		}

		void Clear() { _quests.clear(); }

	private:
		struct Entry
		{
			std::vector<std::uint16_t> stages;
			Clock::time_point          since{};
		};
		std::map<std::uint32_t, Entry> _quests;
	};

	// ---- what is done about it all ----

	inline constexpr std::chrono::milliseconds POLL_EVERY{ 100 };
	inline constexpr std::chrono::seconds      TRY_AGAIN{ 10 };     // a start of our own the game refused, or one whose picks weren't loaded
	inline constexpr std::chrono::seconds      SCRIPT_WAITS{ 15 };  // a script held longer goes on, and the quest is started for it later
	inline constexpr std::chrono::seconds      JOB_WAITS{ 8 };      // a friend's run of a job whose start their stage made here too
	inline constexpr std::chrono::seconds      ALONE_WAITS{ 60 };   // no session: what was held starts with this game's picks
	inline constexpr std::chrono::minutes      PLAN_WAITS{ 5 };     // ... a session that says nothing of a plan
	inline constexpr int                       MOST_TRIES = 6;

	// When a start with everybody's picks that this game refused (a_failures times now) is asked again: as a friend's job is
	// (RadiantWaits::GAPS), and when somebody joins. A story comes once, so it goes on at the last gap where a job stops.
	constexpr std::chrono::seconds RefusedGap(std::size_t a_failures)
	{
		using RadiantWaits::GAPS;
		return GAPS[std::clamp<std::size_t>(a_failures, 1, GAPS.size()) - 1];
	}

	inline constexpr std::size_t               MAX_KEPT = 1024;

	enum class Word : std::uint8_t
	{
		kWaits,       // story.picks_wait
		kTriesAgain,  // story.job_waits
		kRefused,     // story.picks_refused
		kDiffers,     // story.picks_differ
	};

	enum class PlanIs : std::uint8_t
	{
		kNone,     // no session
		kUnknown,  // a session whose plan isn't here
		kWhole,
	};

	// The whole of it but the game, which Game stands for (StoryHandOver.cpp's, and the tests'):
	//   State StateOf(quest); std::string Name(quest); std::optional<uint32> Resolve(fill); bool Needs(quest, alias): the alias must be filled;
	//   InPlace PickInPlace(quest, all fills, fill): whether one that isn't here can be taken from its place;
	//   std::string StartWithPicks(quest, fills, from their place), StartOwn(quest): empty when it runs; std::vector<RadiantFill> PicksHere(quest, picks);
	//   std::vector<Held> TakeHeld(); LetGo(held, call); SetGate(map); std::vector<uint16> Done(quest);
	//   SetStage(quest, stage): as this game's own; Apply(stage, live): as a friend's; Say(word, quest); Log(text, warn); Send(picks); Differs(quest).
	template <class Game>
	class Desk
	{
	public:
		explicit Desk(Game& a_game) :
			game(a_game)
		{}

		void SetUs(std::uint32_t a_player) { book.SetUs(a_player); }

		// The planned quests shared here now.
		void SetQuests(const std::vector<Protocol::StoryQuest>& a_shared, Clock::time_point a_now)
		{
			std::vector<std::uint32_t> ids;
			picksOf.clear();
			jobs.clear();
			for (const auto& quest : a_shared) {
				if ((quest.flags & Protocol::StoryQuest::kRepeats) != 0) {
					jobs.insert(quest.quest);
				} else if (!quest.picks.empty()) {
					ids.push_back(quest.quest);
					picksOf.emplace(quest.quest, quest.picks);
				}
			}
			book.SetQuests(ids);
			std::erase_if(kept, [&](const auto& e) { return !book.Has(e.first); });
			std::vector<std::uint32_t> gone;
			for (const auto& [script, since] : scripts) {
				if (!Ours(script.quest)) {
					gone.push_back(script.quest);
				}
			}
			for (const auto quest : gone) {
				LetGo(quest, true);
			}
			HoldWanted(a_now);
			Gate();
		}

		void OnPicks(const StoryPicks& a_picks, Clock::time_point a_now)
		{
			book.OnPicks(a_picks);
			nextTry.erase(a_picks.quest);
			tries.erase(a_picks.quest);
			refusals.erase(a_picks.quest);
			waitsFor.erase(a_picks.quest);
			if (book.Has(a_picks.quest) && (wanted.Has(a_picks.quest) || kept.contains(a_picks.quest))) {
				book.Hold(a_picks.quest, a_now, true);
			}
		}

		void OnPlayerLeft(std::uint32_t a_player) { book.OnPlayerLeft(a_player); }

		// Somebody joined: a start this game refused is asked again soon, as a job's is.
		void OnPlayerJoined(Clock::time_point a_now)
		{
			for (const auto& [quest, failures] : refusals) {
				if (auto& next = nextTry[quest]; next > a_now + RadiantWaits::JOIN_WAIT) {
					next = a_now + RadiantWaits::JOIN_WAIT;
				}
			}
		}

		// A friend's stage of a quest that doesn't run here yet and starts with everybody's picks: kept until it does.
		bool Keeps(const Protocol::QuestStage& a_stage, bool a_live, Clock::time_point a_now)
		{
			if (!book.Has(a_stage.quest)) {
				return false;
			}
			const bool gaveUp = book.Refused(a_stage.quest) && !book.Known(a_stage.quest);  // our own start of it failed: theirs may come
			if (book.Refused(a_stage.quest) && !gaveUp) {
				return true;  // it isn't started here: none of its stages is set
			}
			if (const auto state = game.StateOf(a_stage.quest);
				!book.Held(a_stage.quest) && !kept.contains(a_stage.quest) && (state == State::kRunning || state == State::kOver)) {
				return false;
			}
			auto& stages = kept[a_stage.quest];
			if (stages.size() < MAX_KEPT) {
				stages.push_back({ a_stage, a_live });
			}
			if (!gaveUp) {
				book.Hold(a_stage.quest, a_now);
			}
			return true;
		}

		// In the world, in a session with a plan.
		void Frame(Clock::time_point a_now)
		{
			for (const auto& held : game.TakeHeld()) {
				game.Log(std::format("a script's start of {} waits for everybody's picks", game.Name(held.quest)), false);
				if (!Ours(held.quest)) {
					game.LetGo(held, true);
					continue;
				}
				wanted.Ask(held.quest, held.stage, a_now);
				scripts.emplace_back(held, a_now);
				if (jobs.contains(held.quest)) {
					continue;
				}
				book.AskedAnew(held.quest);
				if (refusals.contains(held.quest)) {
					nextTry.erase(held.quest);  // the game's own play starts it here now: asked again at once
				}
				if (book.Refused(held.quest)) {
					LetGo(held.quest, false);
				} else {
					book.Hold(held.quest, a_now, true);
				}
			}
			for (auto it = scripts.begin(); it != scripts.end();) {
				const auto script = it->first;
				if (jobs.contains(script.quest)) {
					// Made once a run of it is here, or none came: then this game's own run, shared like any.
					if (game.StateOf(script.quest) != State::kRunning && a_now - it->second < JOB_WAITS) {
						++it;
						continue;
					}
					it = scripts.erase(it);
					game.LetGo(script, true);
					Made(script);
					continue;
				}
				if (a_now - it->second < SCRIPT_WAITS) {
					++it;
					continue;
				}
				game.Log(std::format("the script that starts {} goes on; the quest still waits, and starts for it later", game.Name(script.quest)), false);
				it = scripts.erase(it);
				game.LetGo(script, false);
			}
			if (a_now < nextPoll) {
				return;
			}
			nextPoll = a_now + POLL_EVERY;
			for (const auto& [quest, since] : wanted.All()) {
				if (jobs.contains(quest) && a_now - since >= JOB_WAITS && std::ranges::none_of(scripts, [&](const auto& s) { return s.first.quest == quest; })) {
					StartWanted(quest, a_now);  // a job's whose script went on: a save came between
				}
			}
			for (const auto& step : book.Poll(a_now, [&](std::uint32_t q) { return game.StateOf(q); })) {
				Do(step, a_now);
			}
		}

		// Each frame in the world: what scripts asked for of quests that no plan shares here any more starts with this game's own
		// picks, as it would have. a_unsure(quest): the plan has it, and whether it is shared here isn't known yet.
		template <class Unsure>
		void Alone(Clock::time_point a_now, PlanIs a_plan, Unsure&& a_unsure)
		{
			if (a_plan != planWas || !planSince) {
				planWas = a_plan;
				planSince = a_now;
			}
			const auto waits = a_plan == PlanIs::kNone ? Clock::duration{ ALONE_WAITS } : a_plan == PlanIs::kUnknown ? Clock::duration{ PLAN_WAITS } : Clock::duration{};
			if (a_now - *planSince < waits) {
				return;
			}
			for (const auto& [quest, since] : wanted.All()) {
				if (!Ours(quest) && !a_unsure(quest)) {
					StartWanted(quest, a_now);
				}
			}
		}

		// A load begins: the scripts held go with their world, and none of the next one's is held before it is there (Loaded). The
		// game lets a save's scripts go on as its own load ends (+10EB780 ID 2251320, which updates them for a while at once, +10EA410
		// ID 2251307), and nothing says that comes after we are told: one held then would never be answered.
		void Loading()
		{
			loading = true;
			game.SetGate({});
			static_cast<void>(game.TakeHeld());
			scripts.clear();
		}

		// A save was loaded: its own record of what is wanted came with it (Load). The scripts held were the last world's (a new
		// game begins without a word before), and the server's stages come again (QuestSync), so those kept go too.
		void Loaded(Clock::time_point a_now)
		{
			loading = false;
			static_cast<void>(game.TakeHeld());
			scripts.clear();
			kept.clear();
			nextTry.clear();
			tries.clear();
			refusals.clear();
			waitsFor.clear();
			planSince.reset();
			book.Loaded();
			HoldWanted(a_now);
			Gate();
		}

		// No save may hold a script that waits for us: each goes on, and what it asked for is saved with the game (Save).
		void BeforeSave(Clock::time_point a_now)
		{
			for (const auto& [script, since] : scripts) {
				game.LetGo(script, false);
			}
			scripts.clear();
			for (const auto& held : game.TakeHeld()) {
				if (!Ours(held.quest)) {
					game.LetGo(held, true);
					continue;
				}
				wanted.Ask(held.quest, held.stage, a_now);
				book.AskedAnew(held.quest);
				if (!book.Refused(held.quest)) {
					book.Hold(held.quest, a_now, true);
				}
				game.LetGo(held, false);
			}
		}

		std::vector<std::uint8_t> Save() const { return wanted.Save(); }
		template <class Resolve>
		void Load(std::span<const std::uint8_t> a_bytes, Resolve&& a_resolve, Clock::time_point a_now)
		{
			wanted.Load(a_bytes, a_resolve, a_now);
		}
		void Revert() { wanted.Clear(); }

		// The plan is gone: what sleeps now makes its call. What was asked for before that is Alone's.
		void Clear()
		{
			game.SetGate({});
			for (const auto& held : game.TakeHeld()) {
				game.LetGo(held, true);
			}
			for (const auto& [script, since] : std::exchange(scripts, {})) {
				game.LetGo(script, true);
				Made(script);
			}
			kept.clear();
			nextTry.clear();
			refusals.clear();
			waitsFor.clear();
			picksOf.clear();
			jobs.clear();
			book.Clear();
		}

		bool Idle() const { return picksOf.empty() && jobs.empty(); }

		std::string Describe() const
		{
			std::size_t stages = 0;
			for (const auto& [quest, list] : kept) {
				stages += list.size();
			}
			return std::format("picks: quests={} told={} took={} asked={} refused={} differs={} scripts={} wanted={} stagesKept={}", picksOf.size(), told, took, asked, refused, differed,
				scripts.size(), wanted.All().size(), stages);
		}

	private:
		struct Kept
		{
			Protocol::QuestStage stage;
			bool                 live = false;
		};

		bool Ours(std::uint32_t a_quest) const { return book.Has(a_quest) || jobs.contains(a_quest); }

		void HoldWanted(Clock::time_point a_now)
		{
			for (const auto& [quest, since] : wanted.All()) {
				if (book.Has(quest) && !book.Refused(quest)) {
					book.Hold(quest, a_now, true);
				}
			}
		}

		void Made(const Held& a_script)
		{
			wanted.Made(a_script.quest, a_script.stage);
			// The call starts the quest, and its stage with it: nothing is left, unless another script asked for more.
			if (std::ranges::any_of(scripts, [&](const auto& s) { return s.first.quest == a_script.quest; })) {
				return;
			}
			if (wanted.Bare(a_script.quest) || game.StateOf(a_script.quest) == State::kRunning) {
				SetWanted(a_script.quest);
			}
		}

		// The scripts whose start of a quest is held: the call made now, or answered without it.
		void LetGo(std::uint32_t a_quest, bool a_call)
		{
			for (auto it = scripts.begin(); it != scripts.end();) {
				if (it->first.quest != a_quest) {
					++it;
					continue;
				}
				const auto script = it->first;
				it = scripts.erase(it);
				game.LetGo(script, a_call);
				if (a_call) {
					Made(script);
				}
			}
		}

		// The quest runs: the stages scripts asked for and went on without.
		void SetWanted(std::uint32_t a_quest)
		{
			const auto stages = wanted.Take(a_quest);
			if (stages.empty() || game.StateOf(a_quest) == State::kOver) {
				return;
			}
			auto done = game.Done(a_quest);
			for (const auto stage : stages) {
				if (std::ranges::find(done, stage) == done.end()) {
					done.push_back(stage);  // asked for more than once
					game.SetStage(a_quest, stage);
				}
			}
		}

		void StartWanted(std::uint32_t a_quest, Clock::time_point a_now)
		{
			switch (game.StateOf(a_quest)) {
			case State::kBusy:
				return;
			case State::kRunning:
				SetWanted(a_quest);
				return;
			case State::kOver:
				static_cast<void>(wanted.Take(a_quest));
				return;
			case State::kStopped:
				break;
			}
			if (const auto it = nextTry.find(a_quest); it != nextTry.end() && a_now < it->second) {
				return;
			}
			nextTry[a_quest] = a_now + TRY_AGAIN;
			if (const auto why = game.StartOwn(a_quest); !why.empty()) {
				const bool enough = ++tries[a_quest] >= MOST_TRIES;  // the game would have asked once
				game.Log(std::format("{}, which a script here asked for, didn't start{}: {}", game.Name(a_quest), enough ? " (not asked again)" : "", why), enough);
				if (enough) {
					tries.erase(a_quest);
					static_cast<void>(wanted.Take(a_quest));
				}
				return;
			}
			nextTry.erase(a_quest);
			tries.erase(a_quest);
			game.Log(std::format("{}, which a script here asked for, started with this game's own picks", game.Name(a_quest)), false);
		}

		// What the script VM's threads go by. A quest that runs once is held at every script's start of it, this game's own play's
		// too, until the server has said whose picks count: two who start it at once make one start.
		void Gate()
		{
			if (loading) {
				return;  // Loaded sets it
			}
			std::map<std::uint32_t, bool> gate;
			for (const auto quest : jobs) {
				gate.emplace(quest, false);  // only where a friend's stage starts one: their run of it comes too
			}
			for (const auto quest : book.Quests()) {
				gate.emplace(quest, true);
			}
			game.SetGate(std::move(gate));
		}

		void Start(std::uint32_t a_quest, Clock::time_point a_now)
		{
			if (const auto it = nextTry.find(a_quest); it != nextTry.end() && a_now < it->second) {
				return;
			}
			nextTry[a_quest] = a_now + TRY_AGAIN;
			const auto& fills = *book.Fills(a_quest);
			const auto  forced = ForcesFor(fills, [&](const RadiantFill& f) { return game.Resolve(f); }, [&](std::uint32_t a) { return game.Needs(a_quest, a); },
				[&](const RadiantFill& f) { return game.PickInPlace(a_quest, fills, f); });
			if (!forced.refused.empty()) {
				++refused;
				game.Log(std::format("{} isn't started here: {}", game.Name(a_quest), forced.refused), true);
				game.Say(Word::kRefused, a_quest);
				book.Refuse(a_quest);
				kept.erase(a_quest);
				LetGo(a_quest, false);  // wanted still: started once no plan shares it
				return;
			}
			if (!forced.waits.empty()) {
				if (auto& said = waitsFor[a_quest]; said != forced.waits) {
					said = forced.waits;
					game.Log(std::format("{} waits for a pick that can't be had from here: {}", game.Name(a_quest), said), false);
				}
				book.CannotYet(a_quest);
				return;
			}
			waitsFor.erase(a_quest);
			const auto why = game.StartWithPicks(a_quest, forced.forces, forced.fromPlace);
			if (!why.empty()) {
				const auto failures = ++refusals[a_quest];
				const auto gap = RefusedGap(failures);
				nextTry[a_quest] = a_now + gap;
				game.Log(std::format("{} didn't start here with everybody's picks. It is asked again in {} s, and when somebody joins: {}", game.Name(a_quest), gap.count(), why), false);
				if (failures == 2) {
					game.Say(Word::kTriesAgain, a_quest);  // once, as of a job
				}
				return;
			}
			++took;
			nextTry.erase(a_quest);
			refusals.erase(a_quest);
			game.Log(std::format("{} started here with everybody's picks ({}, and {} from their place)", game.Name(a_quest), forced.forces.size(), forced.fromPlace.size()), false);
		}

		void Report(std::uint32_t a_quest)
		{
			StoryPicks picks{ 0, a_quest, game.PicksHere(a_quest, picksOf[a_quest]) };
			if (picks.fills.empty()) {
				return;
			}
			for (const auto& fill : picks.fills) {
				if (fill.form == Protocol::RADIANT_UNSHARED_REF) {
					game.Log(std::format("{} alias {} is something this game made for itself: the others' games can't take it, so they don't start the quest", game.Name(a_quest), fill.alias), false);
				}
			}
			++told;
			game.Log(std::format("{} runs here: its {} picks told", game.Name(a_quest), picks.fills.size()), false);
			game.Send(std::move(picks));
		}

		void Compare(std::uint32_t a_quest)
		{
			const auto alias = HandOver::Differs(*book.Fills(a_quest), game.PicksHere(a_quest, picksOf[a_quest]), [&](const RadiantFill& f) { return game.Resolve(f); });
			if (!alias) {
				return;
			}
			++differed;
			game.Log(std::format("{} runs here with another pick than everybody's (alias {}): it isn't shared with this game", game.Name(a_quest), *alias), true);
			game.Say(Word::kDiffers, a_quest);
			game.Differs(a_quest);
		}

		void Do(const Step& a_step, Clock::time_point a_now)
		{
			const auto quest = a_step.quest;
			switch (a_step.what) {
			case HandOver::Do::kAsk:
				++asked;
				game.Send(StoryPicks{ 0, quest });
				game.Log(std::format("nobody's picks for {} are here: may this game pick?", game.Name(quest)), false);
				break;
			case HandOver::Do::kReport:
				Report(quest);
				break;
			case HandOver::Do::kCompare:
				Compare(quest);
				break;
			case HandOver::Do::kStart:
				Start(quest, a_now);
				break;
			case HandOver::Do::kStartOwn:
				if (const auto it = nextTry.find(quest); it != nextTry.end() && a_now < it->second) {
					break;
				}
				nextTry[quest] = a_now + TRY_AGAIN;
				if (const auto why = game.StartOwn(quest); why.empty()) {
					nextTry.erase(quest);
					tries.erase(quest);
					game.Log(std::format("{} started here with this game's picks, for everybody", game.Name(quest)), false);
				} else if (++tries[quest] < MOST_TRIES) {
					game.Log(std::format("{} didn't start here, tried again in {} s: {}", game.Name(quest), TRY_AGAIN.count(), why), false);
				} else {
					// A script's next start of it, another's picks or another load begin it anew: what was asked for and the friends' stages wait for that.
					game.Log(std::format("{} didn't start here in {} tries, and isn't tried again until a script here starts it once more, or another game's picks for it come: {}", game.Name(quest), MOST_TRIES, why), true);
					tries.erase(quest);
					nextTry.erase(quest);
					book.Refuse(quest);
					LetGo(quest, false);
				}
				break;
			case HandOver::Do::kRelease:
				LetGo(quest, true);
				SetWanted(quest);
				if (const auto it = kept.find(quest); it != kept.end()) {
					const auto stages = std::move(it->second);
					kept.erase(it);
					for (const auto& stage : stages) {
						game.Apply(stage.stage, stage.live);
					}
				}
				break;
			case HandOver::Do::kWait:
				game.Say(Word::kWaits, quest);
				game.Log(std::format("{} starts once its places and people are loaded here", game.Name(quest)), false);
				break;
			}
		}

		Game&                                                     game;
		Book                                                      book;
		Wanted                                                    wanted;
		std::map<std::uint32_t, std::vector<Protocol::StoryPick>> picksOf;
		std::map<std::uint32_t, std::vector<Kept>>                kept;     // by quest, in the order they came
		std::map<std::uint32_t, Clock::time_point>                nextTry;
		std::set<std::uint32_t>                                   jobs;     // those that run again: their picks come with each run (RadiantSync)
		std::map<std::uint32_t, int>                              tries;
		std::map<std::uint32_t, std::size_t>                      refusals;  // starts with everybody's picks this game refused, by quest
		std::map<std::uint32_t, std::string>                      waitsFor;  // what the log said last of one that waits
		std::vector<std::pair<Held, Clock::time_point>>           scripts;
		PlanIs                                                    planWas = PlanIs::kNone;
		std::optional<Clock::time_point>                          planSince;
		bool                                                      loading = false;
		Clock::time_point                                         nextPoll{};
		std::uint32_t                                             told = 0, took = 0, refused = 0, differed = 0, asked = 0;
	};
}
