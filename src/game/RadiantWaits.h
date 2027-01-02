#pragma once

#include "Protocol.h"
#include "game/RadiantRules.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A friend's job this game couldn't start when it came (RadiantSync), kept until it can. Free of the game, so it can be
// tested.
//
// What the engine's refusal leaves (1.11.240, read from Fallout4.exe): TESQuest::FillAliases (+66EE80, ID 2207786) goes through
// the quest's aliases in order and stops at the first that must fill and can't. It then clears every fill made so far,
// the references it made at runtime among them (+66FB10, ID 2207788), and EnsureQuestStarted (+66B440, ID 2207742)
// returns before BeginStartUpQuest: no script of the quest has run, no stage is set, and the quest is as it was. So a
// second start is as clean as the first.
//
// Whether a second start can end differently, by why the first failed. A forced reference (+675D60, ID 2207851, fill type 1)
// is refused while its conditions don't hold (a giver who is dead now, a place cleared), while another quest of this
// game reserves it (+6709F0, ID 2207803) or while it is deleted. A forced location (+670E90, ID 2207806) is refused
// while it is reserved. Those can change. An alias the game picks itself finds something at one time and nothing at
// another. A location this game hasn't, or an alias its quest hasn't, never comes: both are in the game's files, all
// in memory from the start.
namespace RadiantWaits
{
	using Clock = std::chrono::steady_clock;
	using Run = RadiantRules::Run;

	enum class Cause : std::uint8_t
	{
		kLater,  // may end differently another time
		kNever,  // can't, in this game
	};

	// How long after each failure the start is asked again. After the last, only when somebody joins.
	inline constexpr std::array<std::chrono::seconds, 5> GAPS{ std::chrono::seconds(20), std::chrono::minutes(1), std::chrono::minutes(3), std::chrono::minutes(10),
		std::chrono::minutes(30) };
	// After somebody joined: their game settles first, and the runs sent again for them arrive.
	inline constexpr auto JOIN_WAIT = std::chrono::seconds(5);
	// The owner's game sends its runs again to whoever joins. A run it says nothing of for this long after is over, however it
	// ended: an end nobody told of leaves no tries behind.
	inline constexpr auto SILENT = std::chrono::minutes(2);
	// Runs kept at most, the oldest dropped first (each quest has one run at a time from each friend).
	inline constexpr std::size_t MAX_WAITING = 64;

	// What the player is told of a failed start, each at most once for the run.
	enum class Tell : std::uint8_t
	{
		kNothing,
		kWaits,    // it couldn't start here yet, and is tried again
		kRefused,  // it never will
	};

	// The line for it. a_ownRuns: this game's own run of the job was stopped for the friend's, which then failed for a reason that
	// passes, and is started again: nothing it uses is lacking here.
	constexpr std::string_view TextOf(Tell a_tell, bool a_ownRuns)
	{
		return a_tell == Tell::kWaits ? "story.job_waits" : a_ownRuns ? "story.picks_differ" : "story.picks_refused";
	}

	struct Answer
	{
		Tell                               tell = Tell::kNothing;
		std::optional<std::chrono::seconds> next;          // asked again after this; nothing: only when somebody joins, or never (kNever)
	};

	class List
	{
	public:
		// A start of the run failed. a_start: the run as the session has it now, the stages that came meanwhile among them.
		// The player is told at once of one that never works, also when they were told before that it waits; of one that waits
		// once the first try after the first failure failed too.
		Answer Failed(const Protocol::RadiantStart& a_start, Cause a_cause, Clock::time_point a_now)
		{
			const auto  it = Find(a_start);
			std::size_t failures = 1;
			if (it != waiting.end()) {
				failures = it->failures + 1;
			}
			Answer answer;
			if (a_cause == Cause::kNever) {
				if (it != waiting.end()) {
					waiting.erase(it);
				}
				answer.tell = Told(a_start, Tell::kRefused);
				return answer;
			}
			if (failures <= GAPS.size()) {
				answer.next = GAPS[failures - 1];
			}
			answer.tell = failures > 1 ? Told(a_start, Tell::kWaits) : Tell::kNothing;
			const auto due = answer.next ? std::optional{ a_now + *answer.next } : std::nullopt;
			if (it != waiting.end()) {
				it->start = a_start;
				it->failures = failures;
				it->due = due;
				it->out = false;
			} else {
				if (waiting.size() >= MAX_WAITING) {
					waiting.erase(waiting.begin());
				}
				waiting.push_back({ .start = a_start, .failures = failures, .due = due });
			}
			return answer;
		}

