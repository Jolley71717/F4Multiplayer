#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <tuple>
#include <unordered_set>
#include <string_view>
#include <utility>
#include <vector>

#include "game/LinkOutbox.h"

// Quest stages: which ones are done, and the stages from other players waiting to be set here. Kept
// free of the game so it can be tested.
namespace StageLog
{
	using Clock = std::chrono::steady_clock;
	using Stages = std::vector<std::uint16_t>;  // ascending, no repeats

	// The stages done now that were not done at the last look, ascending; a_known becomes a_now. A stage
	// is only progress once: a stage's script often sets an earlier stage too (MQ104's 17 sets 12), and
	// the next look must not count that again. A stage no longer done (its quest was reset) is forgotten.
	inline Stages NewlyDone(Stages& a_known, Stages a_now)
	{
		std::ranges::sort(a_now);
		const auto repeats = std::ranges::unique(a_now);
		a_now.erase(repeats.begin(), repeats.end());
		Stages fresh;
		std::ranges::set_difference(a_now, a_known, std::back_inserter(fresh));
		a_known = std::move(a_now);
		return fresh;
	}

	// The stages set here from a friend's that are not seen done yet. One is set through the console, which runs a moment
	// later, so a look at the quest in between reads it without the stage and NewlyDone forgets it was known; the look after
	// that finds it newly done, as if this game's own play had done it (Vault 81's 10 and 15, the rig, 2026-12-26). Kept here
	// until it reads done, whatever the looks before that read.
	class SetHere
	{
	public:
		// One that never reads done (the console refused it) is forgotten after this: done later, it is this game's own.
		static constexpr auto KEPT = std::chrono::seconds(30);

		void Note(std::uint32_t a_quest, std::uint16_t a_stage, Clock::time_point a_now) { quests[a_quest].insert_or_assign(a_stage, a_now); }

		// A look at the quest: a_fresh is what NewlyDone found, a_done all that is done. Takes the friends' out of a_fresh.
		void TakeOut(std::uint32_t a_quest, Stages& a_fresh, const Stages& a_done, Clock::time_point a_now)
		{
			const auto it = quests.find(a_quest);
			if (it == quests.end()) {
				return;
			}
			auto& stages = it->second;
			std::erase_if(stages, [&](const auto& a_entry) { return a_now - a_entry.second >= KEPT; });
			std::erase_if(a_fresh, [&](std::uint16_t a_stage) { return stages.contains(a_stage); });
			std::erase_if(stages, [&](const auto& a_entry) { return std::ranges::binary_search(a_done, a_entry.first); });
			if (stages.empty()) {
				quests.erase(it);
			}
		}

		// A load, or the session's end.
		void Clear() { quests.clear(); }

	private:
		std::map<std::uint32_t, std::map<std::uint16_t, Clock::time_point>> quests;
	};

	// What a quest's done stages come to, added up as they are read off the quest, in any order, without a list: how many
	// there are and a sum of each one's index mixed. The same stages done, the same digest; others, all but surely
	// another. A quest's stages are read out (Done) again only when it changed, not at every poll of every quest watched.
	struct Digest
	{
		std::uint32_t count = 0;
		std::uint64_t sum = 0;

		void Add(std::uint16_t a_stage)
		{
			// splitmix64's finalizer
			std::uint64_t x = a_stage + 0x9E3779B97F4A7C15ull;
			x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
			x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
			sum += x ^ (x >> 31);
			++count;
		}

		bool operator==(const Digest&) const = default;
	};

	// ---- the journal of a stage marked done without its script ----
	// A stage's log entries (the quest record's QSDT rows), as the game holds them: whether one has text for the journal
	// (CNAM), whether its conditions hold for our player here (none hold always), and whether it completes the quest and
	// names a quest to start after it (NAM0).
	struct LogItem
	{
		bool hasText = false;
		bool holds = true;
		bool completes = false;
		bool startsNext = false;
	};

	// Which of a stage's log entries go in our player's journal when the stage is marked done here without its script (a
	// companion quest's stage whose script is its owner's), by their place in a_items, in the stage's order (the last is
	// the one the Pip-Boy reads as the quest's description): those the game itself would log when it set the stage
	// (text, conditions holding), less a completing entry that names a next quest: the game's own add starts that quest
	// when it logs such an entry, and the quest a mirrored stage starts is not ours to start.
	// Every entry that holds, not only the first that does. Read in the game's code (1.11.240): the walk of a set stage's
	// entries (+683340, its loop at +6833C4 to +6833F8) runs each entry in turn (TESQuestStageItem::Run, +683860, which
	// nothing else calls) and never reads what the run returns, and each run asks its own entry's conditions and no
	// other's. So where a stage has an entry with conditions followed by one with none (in Fallout4.esm RR101's 300,
	// Inst301's 600 and InstM03's 2000; the other 90 stages with two or more texts put conditions on each), the game
	// that sets it logs both when the conditions hold, the second last and so the description, and a game that marks
	// it done must log both to read as that one does. No stage that is marked done without its script has two texts
	// today (StageRules' kEach rows: one text at most, none with conditions); the rule is here for the first that does.
	inline std::vector<std::size_t> LogPlan(std::span<const LogItem> a_items)
	{
		std::vector<std::size_t> plan;
		for (std::size_t i = 0; i < a_items.size(); ++i) {
			const auto& item = a_items[i];
			if (item.hasText && item.holds && !(item.completes && item.startsNext)) {
				plan.push_back(i);
			}
		}
		return plan;
	}

	// Adds a stage to a list (one set here from another player, so the next look doesn't report it).
	inline void Insert(Stages& a_stages, std::uint16_t a_stage)
	{
		const auto at = std::ranges::lower_bound(a_stages, a_stage);
		if (at == a_stages.end() || *at != a_stage) {
			a_stages.insert(at, a_stage);
		}
	}

	// QUEST_DATA::flags bits: the quest is running, the quest is completed.
	inline constexpr std::uint16_t QUEST_RUNNING = 0x0001;
	inline constexpr std::uint16_t QUEST_COMPLETED = 0x0002;
	inline constexpr std::uint16_t QUEST_FAILED = 0x0040;  // TESQuest's +F4, set by +66A9F0 (ID 2207729)
	inline constexpr std::uint16_t QUEST_RUN_ONCE = 0x0100;  // its record's: it starts once only (+66B440, ID 2207742)

	// A quest with nothing more to set: completed and stopped. Many quests complete at a stage and keep
	// running, with stages after it that carry the story on (MQ102 completes at 65; its 150 starts MQ103),
	// and TESQuest::SetStage only needs the running bit.
	inline bool Finished(std::uint16_t a_flags)
	{
		return (a_flags & QUEST_COMPLETED) && !(a_flags & QUEST_RUNNING);
	}

