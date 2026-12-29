#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

// What our own mod last did to a reference or a quest that can take it out of the player's sight or change its run:
// disabled it, removed it, kept it off, moved it, changed a robot's parts, killed it; stopped, started or set a stage of a
// quest. Each place in the sync classes that does one of those notes it here, so a line about a quest's actor that is
// missing (QuestWatch) can say whether we acted on it, and which of our parts did (GitHub #865: Ada and her caravan's
// robots gone from the campsite in one player's game, with nothing in the log to say why). Only the last act on each form
// is kept, with how many there were; a book that is full forgets its oldest. Any thread. Kept free of the game so it can
// be tested (tests/QuestWatchTests.cpp).
namespace OurActs
{
	using Clock = std::chrono::steady_clock;

	// Which part of ours acted.
	enum class By : std::uint8_t
	{
		kEncounters,         // Spawns: our run of an encounter or a radiant stopped or followed for a friend's
		kEncounterRuns,      // EncounterRuns: a run's quest ended for a friend's
		kPlacedScenes,       // PlacedScenes: a placed scene that a friend's game runs
		kHavokGuard,         // HavokGuard: a body whose physics went NaN, reset
		kSaveGuard,          // SaveGuard: one of ours from before a load
		kMovedObjects,       // MovedObjects: a body our player grabbed after a friend
		kNpcSync,            // NpcSync: a friend runs the NPC
		kWorldSync,          // WorldSync: it died in a friend's game
		kQuestSync,          // QuestSync: a friend's stage, or a repair of the story
		kRadiantSync,        // RadiantSync: a radiant run a friend's game owns
		kSettlementAttacks,  // SettlementAttacks: a siege the host's game decides
		kOverboss,           // Overboss: the Gauntlet's fight, death or doors as a friend's game has them
	};

	// What it did.
	enum class Act : std::uint8_t
	{
		kDisabled,
		kRemoved,      // disabled, then deleted a moment later
		kEnabled,      // switched on (itself, or through its enable parent)
		kKeptOff,      // left off where a friend's game has it on
		kMoved,        // moved to where a friend's game has it
		kParts,        // a robot's parts (its own mods) changed to a friend's
		kKilled,
		kStopped,      // a quest
		kStarted,      // a quest
		kStageSet,     // a quest's stage (detail: the stage)
		kStageMarked,  // a quest's stage marked done, its script not run (detail: the stage)
	};

	constexpr std::string_view Name(By a_by)
	{
		switch (a_by) {
		case By::kEncounters:
			return "Encounters";
		case By::kEncounterRuns:
			return "EncounterRuns";
		case By::kPlacedScenes:
			return "PlacedScenes";
		case By::kHavokGuard:
			return "HavokGuard";
		case By::kSaveGuard:
			return "SaveGuard";
		case By::kMovedObjects:
			return "MovedObjects";
		case By::kNpcSync:
			return "NpcSync";
		case By::kWorldSync:
			return "WorldSync";
		case By::kQuestSync:
			return "QuestSync";
		case By::kRadiantSync:
			return "RadiantSync";
		case By::kSettlementAttacks:
			return "SettlementAttacks";
		case By::kOverboss:
			return "Overboss";
		}
		return "?";
	}

	constexpr std::string_view Name(Act a_act)
	{
		switch (a_act) {
		case Act::kDisabled:
			return "disabled";
		case Act::kRemoved:
			return "removed";
		case Act::kEnabled:
			return "switched on";
		case Act::kKeptOff:
			return "kept off";
		case Act::kMoved:
			return "moved";
		case Act::kParts:
			return "parts changed";
		case Act::kKilled:
			return "killed";
		case Act::kStopped:
			return "stopped";
		case Act::kStarted:
			return "started";
		case Act::kStageSet:
			return "stage set";
		case Act::kStageMarked:
			return "stage marked done";
		}
		return "?";
	}

	struct Entry
	{
		By                by = By::kEncounters;
		Act               act = Act::kDisabled;
		std::uint32_t     detail = 0;  // kStageSet, kStageMarked: the stage; else the friend's player id it was for (0: none said)
		Clock::time_point at{};
		std::uint32_t     count = 0;   // acts of ours on this form in all (the book's), the last included
	};

	// The last act, its age and the count: "disabled by PlacedScenes 4 s ago", "stage 10 set by QuestSync 2 s ago (3 acts in
	// all)", "moved by NpcSync 9 s ago (for player 2)".
	inline std::string Describe(const Entry& a_entry, Clock::time_point a_now)
	{
		const auto age = a_now > a_entry.at ? std::chrono::duration_cast<std::chrono::seconds>(a_now - a_entry.at).count() : 0;
		const bool  stage = a_entry.act == Act::kStageSet || a_entry.act == Act::kStageMarked;
		std::string out = !stage ? std::string{ Name(a_entry.act) } : std::format("stage {} {}", a_entry.detail, a_entry.act == Act::kStageSet ? "set" : "marked done");
		out += std::format(" by {} {} s ago", Name(a_entry.by), age);
		const bool  player = !stage && a_entry.detail != 0;
		if (player || a_entry.count > 1) {
			out += " (";
			if (player) {
				out += std::format("for player {}", a_entry.detail);
			}
			if (a_entry.count > 1) {
				out += std::format("{}{} acts in all", player ? ", " : "", a_entry.count);
			}
			out += ")";
		}
		return out;
	}

	class Book
	{
	public:
		// Forms kept at most: past it, the oldest act is forgotten for a new form's.
		static constexpr std::size_t MAX = 512;

		void Note(std::uint32_t a_form, By a_by, Act a_act, std::uint32_t a_detail, Clock::time_point a_now)
		{
			if (a_form == 0) {
				return;
			}
			std::scoped_lock l{ lock };
			auto it = entries.find(a_form);
			if (it == entries.end()) {
				if (entries.size() >= MAX) {
					auto oldest = entries.begin();
					for (auto each = entries.begin(); each != entries.end(); ++each) {
						if (each->second.at < oldest->second.at) {
							oldest = each;
						}
					}
					entries.erase(oldest);
				}
				it = entries.emplace(a_form, Entry{}).first;
			}
			auto& entry = it->second;
			entry.by = a_by;
			entry.act = a_act;
			entry.detail = a_detail;
			entry.at = a_now;
			++entry.count;
		}

		[[nodiscard]] std::optional<Entry> Last(std::uint32_t a_form) const
		{
			std::scoped_lock l{ lock };
			const auto       it = entries.find(a_form);
			return it != entries.end() ? std::optional{ it->second } : std::nullopt;
		}

		[[nodiscard]] std::size_t Size() const
		{
			std::scoped_lock l{ lock };
			return entries.size();
		}

		void Clear()
		{
			std::scoped_lock l{ lock };
			entries.clear();
		}

	private:
		mutable std::mutex                          lock;
		std::unordered_map<std::uint32_t, Entry>    entries;
	};

	inline Book& Global()
	{
		static Book book;
		return book;
	}

	// Notes an act of ours on a form (a reference's or a quest's form ID), now.
	inline void Note(std::uint32_t a_form, By a_by, Act a_act, std::uint32_t a_detail = 0)
	{
		Global().Note(a_form, a_by, a_act, a_detail, Clock::now());
	}

	// What we last did to the form, "none" if nothing.
	inline std::string DescribeLast(std::uint32_t a_form, Clock::time_point a_now = Clock::now())
	{
		const auto entry = Global().Last(a_form);
		return entry ? Describe(*entry, a_now) : std::string{ "none" };
	}
}