		// A run whose turn has come, to be started: kept until it is taken, over or failed again. One at a time.
		// Of several of one quest the first by RadiantRules::TakenFirst.
		[[nodiscard]] std::optional<Protocol::RadiantStart> Due(Clock::time_point a_now, const RadiantRules::RunHolders& a_holders = {})
		{
			std::erase_if(waiting, [&](const Entry& a_entry) { return !a_entry.out && !a_entry.away && a_entry.asked && a_now - *a_entry.asked >= SILENT; });
			Entry* next = nullptr;
			for (auto& entry : waiting) {
				if (!entry.out && !entry.away && !entry.asked && entry.due && *entry.due <= a_now &&
					(!next || (entry.start.quest == next->start.quest && RadiantRules::TakenFirst(entry.start, next->start, a_holders)))) {
					next = &entry;
				}
			}
			if (!next) {
				return std::nullopt;
			}
			next->out = true;
			return next->start;
		}

		// A start sent again of a run that waits: what the session has of it now. True when it waits still, so there is nothing
		// else to do. Its owner is here. One whose fills changed (an actor of theirs shared since) is asked again at once, if it has
		// tries left. A new run of the quest from the same friend: the one that waited is over.
		bool Heard(const Protocol::RadiantStart& a_start, Clock::time_point a_now)
		{
			std::erase_if(waiting, [&](const Entry& a_entry) {
				return a_entry.start.quest == a_start.quest && a_entry.start.playerId == a_start.playerId && a_entry.start.serial != a_start.serial;
			});
			const auto it = Find(a_start);
			if (it == waiting.end()) {
				return false;
			}
			it->heard = a_now;
			if (it->out) {
				it->away = false;  // its owner is back while the try is under way: if that fails too, the timed ones go on
				return false;
			}
			const bool changed = it->start.fills != a_start.fills;
			RadiantRules::Supersedes(it->start, a_start);
			if (it->away || it->asked) {
				it->away = false;
				it->asked.reset();
				it->due = it->behind ? std::nullopt : std::optional{ a_now + JOIN_WAIT };
			} else if (changed && it->due) {
				it->due = a_now;
			}
			return true;
		}

		// A stage of a run that waits, done in a friend's game. True when it is kept here.
		bool Stage(std::uint32_t a_quest, const Run& a_run, std::uint16_t a_stage)
		{
			const auto it = Find(a_quest, a_run);
			if (it == waiting.end() || it->out) {
				return false;
			}
			if (std::ranges::find(it->start.stages, a_stage) == it->start.stages.end()) {
				it->start.stages.push_back(a_stage);
			}
			return true;
		}

		// The run is over in the session, runs here now, or can't be shared for another reason: it waits no more. True when it did.
		bool Drop(std::uint32_t a_quest, const Run& a_run)
		{
			return std::erase_if(waiting, [&](const Entry& a_entry) { return Same(a_entry, a_quest, a_run); }) != 0;
		}

		// The run can't be had while another of its quest runs here: kept without tries until that one is over (Freed). True the first
		// time for the run, when the player is told.
		bool Behind(const Protocol::RadiantStart& a_start)
		{
			auto it = Find(a_start);
			if (it == waiting.end()) {
				if (waiting.size() >= MAX_WAITING) {
					waiting.erase(waiting.begin());
				}
				it = waiting.insert(waiting.end(), Entry{ .start = a_start });
			}
			it->start = a_start;
			it->behind = true;
			it->failures = 0;
			it->due.reset();
			it->out = false;
			return differs.insert({ a_start.quest, Run{ a_start.playerId, a_start.serial } }).second;
		}

		[[nodiscard]] bool IsBehind(std::uint32_t a_quest, const Run& a_run) const
		{
			return std::ranges::any_of(waiting, [&](const Entry& a_entry) { return a_entry.behind && Same(a_entry, a_quest, a_run); });
		}

		// The quests a friend's run waits for the end of (Behind).
		[[nodiscard]] std::set<std::uint32_t> QuestsBehind() const
		{
			std::set<std::uint32_t> out;
			for (const auto& entry : waiting) {
				if (entry.behind) {
					out.insert(entry.start.quest);
				}
			}
			return out;
		}

		// No run of the quest is here any more: those that waited for its end have their turn (Due: the first by the rule every game
		// shares; the others then wait for that one's end).
		void Freed(std::uint32_t a_quest, Clock::time_point a_now)
		{
			for (auto& entry : waiting) {
				if (entry.behind && entry.start.quest == a_quest) {
					entry.behind = false;
					entry.due = a_now;
				}
			}
		}