	// Whether other players' stages of a quest are set here: a quest the session shares (the story's only
	// while the host shares it), or one of a lock's (Queue::Lock), whatever the story is now. A stage set
	// here took the player's controls and only its release gives them back, so a teleport begun in a
	// session finishes after leaving it, when the story is the player's own again.
	inline bool Settable(bool a_shared, bool a_lockQuest)
	{
		return a_shared || a_lockQuest;
	}

	// Reports on their way to the server (the stages done here, the quests completed): kept while the connection is down
	// in a session, sent again after a failure noticed late, dropped playing alone (LinkOutbox::Outbox, shared with our
	// world's pickups and container moves).
	template <class Report>
	using Outbox = LinkOutbox::Outbox<Report>;

	// Stages a quest reached here shortly before the player started it (before its first objective was
	// shown). Only a started quest's stages are reported, since the game moves many quests on in the
	// background long before the player comes across them. But the stage whose script shows the first
	// objective reads done before that script has run, and the conversation that starts a quest sets
	// stages before it: Vault 81's intercom talk sets its stages, then 55 opens the vault door and shows
	// the objective. Dropped, they never reached the friends, and the vault door stayed shut in their
	// games. They are kept for WINDOW, and reported with the quest's next stages if it is started by then.
	class Unstarted
	{
	public:
		static constexpr auto WINDOW = std::chrono::seconds(60);

		void Add(std::uint32_t a_quest, const Stages& a_stages, Clock::time_point a_now)
		{
			auto& kept = quests[a_quest];
			for (const auto stage : a_stages) {
				kept.push_back({ stage, a_now });
			}
		}

		// The quest has started: the stages kept for it (those within WINDOW) and a_fresh, ascending.
		Stages Take(std::uint32_t a_quest, Stages a_fresh, Clock::time_point a_now)
		{
			const auto it = quests.find(a_quest);
			if (it == quests.end()) {
				return a_fresh;
			}
			for (const auto& kept : it->second) {
				if (a_now - kept.at < WINDOW) {
					Insert(a_fresh, kept.stage);
				}
			}
			quests.erase(it);
			return a_fresh;
		}

		// Drops what is older than WINDOW: those quests weren't started in time.
		void Expire(Clock::time_point a_now)
		{
			for (auto it = quests.begin(); it != quests.end();) {
				std::erase_if(it->second, [&](const Kept& a_kept) { return a_now - a_kept.at >= WINDOW; });
				it = it->second.empty() ? quests.erase(it) : std::next(it);
			}
		}

		void Clear() { quests.clear(); }

		[[nodiscard]] bool Has(std::uint32_t a_quest) const { return quests.contains(a_quest); }

		[[nodiscard]] std::size_t Size() const
		{
			std::size_t size = 0;
			for (const auto& [quest, kept] : quests) {
				size += kept.size();
			}
			return size;
		}

	private:
		struct Kept
		{
			std::uint16_t     stage = 0;
			Clock::time_point at{};
		};

		std::map<std::uint32_t, std::vector<Kept>> quests;
	};

	// The host's quests as the session knows them, so a quest started while hosting reaches the friends whole. The host's
	// catch-up sends every stage done of the quests started by then. One started later sent only what was done within
	// Unstarted::WINDOW before its first objective, and the friends never had the rest: Sanctuary (0005DEE4) shows its first
	// objective at 1000, long after its 100 (the settlers join the workshop) and its 230 (Preston's talk over), which its
	// people's lines ask for. They came only once the host's game loaded a save or hosted again, with the next catch-up. So
	// the first time the host's player has a quest started that the last catch-up lacked, every stage done in it goes, as that
	// next catch-up would send it. A quest its player hasn't started still isn't told of, whatever the game did in it by
	// itself: that is what WINDOW keeps out, and it is not changed. Nor is one a friend's stage started here: what the game had
	// done in it before is no part of the story the friend began.
	class HostStarts
	{
	public:
		// The host's catch-up was sent: quests not in it are named anew.
		void Begin()
		{
			known.clear();
			begun = true;
		}
		// In the catch-up, or begun by a friend.
		void Know(std::uint32_t a_quest)
		{
			if (begun) {
				known.insert(a_quest);
			}
		}
		// The host's player has it started: whether that is news since the catch-up (once a quest).
		bool News(std::uint32_t a_quest) { return begun && known.insert(a_quest).second; }
		// Not hosting any more, or our world was replaced: until the next catch-up nothing is news.
		void Clear()
		{
			known.clear();
			begun = false;
		}

	private:
		std::set<std::uint32_t> known;
		bool                    begun = false;
	};

	// A stage done here within moments of a friend's stage being set here (QuestSync's SCRIPT_REACTION_WINDOW) is either that
	// stage's script going on, which every game does by itself, or this player's own next step, which the friends must hear
	// of. Both look the same here. The friends tell them apart: the game the friend's stage came from ran its script too, and
	// reports what it set. So such a stage is held for ANSWER, and reported if nobody else had it by then. Not where the
	// friends have the quest at a stage past the one set here: their script went another way than ours, or their play went
	// on. Nor where a scene of the quest played here since: this game's copy of a scene can end long before theirs, which
	// would take them past their own. Stages done while one is held wait behind it, since a quest's go out in order.
	class QuickSteps
	{
	public:
		static constexpr auto        ANSWER = std::chrono::seconds(5);
		static constexpr std::size_t MAX_TOLD = 16384;  // stages in all, as Queue::MAX_WAITING

		enum class Drop : std::uint8_t
		{
			kTheirs,  // a friend has it too
			kScene,   // a scene of the quest played here in between
			kPast,    // the friends have the quest further on
			kStart,   // no friend's stage was set, but the quest was started here for one
		};
		// One that isn't reported after all, for the log.
		struct Dropped
		{
			std::uint16_t stage = 0;
			std::uint16_t after = 0;  // the friend's stage set here before it
			Drop          why = Drop::kTheirs;

			bool operator==(const Dropped&) const = default;
		};
		static constexpr std::string_view Why(Drop a_why)
		{
			return a_why == Drop::kTheirs ? "a friend has it too" :
			       a_why == Drop::kStart  ? "the quest was started here for a friend: taken for its start's doing" :
			       a_why == Drop::kScene  ? "a scene of the quest played here in between, which the friends' games play too: taken for its doing" :
			                                "the friends have a later stage of the quest: taken for its script's doing";
		}

		// The friends have this stage, live or in the session's list.
		void Told(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			if (tolds < MAX_TOLD && quests[a_quest].told.insert(a_stage).second) {  // past it a script's stage can go out as ours, which the server ignores
				++tolds;
			}
		}
		// A friend's stage was set here.
		void Set(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			auto& quest = quests[a_quest];
			quest.last = a_stage;
			quest.scene = false;
		}
		// A scene of the quest plays here, moments after a friend's stage was set.
		void SceneSeen(std::uint32_t a_quest) { quests[a_quest].scene = true; }

