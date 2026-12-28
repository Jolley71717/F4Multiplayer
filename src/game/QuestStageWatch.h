#pragma once

#include "game/StageLog.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Event-driven quest stage detection (1.11.240).
//
// TESQuest::SetStage (+66B550, ID 2207743) marks the stage done, raises the quest's current stage and sends
// TESQuestEvent::Event { type = kUpdateQuestStageChange (2), quest } through TESQuestEvent::QEventSource()
// (+6807B0, ID 2208010) -> BSTEventSource<TESQuestEvent::Event>::Notify (+6802E0, ID 2208001). The same
// source sends types 0/1 (active and enable status) and 3 (misc quest visibility). The 1.10.163 reconstruction
// (f4_decomp, PC_PDB_2019) shows the same SetStage path; the layout and event type were checked on 1.11.240.
//
// Watch is the event-driven scheduler: it takes notifications from that source, keeps a bounded dirty set of
// quests to examine, and asks for a full reconciliation sweep whenever the set overflows or the game loads.
// QuestSync uses it to run its look the frame an engine event lands instead of waiting for the next 500 ms tick
// (src/game/QuestSync.cpp, Frame: QuestStageTap::Watch().Pending()/TakeDue()); the 500 ms sweep still runs as the
// reconciliation fallback for what the event does not announce. Detector is the detection semantics as a testable
// unit: it holds each quest's last seen done-stage digest, done list, current stage and completion flag, and
// reports what actually changed. It is exercised by tests/QuestStageWatchTests.cpp and is the piece a future pass
// folds into QuestSync's own detection loop to replace its knownStages/doneStages/knownDone/setHere maps. Both are
// free of the game so they can be tested. No wire format changes: reports still go out as kReportQuestStage.
namespace QuestStageWatch
{
	using Clock = StageLog::Clock;

	// RE::TESQuestEvent::Type, as sent to BSTEventSource<TESQuestEvent::Event>::Notify (+6802E0, ID 2208001).
	enum Event : std::uint8_t
	{
		kUpdateQuestActiveStatus = 0,
		kUpdateQuestEnableStatus = 1,
		kUpdateQuestStageChange = 2,
		kUpdateMiscQuestVisibility = 3,
	};

	// The scheduler. OnEvent may be called from the engine's event source; TakeDue and Settle run on the main thread.
	class Watch
	{
	public:
		static constexpr std::size_t MAX_PENDING = 4096;   // overflow asks for a full sweep instead of dropping quests
		static constexpr std::size_t MAX_PER_POLL = 256;   // distinct quests handed out in one drain

		void OnEvent(std::uint32_t a_quest, std::uint8_t a_type)
		{
			std::lock_guard lock{ mutex };
			++stats.events;
			if (a_type == kUpdateQuestStageChange) {
				++stats.stageChanges;
			}
			if (!a_quest || a_quest == 0xFFFFFFFF) {
				return;
			}
			if (queued.insert(a_quest).second) {
				if (order.size() >= MAX_PENDING) {
					// More events than one drain can hand out: drop the queue and ask for a full sweep instead, so no
					// quest's change is lost (a full sweep reads every watched quest's digest, however it changed).
					forceSweep = true;
					++stats.overflows;
					order.clear();
					queued.clear();
					return;
				}
				order.push_back(a_quest);
			}
		}

		// A load, a new session or the session's end: forget the notifications gathered before it and reconcile every
		// watched quest once. The watch holds no clock of its own: reporting is held back for the settle window by the
		// caller (QuestSync's reportFrom), and detection runs on regardless, so a load's own stage changes are seen.
		void Settle()
		{
			std::lock_guard lock{ mutex };
			forceSweep = true;
			order.clear();
			queued.clear();
			++stats.settled;
		}

		void Clear()
		{
			std::lock_guard lock{ mutex };
			forceSweep = true;
			order.clear();
			queued.clear();
		}

		// The quests to examine now, in notification order, with no repeats. a_fullSweep is set when the caller must
		// walk every watched quest instead (the first look, an overflow, or a Settle): the queue is cleared then. Every
		// event leads to at least one examination: a quest left in the queue is handed out on the next drain.
		std::vector<std::uint32_t> TakeDue(bool& a_fullSweep)
		{
			std::lock_guard lock{ mutex };
			a_fullSweep = std::exchange(forceSweep, false);
			if (a_fullSweep) {
				++stats.sweeps;
				order.clear();
				queued.clear();
				return {};
			}
			std::vector<std::uint32_t> due;
			due.reserve(std::min(order.size(), MAX_PER_POLL));
			while (!order.empty() && due.size() < MAX_PER_POLL) {
				const auto id = order.front();
				order.pop_front();
				queued.erase(id);
				due.push_back(id);
			}
			return due;
		}

		// Called when the caller did the full reconciliation sweep itself, to clear the request.
		void NoteSwept()
		{
			std::lock_guard lock{ mutex };
			forceSweep = false;
			order.clear();
			queued.clear();
		}

