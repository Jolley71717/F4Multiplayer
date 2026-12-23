#pragma once

#include <chrono>
#include <cstdint>
#include <string_view>
#include <unordered_map>

// A settlement's quest objectives ("Build beds for the settlers 0/5", Sanctuary's food, water and defense) are counted
// by each game on its own workbench, and kept completed in a session once the quest's done stage says they are met.
// Kept free of the game so it can be tested.
//
// How the game counts one (read in the game's scripts: WorkshopParentScript.UpdateWorkshopObjectivesSpecific, run by
// the quest's WorkshopEventsQuestScript on every workshop event at its settlement, and by the quest's own stage that
// shows the objective): the rating's actor value on the quest's workbench, GetValue, or GetBaseValue for an objective
// with useBaseValue (Sanctuary's beds, Min01 1000, the only one), is put on a global through Quest.ModObjectiveGlobal,
// which completes the objective at its target, and then the objective's done stage is set. The done stage is a stage
// like any: a friend's game takes it (Min01 is a side quest, shared whatever sStory says; DLC04MQ04 with the story).
// What a friend's game counts is its own: a friend's crops, pumps and turrets count in its GetValue (the resource mirror's
// temporary modifier, "A friend's pieces count in your settlement"), their beds not in the script's own count (they are put
// on no workbench, and the beds objective reads the base value: the Pip-Boy and the daily update read the base too, so a
// friend's beds there would count as beds the settlers don't have). Their beds are told all the same, slept in or not, and
// count in the percent every player reads (GoalCounts.h).
//
// Two ways a met objective then reads unmet in another game, both fixed here (KEPT, from the game's files:
// tools/questscan.ps1 -WorkshopObjectives):
//
//   - rollback (rollbackObjective: Sanctuary's four, Min01 1000, 1200, 1300 and 1400). The game goes on counting after
//     the done stage, and ModObjectiveGlobal takes the completion back while its own count is short of the target. A
//     friend's game that took the done stage from the host (whose own beds made 5) has the objective completed by the
//     stage, then its own next workshop event counts its own beds (a bed built there, 1 of 5) and reopens it, and
//     Min01Script's bAllObjectivesComplete, which Preston's and Sturges' wrap-up lines wait for, goes false. Each player
//     then had to build 5 beds of their own (Nexus, 0.29.x). Food, water and defense read GetValue, which the mirror
//     fills, so they reached the target in both games; in a session where each game builds its own pieces they were
//     met in both, beds alone weren't. With the shared workshop (on by default) every piece at the host's settlement is
//     the host's: a friend's own count there is 0 for every kind, and any piece of their own from before (or one counted
//     in the moment before the host's game takes a friend's build over) reopens any of the four the same way.
//   - a done stage that doesn't complete the objective itself (Nuka-World's DLC04MQ04 300, 310 and 320): only the
//     counting game's ModObjectiveGlobal completed it, so a friend's game that took the stage keeps it shown for good.
//
// The rule: in a session, an objective of KEPT whose done stage is done in this game, and which reads shown and not
// completed, is completed (QuestSync's KeepWorkshopObjectives). Whenever the number of a quest's KEPT objectives met here
// (done stage done, objective completed) goes up, by that completion or by a friend's done stage whose fragment completed
// it, the quest's script is told to look at its objectives again (REFRESH: Min01Script.HandleWorkshopEvent, which sets
// bAllObjectivesComplete). A stage set from a friend runs no workshop event here, so without it a friend's game that took
// the last done stage (1410) kept bAllObjectivesComplete false, and Preston's wrap-up line never came there (rig,
// 2026-12-07). The quest's stage, which every
// game takes, decides: whichever game's own count gets there first meets it for all. Nothing is added to any count: the
// settlers' beds, the Pip-Boy and the daily update stay each game's own, as before. (How far along a goal reads
// before it is met: GoalCounts.h.) Out of a session the game's own count
// is vanilla's again (a save from a session that went on alone counts its own beds). Each ModObjectiveGlobal that takes
// one back shows "Build beds 1/5" a moment before it is completed again.
//
// Not KEPT: an objective whose done stage completes it and that no rollback reopens (the Minutemen's attacks' defense,
// MinRadiantOwned06/07's food, water and power, the Castle's, RRR04's): the stage settles it in every game. Not counted
// (no maxCount global; Min03's artillery, MinRecruit06, MQ206's teleporter parts): no ModObjectiveGlobal, so nothing to
// take back. Far Harbor's DLC03FarHarborS01Defend 0: its done stage 120, the attack's start, is also set by its 150 when
// the attack comes before the defense is built, so a done 120 doesn't say the defense was met.
namespace WorkshopObjectives
{
	using Clock = std::chrono::steady_clock;