		// Somebody joined: every run that waits gets a try, those with none left too, once its owner has sent it again for them
		// (Heard). One it doesn't send is over (SILENT).
		void Joined(Clock::time_point a_now)
		{
			for (auto& entry : waiting) {
				if (!entry.out && !entry.away) {
					entry.asked = a_now;
				}
			}
		}

		// The run's owner left, or loaded a save: whether the run goes on is known once they send it again (Heard). The word of a
		// load can come after their send of a run from that load (RadiantRules::RELOAD_GRACE): a run heard within a_grace stays.
		void OwnerAway(std::uint32_t a_playerId, Clock::time_point a_now = {}, Clock::duration a_grace = {})
		{
			for (auto& entry : waiting) {
				if (entry.start.playerId == a_playerId && !(a_grace > Clock::duration{} && entry.heard && a_now - *entry.heard < a_grace)) {
					entry.away = true;
				}
			}
		}

		// The session ended, or a save was loaded: what waits is sent anew by the games that have it, from its first try.
		// What the player was told of stays known.
		void EndSession() { waiting.clear(); }

		// Another server: its runs are others.
		void Clear()
		{
			waiting.clear();
			told.clear();
			differs.clear();
		}

		[[nodiscard]] std::size_t Size() const { return waiting.size(); }

		[[nodiscard]] bool Waits(std::uint32_t a_quest, const Run& a_run) const
		{
			return std::ranges::any_of(waiting, [&](const Entry& a_entry) { return Same(a_entry, a_quest, a_run); });
		}

	private:
		struct Entry
		{
			Protocol::RadiantStart           start;
			std::size_t                      failures = 0;
			std::optional<Clock::time_point> due;
			std::optional<Clock::time_point> asked;         // somebody joined: its owner is to send it again
			std::optional<Clock::time_point> heard;         // sent again by its owner last
			bool                             out = false;   // handed out by Due, its start under way
			bool                             away = false;  // its owner isn't here
			bool                             behind = false;  // waits for the end of the quest's run here (Behind)
		};

		static bool Same(const Entry& a_entry, std::uint32_t a_quest, const Run& a_run)
		{
			return a_entry.start.quest == a_quest && Run{ a_entry.start.playerId, a_entry.start.serial } == a_run;
		}

		std::vector<Entry>::iterator Find(std::uint32_t a_quest, const Run& a_run)
		{
			return std::ranges::find_if(waiting, [&](const Entry& a_entry) { return Same(a_entry, a_quest, a_run); });
		}

		std::vector<Entry>::iterator Find(const Protocol::RadiantStart& a_start) { return Find(a_start.quest, { a_start.playerId, a_start.serial }); }

		// a_tell, or nothing when the player knows it already, or the last word on the run.
		Tell Told(const Protocol::RadiantStart& a_start, Tell a_tell)
		{
			auto& known = told[{ a_start.quest, Run{ a_start.playerId, a_start.serial } }];
			if (known >= a_tell) {
				return Tell::kNothing;
			}
			return known = a_tell;
		}

		std::vector<Entry>                        waiting;
		std::map<std::pair<std::uint32_t, Run>, Tell> told;  // the last each run's player was told
		std::set<std::pair<std::uint32_t, Run>>   differs;  // those whose player was told that theirs is another (Behind)
	};

	// ---- A death's run whose victim lives here (RadiantRules::Entry::kill) ----------------------------------------------

	// Friends' runs of a death whose victim lived here when they came, until they are started or over.
	class LivingVictims
	{
	public:
		// The run's turn: whether it waits for another. a_lives: its victim lives here. The first VICTIM_WAIT for the session's
		// word of the death; once dead, OWN_DEATH_WAIT for this game's own run of it.
		bool Waits(std::uint32_t a_quest, const Run& a_run, bool a_lives, Clock::time_point a_now)
		{
			const auto it = seen.find({ a_quest, a_run });
			if (it == seen.end()) {
				if (a_lives) {
					seen.emplace(std::pair{ a_quest, a_run }, Seen{ a_now, std::nullopt });
				}
				return a_lives;
			}
			if (a_lives) {
				it->second.dead.reset();
				return RadiantRules::VictimWaits(a_now - it->second.since);
			}
			if (!it->second.dead) {
				it->second.dead = a_now;
			}
			return a_now - *it->second.dead < RadiantRules::OWN_DEATH_WAIT;
		}

		[[nodiscard]] bool Lived(std::uint32_t a_quest, const Run& a_run) const { return seen.contains({ a_quest, a_run }); }