		[[nodiscard]] bool Has(std::uint32_t a_quest) const
		{
			const auto it = quests.find(a_quest);
			return it != quests.end() && !it->second.held.empty();
		}

		// a_fresh: the quest's stages done here since the last look. a_reaction: moments after a friend's. The ones to report now.
		// a_dropped: those that never will be, and why.
		[[nodiscard]] Stages Step(std::uint32_t a_quest, Stages a_fresh, bool a_reaction, Clock::time_point a_now, std::vector<Dropped>* a_dropped = nullptr)
		{
			const auto drop = [&](const Dropped& a_which) {
				if (a_dropped) {
					a_dropped->push_back(a_which);
				}
			};
			const auto it = quests.find(a_quest);
			if (it == quests.end()) {
				if (!a_reaction) {
					return a_fresh;
				}
				for (const auto stage : a_fresh) {
					drop({ stage, 0, Drop::kStart });
				}
				return {};
			}
			auto& quest = it->second;
			if (!a_reaction && quest.held.empty()) {
				return a_fresh;
			}
			for (const auto stage : a_fresh) {
				quest.held.push_back({ stage, quest.last, !a_reaction, quest.scene });
			}
			if (!a_fresh.empty() && a_reaction) {
				quest.due = a_now + ANSWER;
			}
			// One a friend has too is answered: it is the script's. With nothing else in doubt, the rest needn't wait.
			std::erase_if(quest.held, [&](const Held& a_held) {
				if (a_held.own || !quest.told.contains(a_held.stage)) {
					return false;
				}
				drop({ a_held.stage, a_held.after, Drop::kTheirs });
				return true;
			});
			const bool doubt = std::ranges::any_of(quest.held, [](const Held& a_held) { return !a_held.own; });
			if (a_reaction || (doubt && a_now < quest.due)) {
				return {};
			}
			Stages out;
			for (const auto& held : quest.held) {
				if (held.own || (!held.scene && quest.told.upper_bound(held.after) == quest.told.end())) {
					Insert(out, held.stage);
				} else {
					drop({ held.stage, held.after, held.scene ? Drop::kScene : Drop::kPast });
				}
			}
			quest.held.clear();
			return out;
		}

		void Clear()
		{
			quests.clear();
			tolds = 0;
		}

	private:
		struct Held
		{
			std::uint16_t stage = 0;
			std::uint16_t after = 0;      // the friend's stage set here before it
			bool          own = false;    // done past the moments after it: this player's, only waiting its turn
			bool          scene = false;  // a scene of the quest played here in between
		};
		struct Quest
		{
			std::set<std::uint16_t> told;
			std::vector<Held>       held;
			Clock::time_point       due{};
			std::uint16_t           last = 0;
			bool                    scene = false;
		};

		std::map<std::uint32_t, Quest> quests;
		std::size_t                    tolds = 0;
	};

	// A joiner's save can be a stage or more ahead of the session in a quest. That stays theirs, until they move the quest on:
	// their next stage then takes every friend's game past the ones between, whose scripts never run there (specs/tla's
	// QuestStage_Ahead). So the first stage a joiner reports of a quest in a session brings the ones done below it here, which
	// go out before it. The server keeps those it lacks and passes them on, and a game takes the ones it isn't past. The
	// host's need none of this: its catch-up holds them.
	class FirstReports
	{
	public:
		static constexpr std::size_t MAX_TOLD = 16384;  // stages in all, as Queue::MAX_WAITING

		// The session has this stage: a friend's report, or its list.
		void Told(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			if (told.size() < MAX_TOLD) {  // past it a stage is reported once more, which the server ignores
				told.insert({ a_quest, a_stage });
			}
		}
		// The stages to report with a_fresh, below its last, of those done here and not in the session: none after the quest's first report.
		// a_fails(stage): it fails the quest. Such a one stays ours: the session may have gone back to before it (WentBack::Failures).
		[[nodiscard]] Stages Below(std::uint32_t a_quest, const Stages& a_fresh, const Stages& a_done) { return Below(a_quest, a_fresh, a_done, [](std::uint16_t) { return false; }); }
		template <class Fails>
		[[nodiscard]] Stages Below(std::uint32_t a_quest, const Stages& a_fresh, const Stages& a_done, Fails&& a_fails)
		{
			Stages below;
			if (a_fresh.empty() || !reported.insert(a_quest).second) {
				return below;
			}
			for (const auto stage : a_done) {
				if (stage < a_fresh.back() && !std::ranges::binary_search(a_fresh, stage) && !told.contains({ a_quest, stage }) && !a_fails(stage)) {
					Insert(below, stage);
				}
			}
			return below;
		}
		void Clear()
		{
			reported.clear();
			told.clear();
		}

	private:
		std::set<std::uint32_t>                           reported;
		std::set<std::pair<std::uint32_t, std::uint16_t>> told;
	};

	// A lower stage a friend's play set after a higher one (a line, a scene or a trigger, where no stage's script says so:
	// those are StageRules::GOES_BACK and SETS_AFTER). A quest's lower stage is taken for passed here, so its script never ran
	// in the friends' games. A game reports the stages it does as it does them, and those of one look in ascending order. So a
	// live stage below one the same player already reported was done after it in their game, and belongs after it here too:
	// not passed, as long as the quest here is no further than they were then. Live only: the session's list names nobody.
	class PlayedBack
	{
	public:
		static constexpr std::size_t MAX_KEPT = 4096;  // of each: more are not remembered, and their lower stages are passed as before

		// A friend's live report, in the order they come. Player 0 is nobody: a stage a game did earlier and tells now (a host's
		// catch-up, a quest's early stages), which says nothing of the order it was played in.
		void Report(std::uint32_t a_player, std::uint32_t a_quest, std::uint16_t a_stage)
		{
			if (a_player == 0) {
				return;
			}
			const auto highest = reported.find({ a_player, a_quest });
			if (highest == reported.end()) {
				if (reported.size() < MAX_KEPT) {
					reported.emplace(std::pair{ a_player, a_quest }, a_stage);
				}
				return;
			}
			if (a_stage < highest->second) {
				if (after.size() < MAX_KEPT || after.contains({ a_quest, a_stage })) {
					after[{ a_quest, a_stage }] = highest->second;
				}
			} else {
				highest->second = a_stage;
			}
		}
		// Whether that stage comes after the ones this game has done, with the quest at a_current here.
		[[nodiscard]] bool ComesAfter(std::uint32_t a_quest, std::uint16_t a_stage, std::uint16_t a_current) const
		{
			const auto it = after.find({ a_quest, a_stage });
			return it != after.end() && a_current <= it->second;
		}
		[[nodiscard]] std::size_t Size() const { return reported.size() + after.size(); }
		void Clear()
		{
			reported.clear();
			after.clear();
		}