	// One objective: its quest (file as StageRules::File: 0 Fallout4.esm, 3 DLCNukaWorld.esm), the objective, the stage
	// that shows it and the stage its count sets once met; whether it reads the rating's base value, and whether its count
	// can take a completion back.
	struct Row
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t objective;
		std::uint16_t startStage;
		std::uint16_t doneStage;
		bool          baseValue;
		bool          rollback;
	};

	inline constexpr std::uint32_t MIN01 = 0x05DEE4;      // "Sanctuary" (Fallout4.esm)
	inline constexpr std::uint16_t MIN01_BEDS = 1000;     // "Build beds for the settlers": WorkshopRatingBeds (6), the base value
	inline constexpr std::uint16_t MIN01_BEDS_DONE = 1010;
	inline constexpr std::uint32_t DLC04MQ04 = 0x000804;  // "Home Sweet Home" (DLCNukaWorld.esm)

	// tools/questscan.ps1 -WorkshopObjectives's KEPT, in file, quest and objective order.
	inline constexpr Row KEPT[] = {
		{ 0, MIN01, MIN01_BEDS, 1000, MIN01_BEDS_DONE, true, true },  // beds (rating 6, the base value)
		{ 0, MIN01, 1200, 1200, 1210, false, true },                  // water (rating 4)
		{ 0, MIN01, 1300, 1300, 1310, false, true },                  // food (rating 0)
		{ 0, MIN01, 1400, 1400, 1410, false, true },                  // defense (rating 3)
		{ 3, DLC04MQ04, 300, 270, 300, false, false },                // the outposts' count (rating 20): 300 doesn't complete it
		{ 3, DLC04MQ04, 310, 270, 310, false, false },
		{ 3, DLC04MQ04, 320, 270, 320, false, false },
	};

	// The quest's script function that looks at its objectives again, called once one more of them is met here (Met):
	// Min01Script's HandleWorkshopEvent sets bAllObjectivesComplete from them (the wrap-up's dialogue condition,
	// GetVMQuestVariable), which its own workshop event would only set at the next piece built there, and a friend's stage
	// runs no workshop event here. DLC04MQ04's script keeps no such flag.
	struct Refresh
	{
		std::uint8_t     file;
		std::uint32_t    quest;
		std::string_view script;
		std::string_view function;
	};
	inline constexpr Refresh REFRESH[] = {
		{ 0, MIN01, "Min01Script", "HandleWorkshopEvent" },
	};

	[[nodiscard]] constexpr const Refresh* RefreshFor(std::uint8_t a_file, std::uint32_t a_quest)
	{
		for (const auto& refresh : REFRESH) {
			if (refresh.file == a_file && refresh.quest == a_quest) {
				return &refresh;
			}
		}
		return nullptr;
	}

	// BGSQuestObjective::state: 0 not shown yet, 1 shown, with 2 (completed) or 4 (failed) set once done.
	inline constexpr std::int32_t STATE_SHOWN = 1;
	inline constexpr std::int32_t STATE_COMPLETED = 2;
	inline constexpr std::int32_t STATE_FAILED = 4;

	// Whether a KEPT objective is to be completed here: in a session, its quest running, its done stage done here (the
	// session's say: this game's count, or a friend's stage), and the objective shown and neither completed nor failed
	// (taken back by this game's own count, or never completed by the stage).
	[[nodiscard]] constexpr bool Completes(bool a_inSession, bool a_running, bool a_doneStageDone, std::int32_t a_state)
	{
		return a_inSession && a_running && a_doneStageDone && (a_state & STATE_SHOWN) != 0 && (a_state & (STATE_COMPLETED | STATE_FAILED)) == 0;
	}

	// The asks of one session (QuestSync's KeepWorkshopObjectives): an objective is completed by a console command, which
	// runs a moment later, so it is asked again only after RETRY while it still reads open, TRIES times in a row at most;
	// one that read completed in between starts again from none (a rollback each time a bed is built is a new one). Given
	// up on, it is left as the game has it, with one line, until the session ends (Clear).
	inline constexpr auto     RETRY = std::chrono::seconds(10);
	inline constexpr unsigned TRIES = 3;

	enum class Ask
	{
		kNone,    // nothing to do now
		kAsk,     // complete it now
		kGiveUp,  // asked TRIES times and still open: say so once, then leave it
	};

	class Book
	{
	public:
		// What to do for an objective (a_key: its quest and index) that reads open (Completes) at a_now.
		Ask Open(std::uint64_t a_key, Clock::time_point a_now)
		{
			auto& entry = entries[a_key];
			if (entry.tries > TRIES || (entry.tries > 0 && a_now - entry.at < RETRY)) {
				return Ask::kNone;
			}
			if (entry.tries == TRIES) {
				++entry.tries;  // given up on: no more asks or lines this session
				return Ask::kGiveUp;
			}
			++entry.tries;
			entry.at = a_now;
			return Ask::kAsk;
		}

		// The objective reads completed (or no longer open): a later rollback is asked for afresh. Not after a give-up.
		// True if it had been asked for (so the completion is ours, and the quest's script is to look again: REFRESH).
		bool Settled(std::uint64_t a_key)
		{
			const auto it = entries.find(a_key);
			if (it == entries.end() || it->second.tries > TRIES) {
				return false;
			}
			entries.erase(it);
			return true;
		}

		[[nodiscard]] unsigned Tries(std::uint64_t a_key) const
		{
			const auto it = entries.find(a_key);
			return it == entries.end() ? 0 : it->second.tries;
		}

		void Clear() { entries.clear(); }

	private:
		struct Entry
		{
			Clock::time_point at{};
			unsigned          tries = 0;
		};
		std::unordered_map<std::uint64_t, Entry> entries;
	};

	// How many of each quest's KEPT objectives were met here (done stage done, objective completed) when last looked at, in
	// one session (QuestSync's KeepWorkshopObjectives). The quest's script is to look at its objectives again (REFRESH)
	// whenever the number goes up: a completion of ours after a rollback, a friend's done stage, or the first look of a
	// session at a quest with some met already (a call too many is harmless: HandleWorkshopEvent only reads the states).
	class Met
	{
	public:
		// The number met now for a quest (a_quest: file << 32 | form ID); true if it is more than at the last look.
		bool Grew(std::uint64_t a_quest, unsigned a_met)
		{
			const auto [it, added] = counts.try_emplace(a_quest, 0u);
			const bool grew = a_met > it->second;
			it->second = a_met;
			return grew;
		}

		void Clear() { counts.clear(); }

	private:
		std::unordered_map<std::uint64_t, unsigned> counts;
	};

	[[nodiscard]] constexpr std::uint64_t QuestKey(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return (static_cast<std::uint64_t>(a_file) << 32) | a_quest;
	}

	[[nodiscard]] constexpr std::uint64_t Key(std::uint8_t a_file, std::uint32_t a_quest, std::uint16_t a_objective)
	{
		return (static_cast<std::uint64_t>(a_file) << 48) | (static_cast<std::uint64_t>(a_quest) << 16) | a_objective;
	}
}