		// Whether anything is waiting to be examined (an event, or a requested full sweep), without taking it. The
		// caller peeks to decide whether to run its look now rather than at the next tick, and TakeDue to drain it.
		bool Pending() const
		{
			std::lock_guard lock{ mutex };
			return forceSweep || !order.empty();
		}

		struct Stats
		{
			std::uint64_t events = 0;
			std::uint64_t stageChanges = 0;
			std::uint64_t overflows = 0;
			std::uint64_t sweeps = 0;
			std::uint64_t settled = 0;
		};

		Stats Statistics() const
		{
			std::lock_guard lock{ mutex };
			return stats;
		}

	private:
		mutable std::mutex          mutex;
		std::deque<std::uint32_t>   order;
		std::unordered_set<std::uint32_t> queued;
		bool                        forceSweep = true;  // the first look is always a full baseline
		Stats                       stats{};
	};

	// Detection semantics for one game. Game provides, for a form ID:
	//   bool Loaded(std::uint32_t) const;        // the quest exists in this game now
	//   QuestStageWatch::Digest DigestOf(std::uint32_t) const;
	//   StageLog::Stages Done(std::uint32_t) const;
	//   std::uint16_t CurrentStage(std::uint32_t) const;
	//   bool Completed(std::uint32_t) const;
	// DigestOf must read the done-stage bits without building a list (StageLog::Digest), so a quest whose
	// digest did not change costs no Done() walk. Stages whose SetStage fires and whose script immediately
	// moves the quest past them are still caught, because the done bits stay set.
	template <class Game>
	class Detector
	{
	public:
		using Digest = StageLog::Digest;

		struct Seen
		{
			StageLog::Stages stages;
			Digest           digest;
		};

		struct Change
		{
			bool              firstLook = false;
			bool              completionChanged = false;
			bool              completed = false;
			bool              currentStageChanged = false;
			std::uint16_t     currentStage = 0;
			bool              stagesChanged = false;
			StageLog::Stages  fresh;  // newly done stages, with setHere already taken out
			StageLog::Stages  done;   // all stages done now, when stagesChanged
		};

		std::optional<Change> Examine(Game& a_game, std::uint32_t a_id, Clock::time_point a_now)
		{
			if (!a_game.Loaded(a_id)) {
				Forget(a_id);
				return std::nullopt;
			}
			Change out;
			const bool completed = a_game.Completed(a_id);
			const std::uint16_t current = a_game.CurrentStage(a_id);
			const auto [doneIt, firstDone] = knownDone.try_emplace(a_id, completed);
			if (!firstDone && doneIt->second != completed) {
				doneIt->second = completed;
				out.completionChanged = true;
				out.completed = completed;
			}
			const auto [stageIt, firstStage] = knownStages.try_emplace(a_id, current);
			if (!firstStage && stageIt->second != current) {
				stageIt->second = current;
				out.currentStageChanged = true;
				out.currentStage = current;
			}
			auto [seenIt, firstSeen] = doneStages.try_emplace(a_id);
			if (firstSeen) {
				seenIt->second = { a_game.Done(a_id), a_game.DigestOf(a_id) };
				out.firstLook = true;
				return out;
			}
			const auto digest = a_game.DigestOf(a_id);
			if (seenIt->second.digest == digest) {
				return out;
			}
			out.done = a_game.Done(a_id);
			out.fresh = StageLog::NewlyDone(seenIt->second.stages, out.done);
			seenIt->second.digest = digest;
			if (!out.fresh.empty()) {
				out.stagesChanged = true;
			}
			setHere.TakeOut(a_id, out.fresh, seenIt->second.stages, a_now);
			return out;
		}

		// A friend's stage set here through the console, which must not come back as this game's own progress.
		void NoteSetHere(std::uint32_t a_id, std::uint16_t a_stage, Clock::time_point a_now) { setHere.Note(a_id, a_stage, a_now); }

		void Forget(std::uint32_t a_id)
		{
			knownDone.erase(a_id);
			knownStages.erase(a_id);
			doneStages.erase(a_id);
		}

		void Clear()
		{
			knownDone.clear();
			knownStages.clear();
			doneStages.clear();
			setHere.Clear();
		}

		void ClearSetHere() { setHere.Clear(); }

		const StageLog::Stages* DoneOf(std::uint32_t a_id) const
		{
			const auto it = doneStages.find(a_id);
			return it != doneStages.end() ? &it->second.stages : nullptr;
		}

		std::uint16_t KnownCurrentStage(std::uint32_t a_id, std::uint16_t a_fallback = 0) const
		{
			const auto it = knownStages.find(a_id);
			return it != knownStages.end() ? it->second : a_fallback;
		}

		void SetKnownCurrentStage(std::uint32_t a_id, std::uint16_t a_stage) { knownStages[a_id] = a_stage; }

	private:
		std::unordered_map<std::uint32_t, bool>  knownDone;
		std::unordered_map<std::uint32_t, std::uint16_t> knownStages;
		std::unordered_map<std::uint32_t, Seen>  doneStages;
		StageLog::SetHere                        setHere;
	};
}