	private:
		std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint16_t> reported;  // (player, quest): the highest they reported live
		std::map<std::pair<std::uint32_t, std::uint16_t>, std::uint16_t> after;     // (quest, stage): the higher one they had done before it
	};

	// What a quest in this game says about the stages waiting for it.
	enum class Quest
	{
		kGone,   // nothing more to set: the quest isn't here or shared, or it is finished
		kWait,   // not yet: a loading screen, the opening, a conversation, or a quest that isn't to be started here
		kStart,  // not started here: its next stage starts it, once every stage that came before it is set
		kReady,  // a stage can be set now
	};

	// A stopped quest's stage, for StoppedAs.
	struct StoppedStage
	{
		std::uint16_t index = 0;
		bool          done = false;
		bool          shutsDown = false;       // the stage the game sets as the quest stops
		bool          completes = false;       // it has a Complete Quest log entry
		bool          completesHere = false;   // ... whose conditions hold for our player
		bool          fails = false;           // it has a Fail Quest log entry
	};

	// Whether a quest that stopped here, uncompleted, is to be completed because a friend did the stage that completes it.
	enum class Stopped
	{
		kNothing,     // the session has not told us of a completing stage this game never did
		kComplete,    // it was cut short here: complete it
		kRunsAgain,   // not run-once: a new start gives it its goals back
		kNotMain,     // not a main quest: stopped may be how it ended for this player (a faction's enemy, a job turned down)
		kOtherEnds,   // it can fail, or completes at more than one stage: what this player's end was isn't known
		kNotPast,     // this game never went past the completing stage, something else stopped it
		kConditions,  // the completing entry's conditions don't hold here
	};
	inline constexpr std::int8_t MAIN_QUEST = 1;  // QUEST_DATA::questType

	// a_missed: the stages the session told us of that were never done here (StoppedShort). Only for a quest that is shared,
	// not running, not completed and not failed.
	inline Stopped StoppedAs(const std::vector<StoppedStage>& a_stages, const std::set<std::uint16_t>& a_missed, bool a_runOnce, std::int8_t a_type)
	{
		const auto ending = std::ranges::find_if(a_stages, [&](const StoppedStage& a_stage) { return a_stage.completes && !a_stage.done && !a_stage.shutsDown && a_missed.contains(a_stage.index); });
		if (ending == a_stages.end()) {
			return Stopped::kNothing;
		}
		if (!a_runOnce) {
			return Stopped::kRunsAgain;
		}
		if (a_type != MAIN_QUEST) {
			return Stopped::kNotMain;
		}
		if (std::ranges::any_of(a_stages, [](const StoppedStage& a_stage) { return a_stage.fails; }) ||
			std::ranges::count_if(a_stages, [](const StoppedStage& a_stage) { return a_stage.completes && !a_stage.shutsDown; }) != 1) {
			return Stopped::kOtherEnds;
		}
		if (!std::ranges::any_of(a_stages, [&](const StoppedStage& a_stage) { return a_stage.done && !a_stage.shutsDown && a_stage.index > ending->index; })) {
			return Stopped::kNotPast;
		}
		return ending->completesHere ? Stopped::kComplete : Stopped::kConditions;
	}

	inline const char* Text(Stopped a_stopped)
	{
		switch (a_stopped) {
		case Stopped::kNothing:
			return "no completing stage missed";
		case Stopped::kComplete:
			return "cut short here";
		case Stopped::kRunsAgain:
			return "it can start again";
		case Stopped::kNotMain:
			return "not a main quest, so this may be how it ended for this player";
		case Stopped::kOtherEnds:
			return "it can end in more than one way";
		case Stopped::kNotPast:
			return "this game never went past the completing stage";
		case Stopped::kConditions:
			return "the completing entry's conditions don't hold here";
		}
		return "";
	}

	// Quests that ran here and were stopped before this game did all the session did, with the session's stages never done
	// here. Stopping a quest runs its last stage (Out of Time's 200 stops it, its 1000 follows), so every stage the session has
	// of it counts as passed here and none ever waits in the queue (Wait::kStopped). QuestSync's CompleteStopped looks at them.
	class StoppedShort
	{
	public:
		// A stage from the session that this quest is past here. True the first time one tells that the quest stopped short.
		bool Told(std::uint32_t a_quest, std::uint16_t a_stage, bool a_running, bool a_ranBefore, bool a_doneHere)
		{
			if (a_running || !a_ranBefore || a_doneHere) {
				return false;
			}
			const auto [it, first] = quests.try_emplace(a_quest);
			changed |= it->second.insert(a_stage).second;
			return first;
		}
		// The quests, if any were told of since the last call.
		[[nodiscard]] const std::map<std::uint32_t, std::set<std::uint16_t>>* TakeNews() { return std::exchange(changed, false) ? &quests : nullptr; }
		void Clear()
		{
			quests.clear();
			changed = false;
		}

	private:
		std::map<std::uint32_t, std::set<std::uint16_t>> quests;
		bool                                             changed = false;
	};

	// Why other players' stages of a quest wait here (kNone: they don't).
	enum class Wait
	{
		kNone,
		kLoading,     // a loading screen or the main menu: no quest script may run
		kOpening,     // a new character still in the opening
		kNotRunning,  // the quest isn't running here (out of a session, or a quest the session doesn't share)
		kNotStarted,  // the player hasn't started it here: none of its objectives has been shown (likewise)
		kBusy,        // the player is in a conversation or a scene
		kStopped,     // it ran here before and was stopped: starting it again would start it over
		kStart,       // not started here: the next of them starts it for the session, once the stages before it are set
		kScript,      // a friend's run just started here: its script is not ready for what its stages read (RadiantRules::ScriptsOwed)
	};

	// A quest with stages from other players waiting, as this game has it.
	struct QuestHere
	{
		bool inWorld = true;
		bool opening = false;
		bool running = false;
		bool started = false;  // one of its objectives has been shown
		bool busy = false;
		bool inSession = false;    // in a session, which shares this quest
		bool ranBefore = false;    // its stages done here, or it is past its first, or completed
		bool startedHere = false;  // a friend's stage started it here for this session
		bool scriptOwed = false;   // something its stages read is still to be written into its script
	};