		void Forget(std::uint32_t a_quest, const Run& a_run) { seen.erase({ a_quest, a_run }); }
		void Clear() { seen.clear(); }

	private:
		struct Seen
		{
			Clock::time_point                since;
			std::optional<Clock::time_point> dead;
		};
		std::map<std::pair<std::uint32_t, Run>, Seen> seen;
	};

	// Whether the player is told that a friend's job isn't shared because it runs here with other targets: the game's own and
	// a mod's alike, by its name (a quest without one says nothing to a player), and never of a settlement attack, which is
	// the host's.
	constexpr bool TellsDiffers(std::string_view a_name, bool a_attack)
	{
		return !a_name.empty() && !a_attack;
	}

	// ---- What the log says of a start the game refused -----------------------------------------------------------------

	enum class Fault : std::uint8_t
	{
		kNone,
		kMissing,   // not in this game, or not loaded
		kReserved,  // another quest of this game holds it
		kDeleted,
		kLeftOut,  // the friend's place has it, and the game didn't take it (disabled, deleted, or another alias's already)
	};

	// An alias that must fill, as the friend's start had it.
	struct Needed
	{
		std::string_view name;
		std::uint32_t    form = 0;  // what was forced into it (0: the game picks it itself)
		Fault            fault = Fault::kNone;
		bool             conditions = false;  // it has conditions that were left on it
	};

	// The places and people that couldn't be filled. The engine doesn't say which one stopped it, so the ones with a fault
	// seen are named, and with none seen every one that could be it.
	inline std::string Blame(const std::vector<Needed>& a_needed)
	{
		std::string out;
		const auto  add = [&](std::string a_text) { out += (out.empty() ? "" : ", ") + std::move(a_text); };
		for (const auto& need : a_needed) {
			switch (need.fault) {
			case Fault::kMissing:
				add(std::format("'{}' ({:08X}, which this game hasn't, or not loaded)", need.name, need.form));
				break;
			case Fault::kReserved:
				add(std::format("'{}' ({:08X}, which another quest holds here)", need.name, need.form));
				break;
			case Fault::kDeleted:
				add(std::format("'{}' ({:08X}, which is deleted here)", need.name, need.form));
				break;
			case Fault::kLeftOut:
				add(std::format("'{}' ({:08X}, which the game didn't take from its place)", need.name, need.form));
				break;
			case Fault::kNone:
				break;
			}
		}
		if (!out.empty()) {
			return out;
		}
		for (const auto& need : a_needed) {
			if (need.form == 0) {
				add(std::format("'{}' (the game's own pick)", need.name));
			} else if (need.conditions) {
				add(std::format("'{}' ({:08X}, if its conditions don't hold here)", need.name, need.form));
			}
		}
		return out.empty() ? std::string{ "none that can be told" } : "one of " + out;
	}

	// A quest's name as a player reads it. The game fills in its tags from the quest's aliases ("<Alias=Dungeon>"): here
	// a_named says what the alias of that name holds (empty: not known). One not known is left out at the start and after a
	// colon or a dash, and is "..." elsewhere: "Clearing the Way for" alone reads as cut off.
	inline std::string PlainName(std::string_view a_name, const std::function<std::string(std::string_view)>& a_named = {})
	{
		constexpr std::string_view ALIAS = "alias=";
		std::string                out;
		const auto                 add = [&](std::string_view a_text) {
			for (const char c : a_text) {
				if (c != ' ' || (!out.empty() && out.back() != ' ')) {
					out += c;
				}
			}
		};
		while (!a_name.empty()) {
			const auto open = a_name.find('<');
			add(a_name.substr(0, open));
			if (open == std::string_view::npos) {
				break;
			}
			const auto close = a_name.find('>', open);
			const auto tag = a_name.substr(open + 1, close == std::string_view::npos ? close : close - open - 1);
			const bool alias = tag.size() > ALIAS.size() && std::ranges::equal(tag.substr(0, ALIAS.size()), ALIAS, {}, [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
			const auto text = alias && a_named ? a_named(tag.substr(ALIAS.size())) : std::string{};
			if (!text.empty()) {
				add(text);
			} else if (const auto last = out.find_last_not_of(' '); last != std::string::npos && out[last] != ':' && out[last] != '-') {
				add("...");
			}
			a_name = close == std::string_view::npos ? std::string_view{} : a_name.substr(close + 1);
		}
		while (!out.empty() && (out.back() == ' ' || out.back() == ':' || out.back() == '-')) {
			out.pop_back();
		}
		return out;
	}
}