	// Quest scripts must not run at the main menu or during a loading screen, nor stages be set in a
	// conversation or scene. Whoever moves a shared quest on in a session (the one talking to its people,
	// usually) moves everyone else along with them: a player who hasn't started it (it isn't running
	// here, or the game runs it in the background with no objective shown) has it started for the session
	// and caught up, so they see the same gates and doors open (Diamond City's, Vault 81's), the same
	// people and scenes, and their save keeps that progress. The host's game too: the one talking may be
	// a friend. Not out of a session (what the player does alone is theirs), and not a quest that ran here
	// and was stopped (failed, or stopped by its own script without completing): starting it again would
	// start it over, the stages it had done undone. The reason is logged: a friend whose quest waits
	// silently sees nothing happen.
	inline Wait WaitsFor(const QuestHere& a_quest)
	{
		if (!a_quest.inWorld) {
			return Wait::kLoading;
		}
		if (a_quest.opening) {
			return Wait::kOpening;
		}
		if (!a_quest.running || (!a_quest.started && !a_quest.startedHere)) {
			if (!a_quest.inSession) {
				return a_quest.running ? Wait::kNotStarted : Wait::kNotRunning;
			}
			if (!a_quest.running && a_quest.ranBefore) {
				return Wait::kStopped;
			}
			return a_quest.busy ? Wait::kBusy : Wait::kStart;
		}
		if (a_quest.busy) {
			return Wait::kBusy;
		}
		return a_quest.scriptOwed ? Wait::kScript : Wait::kNone;
	}

	// What became of a stage whose turn came.
	enum class Set
	{
		kSet,         // set; the next once it reads done
		kSkipped,     // dropped: it isn't to be set here
		kLater,       // not now; nothing that came after it is set either
		kQuestWaits,  // not now; its quest waits, the other quests go on
		kStartsWait,  // not now; its quest waits, and so do the quests not started here yet and the stages that set another quest's (it starts a quest: that must not run here first); the quests running here go on
	};

	// Stages from other players, set here in the order they came (the order they were done in): per
	// quest the lowest first (but one its quest has done after a higher one: Poll's After), and the next only once that one reads done here (or TIMEOUT after it was
	// set). A stage reads done before its script has run: the game hands the script to Papyrus, which
	// runs it a moment later, and a script that waits (Utility.Wait, moving the player) runs on for
	// seconds. So after a stage with such a script nothing that came after it is set for its hold time,
	// or a later stage would overtake it (MQ206's 1200 stops the quest that 1000 still needs). Several
	// quests at a time, at most MAX_PER_POLL stages per poll; a quest that can't take a stage yet holds
	// nothing up. Only setting the highest stage skipped the ones between, and with them what their
	// scripts do: MQ104's 210 starts MQ105, so a friend who only got MQ104's last stage never got MQ105,
	// and its stages waited for it forever. Scripts don't run while the game is paused (a menu, a
	// loading screen), so a paused poll moves the holds and timeouts on by the time that passed.
	//
	// A stage set here can take the player's controls away until a later stage gives them back (MQ206's
	// 500 until its 1200, StageRules::LOCKS). While it does (Lock), its quests' stages go first and
	// nothing of other quests holds them up, and if they do nothing for LOCK_TIMEOUT of play (nothing
	// being set, no script of theirs running on, the game not paused) the lock is overdue: its release
	// is to be set outright rather than leave the player unable to move.
	//
	// A quest not started here (Quest::kStart) is started with the first of its stages only once nothing
	// that came before it is still to be set or running on, and START_GRACE after the last stage set here
	// read done: a stage of another quest may start it (MQ104's 210 starts MQ105, its script a moment
	// later), and starting it as well would set its first stage twice. A quest that waits for good (one not
	// to be started here, a lock waiting for its release) holds no start up.
	//
	// A stage set to start its quest that is given up on with the quest still not started here (Quest::kStart: the
	// start didn't take) drops the rest of that quest's waiting stages (FailedStarts). Each would only try to start it
	// again and be given up on TIMEOUT later, holding up every quest that came after it: the game starts some quests
	// only where their place is loaded (Rotten Landfill's fight, DN119Fight, and Diamond City's entrance scene start
	// as their location loads), and a friend who rejoins elsewhere had six such stages tried one by one, 30 s. A
	// stage of it that comes again (the next catch-up after a load or a rejoin, or a friend's live one) tries again.
	//
	// So is a stage whose script sets a stage of another quest (StageRules::SETS_ANOTHER: Codsworth's talk in
	// Sanctuary sets Out of Time's 30): it waits until nothing that came before it is still to be set or running on.
	// Set ahead of the other quest's stages that came first, it would move that quest past them, and they would be
	// dropped as behind it, their scripts never run here: a friend's Out of Time caught up all at once lost the search
	// of Sanctuary's houses (its 32 to 40) to Codsworth's 200, which sets its 50. Not the lock's quests: nothing holds
	// them up.
	//
	// Not in a catch-up, though: the host's story comes quest by quest in the order the game holds its quests, so what came
	// first there isn't what was played first, and a setter can be the oldest of all with the stages of the quest it sets
	// still behind it. DialogueConcordArea's 5 (Out of Time's 89) and 200 (Out of Time's 200, which stops it) come before all
	// of Out of Time's: a joiner at its 25 went to 89, then to its end, 30 to 88 dropped, "Talk to Codsworth" shown for good.
	// So, however it came, a setter also waits while a stage it sets would pass stages still to be set of that quest
	// (Passes; StageTargets.h), and while it does it holds up neither the starts nor the other setters: they may be what it
	// waits for. Where only such setters are left (each would pass another's), the one that passes the fewest stages goes, the
	// oldest of those (Forced), so nothing waits for good.
	class Queue
	{
	public:
		static constexpr auto        TIMEOUT = std::chrono::seconds(5);
		static constexpr auto        MAX_HOLD = std::chrono::seconds(30);  // the longest wait in StageRules is 25 s
		static constexpr std::size_t MAX_PER_POLL = 4;
		static constexpr std::size_t MAX_WAITING = 16384;  // stages in all; more are refused
		// MQ206's teleport between its 500 and 1200 takes about 10 s, its loading screen not counted.
		static constexpr auto LOCK_TIMEOUT = std::chrono::seconds(90);
		// A script known to run still (Runs): its quest's next stage waits for its end this long at most. It may itself
		// wait for that next stage.
		static constexpr auto MAX_SCRIPT = std::chrono::seconds(60);
		static constexpr auto START_GRACE = std::chrono::seconds(2);

		struct Stage
		{
			std::uint32_t quest = 0;
			std::uint16_t stage = 0;

			bool operator==(const Stage&) const = default;
		};

		// A stage set to start its quest, given up on with the quest still not started here: the rest of the quest's
		// waiting stages were dropped.
		struct FailedStart
		{
			std::uint32_t quest = 0;
			std::uint16_t stage = 0;    // the one given up on (Poll returns it too)
			std::size_t   dropped = 0;  // the quest's other stages that were waiting

			bool operator==(const FailedStart&) const = default;
		};

		// A setter set though it passes stages still waiting, as only such setters were left.
		struct ForcedSetter
		{
			std::uint32_t quest = 0;
			std::uint16_t stage = 0;
			std::size_t   passed = 0;  // the waiting stages it passes

			bool operator==(const ForcedSetter&) const = default;
		};

		// A stage from another player. False if it is already waiting, or the queue is full.
		bool Add(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			if (count >= MAX_WAITING) {
				return false;
			}
			if (!quests[a_quest].stages.try_emplace(a_stage, next).second) {
				return false;
			}
			++next;
			++count;
			return true;
		}

		// One poll. a_game has Quest(quest) -> Quest; Settled(quest, stage): the stage needs nothing
		// more here (done, or the quest is already past it); Set(quest, stage) -> Set; Hold(quest,
		// stage) -> Clock::duration: how long its script may run on once it reads done; SetsAnother(quest, stage): its
		// script sets a stage of another quest (StageRules::SetsAnother); ForTargets(quest, stage, fn): fn(quest, stage) for
		// each stage of another quest it is known to set (StageTargets::Of).
		// After(quest, stage), if it has it: the higher stages of its quest that this one comes after (StoryRules::ComesAfter).
		// LateUntil(quest, stage), if it has it: the highest stage its quest may be at for such a one to count (StoryRules::LateUntil).
		// While one of them waits it is passed over, and not judged settled either: what shows its objective is still to come.
		// So it is while the script of one runs here (Scripted(quest, stage), whoever set it), at most MAX_SCRIPT.
		// Runs(quest, stage), if it has it: the game
		// says that the stage's script runs now (a quest mod's: how long it waits isn't known by hand); its quest's next
		// stage waits for its end, at most MAX_SCRIPT. A ready quest's
		// settled stages are dropped (AlreadyDone), and all of a quest that is gone. Returns the stages given up on:
		// set, but not done TIMEOUT later. While the game is paused nothing is set, and the time since
		// the last poll doesn't count against any hold or timeout, nor the lock's.
		template <class Game>
		std::vector<Stage> Poll(Clock::time_point a_now, Game& a_game, bool a_paused = false)
		{
			const auto sinceLast = lastPoll ? a_now - *lastPoll : Clock::duration::zero();
			lastPoll = a_now;
			failedStarts.clear();
			alreadyDone.clear();
			forced.clear();
			if (a_paused) {
				for (auto& [id, entry] : quests) {
					entry.since += sinceLast;
					entry.holdUntil += sinceLast;
					entry.scriptUntil += sinceLast;
					for (auto& [stage, since] : entry.behind) {
						since += sinceLast;
					}
				}
				lastSettled += sinceLast;
				return {};
			}
			std::vector<Stage>                                                gaveUp;
			std::vector<std::tuple<bool, std::uint64_t, std::uint32_t>>      ready;  // (not the lock's, when its first stage came, quest)
			std::uint64_t                                                     blockedFrom = NONE;  // what came from here on waits
			std::vector<std::pair<std::uint64_t, std::uint32_t>>              starts;  // quests to start here: (when their first stage came, quest)
			std::vector<std::pair<std::uint64_t, std::uint32_t>>              setters;  // ready quests whose next stage sets another's (SetsAnother)
			std::uint64_t                                                     pendingFrom = NONE;  // the first stage still to be set or running on
			for (auto it = quests.begin(); it != quests.end();) {
				const auto id = it->first;
				auto&      entry = it->second;
				const auto state = a_game.Quest(id);
				if (state == Quest::kGone) {
					count -= entry.stages.size();
					it = quests.erase(it);
					continue;
				}
				if (entry.setting) {
					if (a_game.Settled(id, entry.setting->stage)) {
						lastSettled = a_now;
						count -= entry.stages.erase(entry.setting->stage);
						entry.holdUntil = a_now + entry.setting->hold;
						entry.holdFrom = entry.setting->from;
						entry.script = entry.setting->stage;
						entry.scriptUntil = a_now + MAX_SCRIPT;
						entry.setting.reset();
					} else if (a_now - entry.since >= TIMEOUT) {
						gaveUp.push_back({ id, entry.setting->stage });
						count -= entry.stages.erase(entry.setting->stage);
						// It was to start the quest, and the quest still isn't started here: the start didn't take, and
						// the next of its stages would only try it again.
						if (entry.setting->starting && state == Quest::kStart) {
							failedStarts.push_back({ id, entry.setting->stage, entry.stages.size() });
							count -= entry.stages.size();
							entry.stages.clear();
						}
						entry.setting.reset();
					}
				}
				if (entry.script && !(a_now < entry.scriptUntil && Runs(a_game, id, *entry.script))) {
					entry.script.reset();
				}
				const bool timed = a_now < entry.holdUntil;
				const bool holding = timed || entry.script;
				if (entry.setting && entry.setting->hold > Clock::duration::zero()) {
					blockedFrom = (std::min)(blockedFrom, entry.setting->from);
				} else if (timed) {  // a script that runs on holds its own quest alone
					blockedFrom = (std::min)(blockedFrom, entry.holdFrom);
				}
				const bool goesOn = state == Quest::kReady || state == Quest::kStart;
				if (goesOn && !entry.setting) {
					count -= std::erase_if(entry.stages, [&](const auto& a_stage) {
						if (Behind(a_game, id, entry, a_stage.first, a_now) != Late::kNo || !a_game.Settled(id, a_stage.first)) {
							return false;
						}
						alreadyDone.push_back({ id, a_stage.first });
						return true;
					});
				}
				if (entry.stages.empty() && !holding) {
					it = quests.erase(it);
					continue;
				}
				std::erase_if(entry.behind, [&](const auto& a_stage) { return !entry.stages.contains(a_stage.first); });
				entry.turn = entry.setting ? std::optional{ entry.setting->stage } : Turn(a_game, id, entry, a_now);
				entry.goesOn = holding || entry.setting || (goesOn && (!entry.questWaits || entry.holdsStarts));
				const bool setter = state == Quest::kReady && !entry.setting && !holding && entry.turn && !Locks(id) && a_game.SetsAnother(id, *entry.turn);
				if (holding) {
					pendingFrom = (std::min)(pendingFrom, entry.holdFrom);
				}
				// A quest whose next stage waits counts as pending only when that stage starts a quest (Set::kStartsWait): what it
				// starts must not be started here first, nor a stage that sets another quest's overtake it.
				if (!setter && entry.turn && (entry.setting || (goesOn && (!entry.questWaits || entry.holdsStarts)))) {
					pendingFrom = (std::min)(pendingFrom, First(entry));
				}
				if (goesOn && !entry.setting && !holding && entry.turn) {
					if (setter) {
						setters.emplace_back(First(entry), id);
					} else if (state == Quest::kReady) {
						ready.emplace_back(!Locks(id), First(entry), id);
					} else {
						starts.emplace_back(First(entry), id);
					}
				}
				++it;
			}

			// The setters once every quest's stages are known: one that passes none counts among what is pending (unless its
			// quest waits, as above), one that passes some waits for them.
			std::vector<std::tuple<std::size_t, std::uint64_t, std::uint32_t>> passing;  // (stages passed, when its first stage came, quest)
			std::erase_if(setters, [&](const auto& a_setter) {
				const auto& [from, id] = a_setter;
				const auto& entry = quests.at(id);
				if (Passes(a_game, id, *entry.turn, true)) {
					// Its own stages it sets itself aren't lost to it: were every quest left to wait on another, that says which can go.
					passing.emplace_back(Passes(a_game, id, *entry.turn, false), from, id);
					return true;
				}
				if (entry.goesOn) {
					pendingFrom = (std::min)(pendingFrom, from);
				}
				return false;
			});
			if (pendingFrom == NONE && !passing.empty()) {
				const auto [passed, from, id] = std::ranges::min(passing);
				setters.emplace_back(from, id);
				if (passed) {
					forced.push_back({ id, *quests.at(id).turn, passed });
				}
			}

			for (const auto& [from, id] : starts) {
				if (from <= pendingFrom && a_now - lastSettled >= START_GRACE) {
					ready.emplace_back(!Locks(id), from, id);
				}
			}
			// pendingFrom counts the quest's own stages too: it goes once its oldest is the oldest of them all.
			for (const auto& [from, id] : setters) {
				if (from <= pendingFrom) {
					ready.emplace_back(true, from, id);
				}
			}

			std::ranges::sort(ready);
			std::size_t set = 0;
			for (const auto& [other, from, id] : ready) {
				// The lock's quests come first, and nothing of another quest holds them up: the player can't
				// move until its release is set (a combat hold of a quest that came before it, say).
				if ((other && from >= blockedFrom) || set >= MAX_PER_POLL) {
					break;
				}
				auto&      entry = quests.at(id);
				const auto stage = *entry.turn;
				const auto verdict = a_game.Set(id, stage);
				entry.questWaits = verdict == Set::kQuestWaits || verdict == Set::kStartsWait;
				entry.holdsStarts = verdict == Set::kStartsWait;
				switch (verdict) {
				case Set::kSet:
					{
						const auto hold = (std::min)(Clock::duration(a_game.Hold(id, stage)), Clock::duration(MAX_HOLD));
						const bool starting = std::ranges::any_of(starts, [&](const auto& a_start) { return a_start.second == id; });
						entry.setting = InFlight{ stage, from, hold, starting };
						entry.since = a_now;
						++set;
						if (hold > Clock::duration::zero()) {
							blockedFrom = (std::min)(blockedFrom, from);
						}
						break;
					}
				case Set::kSkipped:
					entry.stages.erase(stage);
					--count;
					break;
				case Set::kLater:
					blockedFrom = (std::min)(blockedFrom, from);  // a lock's stage, sorted first, can have come after a hold that still runs
					break;
				case Set::kQuestWaits:
				case Set::kStartsWait:
					break;
				}
			}
			std::erase_if(quests, [&](const auto& a_entry) { return a_entry.second.stages.empty() && a_now >= a_entry.second.holdUntil && !a_entry.second.script; });

			// The lock's time runs only while nothing of its quests is being set or running on.
			if (lock) {
				const bool trying = std::ranges::any_of(quests, [&](const auto& a_entry) {
					return Locks(a_entry.first) && (a_entry.second.setting || a_now < a_entry.second.holdUntil || a_entry.second.script);
				});
				lock->idle = trying ? Clock::duration::zero() : lock->idle + sinceLast;
			}
			return gaveUp;
		}

		// A stage of a_quest set here took the player's controls away; a stage of a_release gives them
		// back. Until Unlock.
		void Lock(std::uint32_t a_quest, std::uint32_t a_release) { lock = LockState{ a_quest, a_release }; }

		void Unlock() { lock.reset(); }

		// The lock's quests have done nothing for LOCK_TIMEOUT of play: set its release outright.
		[[nodiscard]] bool LockOverdue() const { return lock && lock->idle >= LOCK_TIMEOUT; }

		// The stages waiting for a quest, ascending (the one being set included).
		[[nodiscard]] Stages Waiting(std::uint32_t a_quest) const
		{
			Stages     stages;
			const auto it = quests.find(a_quest);
			if (it != quests.end()) {
				for (const auto& stage : it->second.stages) {
					stages.push_back(stage.first);
				}
			}
			return stages;
		}

		[[nodiscard]] bool Contains(std::uint32_t a_quest) const
		{
			const auto it = quests.find(a_quest);
			return it != quests.end() && !it->second.stages.empty();
		}

		[[nodiscard]] bool Contains(std::uint32_t a_quest, std::uint16_t a_stage) const
		{
			const auto it = quests.find(a_quest);
			return it != quests.end() && it->second.stages.contains(a_stage);
		}

		[[nodiscard]] std::size_t Size() const { return count; }

		// The quests with stages waiting, by form id.
		[[nodiscard]] std::vector<std::uint32_t> Quests() const
		{
			std::vector<std::uint32_t> ids;
			for (const auto& [id, entry] : quests) {
				if (!entry.stages.empty()) {
					ids.push_back(id);
				}
			}
			return ids;
		}

		// The starts given up on at the last poll, the rest of their quests' stages dropped (FailedStart).
		[[nodiscard]] const std::vector<FailedStart>& FailedStarts() const { return failedStarts; }

		// The stages dropped at the last poll because they read done here before their turn came, ascending per quest: a
		// stage set before them did them (Out of Time's catch-up starts the Museum of Freedom at its 1 and When Freedom
		// Calls at its 20), or the player did. Not the one being set, which reads done as it should.
		[[nodiscard]] const std::vector<Stage>& AlreadyDone() const { return alreadyDone; }

		// The setter let through at the last poll though it passes stages still waiting (Forced): at most one.
		[[nodiscard]] const std::vector<ForcedSetter>& Forced() const { return forced; }

		// Stages set and not yet done.
		[[nodiscard]] std::size_t Setting() const
		{
			return static_cast<std::size_t>(std::ranges::count_if(quests, [](const auto& a_entry) { return a_entry.second.setting.has_value(); }));
		}

		void Clear()
		{
			quests.clear();
			count = 0;
			lock.reset();
		}

		// Drops every quest but these (the one whose stage took the player's controls, and the one
		// whose stage gives them back).
		void Keep(std::initializer_list<std::uint32_t> a_quests)
		{
			for (auto it = quests.begin(); it != quests.end();) {
				if (std::ranges::find(a_quests, it->first) == a_quests.end()) {
					count -= it->second.stages.size();
					it = quests.erase(it);
				} else {
					++it;
				}
			}
		}

	private:
		static constexpr std::uint64_t NONE = (std::numeric_limits<std::uint64_t>::max)();

		struct InFlight
		{
			std::uint16_t   stage = 0;
			std::uint64_t   from = 0;  // its quest's place in the order when it was set
			Clock::duration hold{};
			bool            starting = false;  // set to start its quest (Quest::kStart)
		};

		struct Entry
		{
			std::map<std::uint16_t, std::uint64_t> stages;  // stage -> when it came (a count)
			std::optional<InFlight>                setting;  // set, waiting for it to read done
			Clock::time_point                      since{};
			Clock::time_point                      holdUntil{};  // the last stage's script may still be running
			std::uint64_t                          holdFrom = 0;
			std::optional<std::uint16_t>           script;  // the last stage, while the game says its script runs (Runs)
			Clock::time_point                      scriptUntil{};
			bool                                   questWaits = false;   // its next stage waited at its last turn (Set::kQuestWaits, kStartsWait)
			bool                                   holdsStarts = false;  // ... and holds the starts and the setters behind it (Set::kStartsWait)
			std::optional<std::uint16_t>           turn;    // whose turn it is, or which is being set (at the last poll); none: all wait for a script
			std::map<std::uint16_t, Clock::time_point> behind;  // a stage that waits only for the script of one it comes after: since when
			bool                                   goesOn = false;       // its stages are being set, or can be (at the last poll)
		};

		struct LockState
		{
			std::uint32_t   quest = 0;
			std::uint32_t   release = 0;
			Clock::duration idle{};  // play since a stage of its quests was last being set or running on
		};

		template <class Game>
		static bool Runs(Game& a_game, std::uint32_t a_quest, std::uint16_t a_stage)
		{
			if constexpr (requires { a_game.Runs(a_quest, a_stage); }) {
				return a_game.Runs(a_quest, a_stage);
			} else {
				return false;
			}
		}

		// Whether a stage waiting here comes after another (Poll's After): one that waits too, or whose script still runs.
		enum class Late : std::uint8_t
		{
			kNo,
			kWaits,
			kRuns,
		};
		template <class Game>
		static Late Behind(Game& a_game, std::uint32_t a_quest, Entry& a_entry, std::uint16_t a_stage, Clock::time_point a_now)
		{
			if constexpr (requires { a_game.After(a_quest, a_stage); }) {
				const auto after = a_game.After(a_quest, a_stage);
				if (std::ranges::any_of(after, [&](std::uint16_t s) { return a_entry.stages.contains(s); })) {
					return Late::kWaits;
				}
				if (std::ranges::any_of(after, [&](std::uint16_t s) { return a_entry.script == s || a_game.Scripted(a_quest, s); })) {
					return a_now - a_entry.behind.try_emplace(a_stage, a_now).first->second < MAX_SCRIPT ? Late::kRuns : Late::kNo;
				}
				a_entry.behind.erase(a_stage);
			}
			return Late::kNo;
		}
		// The lowest that comes after none still to come. Where each comes after another that waits, the lowest of them all. While
		// one waits for a script (its own MAX_SCRIPT at most, Behind), none above the highest stage the quest may be at for it to
		// count (Poll's LateUntil): past that it would be dropped, and its objective stay open for good.
		template <class Game>
		static std::optional<std::uint16_t> Turn(Game& a_game, std::uint32_t a_quest, Entry& a_entry, Clock::time_point a_now)
		{
			std::optional<std::uint16_t> lowest;
			bool                         runs = false;
			auto                         until = (std::numeric_limits<std::uint16_t>::max)();
			for (const auto& waiting : a_entry.stages) {
				const auto late = Behind(a_game, a_quest, a_entry, waiting.first, a_now);
				if (late == Late::kNo) {
					return runs && waiting.first > until ? std::nullopt : std::optional{ waiting.first };
				}
				runs = runs || late == Late::kRuns;
				if constexpr (requires { a_game.LateUntil(a_quest, waiting.first); }) {
					until = (std::min)(until, a_game.LateUntil(a_quest, waiting.first).value_or(until));
				}
				lowest = lowest ? lowest : waiting.first;
			}
			return runs ? std::nullopt : lowest;
		}

		[[nodiscard]] bool Locks(std::uint32_t a_quest) const { return lock && (a_quest == lock->quest || a_quest == lock->release); }

		// How many waiting stages the other quests' stages that a_stage sets would pass: for each of them not settled here, its
		// quest's waiting stages below it (that quest's stages only move forward), and one more for a script of that quest's
		// that still runs. On through what those stages set in turn. Not its own quest's (waiting would bring none of them),
		// nor those of a quest that takes none now, which may wait for good (one stopped here, one held back at its turn).
		// With a_all, those a_stage sets itself too: they are best taken at their own turn first, while they can be. Without,
		// only the ones that would be lost: BoS203's (0009FF4E) 0 sets both BoS202's (000537FF) 255 and 300, so its 255 isn't
		// lost to the 300, while the 255 set first takes BoS203 to 10, past that 0.
		template <class Game>
		std::size_t Passes(Game& a_game, std::uint32_t a_quest, std::uint16_t a_stage, bool a_all) const
		{
			std::set<std::pair<std::uint32_t, std::uint16_t>>    seen{ { a_quest, a_stage } };
			std::vector<std::pair<std::uint32_t, std::uint16_t>> reached;  // what it sets, directly or not, that isn't done here
			std::vector<std::pair<std::uint32_t, std::uint16_t>> todo{ { a_quest, a_stage } };
			while (!todo.empty()) {
				const auto [from, stage] = todo.back();
				todo.pop_back();
				a_game.ForTargets(from, stage, [&](std::uint32_t a_to, std::uint16_t a_toStage) {
					if (a_to != a_quest && seen.emplace(a_to, a_toStage).second && !a_game.Settled(a_to, a_toStage)) {
						todo.emplace_back(a_to, a_toStage);
						reached.emplace_back(a_to, a_toStage);
					}
				});
			}
			std::set<std::pair<std::uint32_t, std::uint16_t>> passed;
			std::size_t                                       running = 0;
			for (const auto& [to, toStage] : reached) {
				const auto it = quests.find(to);
				if (it == quests.end() || !it->second.goesOn) {
					continue;
				}
				for (const auto& waiting : it->second.stages) {
					if (waiting.first >= toStage) {
						break;
					}
					if (a_all || !seen.contains({ to, waiting.first })) {
						passed.emplace(to, waiting.first);
					}
				}
				running += lastPoll && *lastPoll < it->second.holdUntil ? 1 : 0;
			}
			return passed.size() + running;
		}

		// A quest's place in the order: when the first of its waiting stages came.
		static std::uint64_t First(const Entry& a_entry)
		{
			std::uint64_t first = NONE;
			for (const auto& stage : a_entry.stages) {
				first = (std::min)(first, stage.second);
			}
			return first;
		}

		std::map<std::uint32_t, Entry>   quests;
		std::size_t                      count = 0;
		std::uint64_t                    next = 0;
		std::optional<Clock::time_point> lastPoll;
		std::optional<LockState>         lock;
		Clock::time_point                lastSettled{};  // when a stage set here last read done
		std::vector<FailedStart>         failedStarts;   // at the last poll
		std::vector<Stage>               alreadyDone;    // at the last poll
		std::vector<ForcedSetter>        forced;         // at the last poll
	};
}
