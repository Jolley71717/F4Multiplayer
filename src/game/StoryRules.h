#pragma once

#include "StoryWire.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

// How a friend's game takes the stories of quest mods (docs/MOD-QUEST-SHARING.md), free of the game: when a planned stage is
// set (Judge), and when a player goes along with a move that a scene or a line of such a story made (Followed), with what
// the doer's game says of its own (Own). The quests with hand rows never come here: they keep StageRules::Judge.
//
// The rule that differs from the hand rows': a move is never skipped. A mission that takes one player out of a place takes
// everyone on it, however far they are and whatever they are doing. What is in the way is waited for, and they are told.
namespace StoryRules
{
	using Clock = std::chrono::steady_clock;
	using std::chrono::seconds;

	inline constexpr seconds WARN_NEAR{ 3 };         // beside the doer, who sees it coming
	inline constexpr seconds WARNING_COVERS{ 60 };   // one warning is enough for the moves that follow it this soon
	inline constexpr seconds LANDS_WITHIN{ 180 };    // of play, for a move begun: past it the doer went nowhere we know
	inline constexpr seconds SAME_SOURCE{ 90 };      // the same scene or line in both games this close is one move
	inline constexpr seconds MAX_WAITS{ 25 };        // a stage's script runs on this long at most (as StageRules' longest)

	// Why a player can't be moved now. The first that holds is the one they are told.
	enum class Hold : std::uint8_t
	{
		kNone,
		kOpening,     // Vault 111: the friend's place isn't in this world yet
		kLoading,
		kDown,        // down, or dead and not back yet
		kMemory,      // it would leave behind what the memory took
		kTalking,     // a conversation or a scene of their own
		kFlying,      // aboard a vertibird in the air that another quest flies: nobody is taken out of one there
		kSeated,      // in furniture, or getting into power armor or out of it: moved out of it, they can be left stuck in its pose
		kMenu,        // a menu or the pause: no script runs
	};

	// A list for a message: its first three, and how many more.
	inline std::string Named(const std::vector<std::string>& a_names)
	{
		std::string text;
		for (std::size_t k = 0; k < a_names.size() && k < 3; ++k) {
			text += (k ? ", " : "") + a_names[k];
		}
		return a_names.size() > 3 ? text + std::format(" +{}", a_names.size() - 3) : text;
	}

	// Which of the plan's quests this game can't share: one whose files differ here (a_same says no), and one a stage of which
	// starts or sets such a quest, or it would set off here what the others don't have. No further: the quest before that one
	// goes on as the others' does, and only its successor is each player's own.
	template <class Same>
	std::map<std::uint32_t, std::uint32_t> LeftOutHere(std::span<const Protocol::StoryQuest* const> a_plan, Same&& a_same)
	{
		std::map<std::uint32_t, std::uint32_t> out;  // the quest -> the one it is left out for: itself, or the one it starts
		for (const auto* quest : a_plan) {
			if (!a_same(*quest)) {
				out.emplace(quest->quest, quest->quest);
			}
		}
		const auto differ = out;
		for (const auto* quest : a_plan) {
			for (const auto other : quest->starts) {
				if (differ.contains(other)) {
					out.emplace(quest->quest, other);
				}
			}
		}
		return out;
	}

	constexpr std::string_view HoldText(Hold a_hold)
	{
		switch (a_hold) {
		case Hold::kOpening:
			return "story.wait_opening";
		case Hold::kDown:
			return "story.wait_down";
		case Hold::kMemory:
			return "story.wait_memory";
		case Hold::kTalking:
			return "story.wait_talking";
		case Hold::kFlying:
			return "story.wait_flying";
		case Hold::kMenu:
			return "story.wait_menu";
		case Hold::kSeated:
			return "story.wait_seated";
		default:
			return {};  // a loading screen says so itself
		}
	}

	struct Here
	{
		bool opening = false;
		bool loading = false;
		bool down = false;
		bool memory = false;
		bool talking = false;  // the conversation menu is open
		bool flies = false;    // on another quest's flight (RideRules::OthersFlight), for as long as it lasts
		bool scene = false;    // in a scene of another quest
		bool hangs = false;    // ... that stands still (SceneHang.h), and so holds nothing by itself
		bool seated = false;
		bool menu = false;
	};

	// A fight and Survival don't hold a mission's move.
	constexpr Hold HoldOf(const Here& a_here)
	{
		// clang-format off
		return a_here.opening                ? Hold::kOpening
		     : a_here.loading                ? Hold::kLoading
		     : a_here.down                   ? Hold::kDown
		     : a_here.memory                 ? Hold::kMemory
		     : a_here.talking                ? Hold::kTalking
		     : a_here.flies                  ? Hold::kFlying  // before the flight's own scene: what they wait for is the ride's end
		     : a_here.scene && !a_here.hangs ? Hold::kTalking
		     : a_here.seated                 ? Hold::kSeated
		     : a_here.menu                   ? Hold::kMenu
		                                     : Hold::kNone;
		// clang-format on
	}

	// Whose game makes the session's plan: the host's, or where none hosts the one the server asked, until another plan comes.
	class Maker
	{
	public:
		// The server's question. False: there is a host, and it is them.
		bool Asked(bool a_hosting)
		{
			if (a_hosting) {
				return false;
			}
			_asked = true;
			_sent = false;
			return true;
		}
		// A plan comes from the server, which sends nobody their own as they make it. So one we were asked for, and took too long
		// over, wasn't taken: from here on this game goes by the other's like everyone. False: ours is the host's.
		bool Hears(bool a_hosting)
		{
			if (!a_hosting) {
				_asked = false;
			}
			return !a_hosting;
		}
		bool Makes() const { return _asked; }
		bool Sent() const { return _sent; }
		void Send() { _sent = true; }

	private:
		bool _asked = false, _sent = false;
	};

	// A seat holds a move for a while only: the mission's own (a vertibird's) is left only by the move.
	class Seat
	{
	public:
		static constexpr seconds HOLDS{ 30 };
		static constexpr seconds FORGOTTEN{ 5 };  // not asked for this long: another sitting

		bool Holds(bool a_seated, Clock::time_point a_now)
		{
			if (!a_seated || a_now - _asked > FORGOTTEN) {
				_since = a_now;
			}
			_asked = a_now;
			return a_seated && a_now - _since < HOLDS;
		}

	private:
		Clock::time_point _since{}, _asked{};
	};

	// ---- a stage lower than the one the quest is at -------------------------------------------------------------------

	// What becomes of a friend's stage that is lower than this game's own by number. News only where the plan has a goal of it
	// (StoryGoal) that is open here; whoever did it, and whether live or caught up on.
	enum class Lower : std::uint8_t
	{
		kCounted,     // news: one of several goals of one count or check, open here
		kHarmless,    // news: its objective is open here, and its script does no harm late
		kOwnOrder,    // news: its objective is open here, and the quest shows it only at a higher stage, so it comes late in every game
		kClosed,      // passed: this game settled that goal of a count its own way, even if the friend did it after a higher stage
		kPassed,      // passed: a stage that does no harm late, its objective not open here
		kNoGoal,      // passed: no goal the plan could tell, or one whose script may take something, move somebody or end the quest
		kNotRunning,  // passed: the quest doesn't run here
	};

	inline bool IsNews(Lower a_lower) { return a_lower == Lower::kCounted || a_lower == Lower::kHarmless || a_lower == Lower::kOwnOrder; }

	inline std::string_view Why(Lower a_lower)
	{
		switch (a_lower) {
		case Lower::kCounted:
			return "one of several goals that can be done in any order, and open here";
		case Lower::kHarmless:
			return "its objective is open here, and its script does no harm late";
		case Lower::kOwnOrder:
			return "its objective is open here, and the quest itself shows it only after a higher stage";
		case Lower::kClosed:
			return "its goal is settled here already";
		case Lower::kPassed:
			return "its objective isn't open here";
		case Lower::kNoGoal:
			return "no goal of its own is known, or its script may do harm late";
		case Lower::kNotRunning:
			return "the quest doesn't run here";
		}
		return "";
	}

	// a_current: the stage the quest is at here. a_state(objective): its state here (0 not shown, 1 shown, above that done or
	// failed); a_done(stage): done here. A goal with no objective of its own is open until the stage all of them lead to is done,
	// or the quest is past that by another way.
	template <class State, class Done>
	Lower JudgeLower(const Protocol::StoryQuest& a_quest, std::uint16_t a_stage, bool a_running, std::uint16_t a_current, State&& a_state, Done&& a_done)
	{
		if (!a_running) {
			return Lower::kNotRunning;
		}
		auto passed = Lower::kNoGoal;
		for (const auto& goal : std::ranges::equal_range(a_quest.goals, a_stage, {}, &Protocol::StoryGoal::stage)) {
			const auto state = goal.objective == Protocol::StoryGoal::kNone ? (a_done(goal.next) || a_current >= goal.next ? 2 : 1) : static_cast<int>(a_state(goal.objective));
			const bool ownOrder = goal.objective != Protocol::StoryGoal::kNone && goal.next != Protocol::StoryGoal::kNone;
			if (state == 1 && ownOrder) {
				if (a_current <= goal.next) {
					return Lower::kOwnOrder;
				}
				passed = Lower::kPassed;  // further on than its own order ever has it
				continue;
			}
			if (state == 1) {
				return goal.counted ? Lower::kCounted : Lower::kHarmless;
			}
			passed = goal.counted && state > 1 ? Lower::kClosed : Lower::kPassed;
		}
		return passed;
	}

	// The stages a goal late by its quest's own order comes after (StoryGoal::after): none for any other stage. While one of
	// them waits here or its script runs, the goal waits too, though its number is the lowest (StageLog::Queue).
	inline std::vector<std::uint16_t> ComesAfter(const Protocol::StoryQuest& a_quest, std::uint16_t a_stage)
	{
		std::vector<std::uint16_t> after;
		for (const auto& goal : std::ranges::equal_range(a_quest.goals, a_stage, {}, &Protocol::StoryGoal::stage)) {
			for (const auto stage : goal.after) {
				if (const auto at = std::ranges::lower_bound(after, stage); at == after.end() || *at != stage) {
					after.insert(at, stage);
				}
			}
		}
		return after;
	}

	// The highest stage its quest may be at for such a goal to count (StoryGoal::next), of all the objectives it closes. None for
	// any other stage. While the goal waits for a script no stage above it is set (StageLog::Queue).
	inline std::optional<std::uint16_t> LateUntil(const Protocol::StoryQuest& a_quest, std::uint16_t a_stage)
	{
		std::optional<std::uint16_t> until;
		for (const auto& goal : std::ranges::equal_range(a_quest.goals, a_stage, {}, &Protocol::StoryGoal::stage)) {
			if (!goal.after.empty()) {
				until = (std::max)(until.value_or(0), goal.next);
			}
		}
		return until;
	}

	// Whether a friend's lower stage is set for having been played after a higher one, by the order they reported them
	// (StageLog::PlayedBack). a_story: the verdict above for a mod's story, which goes by that alone: a friend who loads an older
	// save plays its lower stages again, and nobody has looked at those as at the game's own quests. a_closedGoal: one of the
	// game's own quests' goals that is closed here (StageRules::IsClosedGoal).
	inline bool TakesPlayedBack(std::optional<Lower> a_story, bool a_playedAfter, bool a_closedGoal)
	{
		return !a_story && a_playedAfter && !a_closedGoal;
	}

	// ---- a stage -----------------------------------------------------------------------------------------------------

	// A stage with the start-up stages the game runs first when it starts the quest: the stricter of them.
	inline std::optional<Protocol::StoryStage> CareOf(const Protocol::StoryQuest& a_quest, std::uint16_t a_stage, std::span<const std::uint16_t> a_startUps = {})
	{
		using Protocol::StoryStage;
		std::optional<StoryStage> care;
		const auto                add = [&](std::uint16_t a_which, bool a_own) {
			const auto it = std::ranges::lower_bound(a_quest.stages, a_which, {}, &StoryStage::stage);
			if (it == a_quest.stages.end() || it->stage != a_which) {
				return;
			}
			// what a rules file says of a start-up stage alone (doer, own choice), and that one's being the host's (hostsBench),
			// says nothing of the stage that starts the quest
			const auto flags = a_own ? it->flags : static_cast<std::uint8_t>(it->flags & ~(StoryStage::kOnlyDoer | StoryStage::kOwnChoice));
			if (!care) {
				care = *it;
				care->stage = a_stage;
				care->flags = flags;
				if (!a_own) {
					care->hostsBench = false;
					care->objectives.clear();
				}
				return;
			}
			care->flags |= flags;
			care->warn = (std::max)(care->warn, it->warn);
			care->waits = (std::max)(care->waits, it->waits);
			for (const auto f : it->factions) {
				if (!std::ranges::contains(care->factions, f)) {
					care->factions.push_back(f);
				}
			}
		};
		add(a_stage, true);
		for (const auto s : a_startUps) {
			if (s != a_stage) {
				add(s, false);
			}
		}
		if ((a_quest.flags & Protocol::StoryQuest::kOwn) != 0 && !std::ranges::binary_search(a_quest.stages, a_stage, {}, &StoryStage::stage)) {
			if (!care) {
				care = StoryStage{ .stage = a_stage };
			}
			care->flags |= StoryStage::kOwnChoice;
		}
		return care;
	}

	constexpr Clock::duration RunsOn(const Protocol::StoryStage& a_stage)
	{
		return (std::min)(Clock::duration{ std::chrono::milliseconds{ a_stage.waits * 100 } }, Clock::duration{ MAX_WAITS });
	}

	// How it stands with the doer of a stage that moves the players (StageMoves.h).
	enum class DoersMove : std::uint8_t
	{
		kUnknown,  // they are on their way, or nothing was said: as the stage itself says
		kRuns,     // their script goes on and hasn't moved them yet
		kStayed,   // it ended without a move, or they left, loaded a save, or died and came back elsewhere
	};

	struct Situation
	{
		bool otherHosts = false;  // another player's game hosts: not ours, and not a dedicated server, where nobody's does
		bool                           live = false;         // as the doer did it just now, not caught up
		bool                           nearDoer = false;
		bool                           factionNear = false;  // of the factions it turns on this player
		Hold                           hold = Hold::kNone;
		std::optional<Clock::duration> warned;               // since the last warning, of WARNING_COVERS
		bool                           callsLeftOut = false; // the script's calls that move or bind the player can be left out here
		DoersMove                      doer = DoersMove::kUnknown;
	};

	// Friends' stages that came live. One of a story that still waits to be set here stays so for as long as it waits, and says
	// who did it: a move held past the time a stage counts as just done would be taken for one caught up, and never made.
	class LiveStages
	{
	public:
		struct Live
		{
			Clock::time_point at{};
			std::uint32_t     playerId = 0;  // who did it (0: not known)
		};

		void Came(std::uint64_t a_key, std::uint32_t a_playerId, Clock::time_point a_now) { stages[a_key] = { a_now, a_playerId }; }
		const Live* Find(std::uint64_t a_key) const
		{
			const auto it = stages.find(a_key);
			return it != stages.end() ? &it->second : nullptr;
		}

		// Each poll, before any stage is judged. a_storyWaits(key): the stage is a story's and is still to be set here.
		template <class Waits>
		void Age(Clock::time_point a_now, Clock::duration a_liveFor, Waits&& a_storyWaits)
		{
			std::erase_if(stages, [&](const auto& s) { return a_now - s.second.at >= a_liveFor && !a_storyWaits(s.first); });
		}
		void Clear() { stages.clear(); }

	private:
		std::map<std::uint64_t, Live> stages;
	};

	enum class Verdict : std::uint8_t
	{
		kSet,         // with its script
		kSetStaying,  // with its script, but its calls that move the player or take their controls or screen are left out
		kWarn,        // say it, and judge again
		kWaits,       // its quest waits
		kHostileWaits,
		kDoerWaits,   // the doer's own move is still to come
		kMark,        // done without its script
		kHostsBench,  // the same, with its log entries and objectives: its script is the host's game's (StoryStage::hostsBench)
		kOwn,         // never set here
	};

	// The stages that move the players and wait here, in the order they came: one with a shorter warning, or one that isn't in
	// anybody's way, doesn't go before an earlier one that only waits for its warning to run out. One that is held by something else
	// lets the later ones by: they may be what ends it (a scene of theirs).
	class Turns
	{
	public:
		struct Turned
		{
			Verdict verdict = Verdict::kSet;
			bool    turnWaits = false;  // it could be set, but an earlier one goes first
			bool    leaves = false;     // it is set with its move: only now does the player leave the scene they are in (SceneHang.h)
		};

		// StoryRules::Judge, and the stage's turn among those that move the players.
		Turned Judge(std::uint64_t a_key, const Protocol::StoryStage& a_stage, const Situation& a_now, Clock::time_point a_at);

		static constexpr seconds GAP{ 2 };        // after one went: its script has to make its move, and the load it leads to holds the next
		static constexpr seconds FORGOTTEN{ 3 };  // not judged for this long: no longer waiting

		// It was judged, and waits. a_held: for something in the way, not for its warning.
		void Waits(std::uint64_t a_key, bool a_held, Clock::time_point a_now)
		{
			Forget(a_now);
			const auto it = std::ranges::find(_waiting, a_key, &Waiting::key);
			if (it == _waiting.end()) {
				_waiting.push_back({ a_key, a_held, a_now });
			} else {
				it->held = a_held;
				it->asked = a_now;
			}
		}
		bool Due(std::uint64_t a_key, Clock::time_point a_now)
		{
			Forget(a_now);
			if (_went && a_now - *_went < GAP) {
				return false;
			}
			const auto it = std::ranges::find(_waiting, a_key, &Waiting::key);
			return std::ranges::none_of(_waiting.begin(), it, [](const Waiting& w) { return !w.held; });
		}
		void Went(std::uint64_t a_key, Clock::time_point a_now)
		{
			std::erase_if(_waiting, [&](const Waiting& w) { return w.key == a_key; });
			_went = a_now;
		}
		void Clear() { *this = {}; }

	private:
		struct Waiting
		{
			std::uint64_t     key = 0;
			bool              held = false;
			Clock::time_point asked{};
		};

		void Forget(Clock::time_point a_now)
		{
			std::erase_if(_waiting, [&](const Waiting& w) { return a_now - w.asked >= FORGOTTEN; });
		}

		std::vector<Waiting>             _waiting;
		std::optional<Clock::time_point> _went;
	};

	// The quests with a stage that couldn't be read in full, set here in a catch-up: told in one line for all of it, once no new
	// one has come for a while. The log names each stage.
	class Unread
	{
	public:
		static constexpr seconds QUIET{ 20 };
		static constexpr seconds LONGEST{ 300 };  // a catch-up that waits for something goes on for as long as it likes

		void Add(std::uint32_t a_quest, Clock::time_point a_now)
		{
			if (!told && quests.insert(a_quest).second) {
				last = a_now;
				first = first.value_or(a_now);
			}
		}

		// a_waiting: stages of the catch-up are still to be set here. How many quests to tell of now, once.
		std::optional<std::size_t> Due(bool a_waiting, Clock::time_point a_now)
		{
			if (told || !first || a_now - last < QUIET || (a_waiting && a_now - *first < LONGEST)) {
				return std::nullopt;
			}
			told = true;
			return quests.size();
		}
		void Clear() { *this = {}; }

	private:
		std::set<std::uint32_t>          quests;
		std::optional<Clock::time_point> first;
		Clock::time_point                last{};
		bool                             told = false;
	};

	inline Clock::duration WarningFor(const Protocol::StoryStage& a_stage, bool a_nearDoer)
	{
		const Clock::duration full = seconds{ a_stage.warn };
		return a_nearDoer ? (std::min)(full, Clock::duration{ WARN_NEAR }) : full;
	}

	inline Verdict Judge(const Protocol::StoryStage& a_stage, const Situation& a_now)
	{
		using Protocol::StoryStage;
		if (a_stage.flags & StoryStage::kOwnChoice) {
			return Verdict::kOwn;
		}
		if (a_stage.hostsBench && a_now.otherHosts) {
			return Verdict::kHostsBench;
		}
		if (a_stage.flags & StoryStage::kOnlyDoer) {
			return Verdict::kMark;
		}
		const bool moves = (a_stage.flags & StoryStage::kMoves) != 0;
		if (moves && a_now.live && a_now.doer == DoersMove::kRuns) {
			return Verdict::kDoerWaits;  // however long: set now, it would take this player off alone
		}
		const bool together = a_now.live && a_now.nearDoer;
		if ((a_stage.flags & StoryStage::kHostile) && a_now.factionNear && !together) {
			return Verdict::kHostileWaits;
		}
		// what the host's game couldn't read may do any of it
		const bool stays = !a_now.live && a_now.callsLeftOut;
		if (moves) {
			if (a_now.doer == DoersMove::kStayed && a_now.callsLeftOut) {
				return Verdict::kSetStaying;  // the rest of what it does, for the quest to go on, but nobody goes anywhere alone
			}
			if (stays) {
				// Caught up: the story went on from there long ago, so its moves are history. Where the others are now is a key away.
				return Verdict::kSetStaying;
			}
			if (a_now.hold != Hold::kNone) {
				return Verdict::kWaits;
			}
			if (!a_now.warned) {
				return Verdict::kWarn;
			}
			return *a_now.warned >= WarningFor(a_stage, together) ? Verdict::kSet : Verdict::kWaits;
		}
		if ((a_stage.flags & StoryStage::kTakes) && !together) {
			// The controls it takes come back by something at the doer's side (an elevator that stops, a scene that ends), which
			// a player far away may never see: they keep them.
			if (a_now.callsLeftOut) {
				return Verdict::kSetStaying;
			}
			return a_now.hold == Hold::kNone ? Verdict::kSet : Verdict::kWaits;
		}
		if ((a_stage.flags & StoryStage::kUnreadable) && stays) {
			return Verdict::kSetStaying;
		}
		return Verdict::kSet;
	}

	inline Turns::Turned Turns::Judge(std::uint64_t a_key, const Protocol::StoryStage& a_stage, const Situation& a_now, Clock::time_point a_at)
	{
		const auto verdict = StoryRules::Judge(a_stage, a_now);
		if ((a_stage.flags & Protocol::StoryStage::kMoves) == 0) {
			return { verdict };
		}
		if (verdict == Verdict::kWarn || verdict == Verdict::kWaits) {
			Waits(a_key, a_now.hold != Hold::kNone, a_at);
		} else if (verdict == Verdict::kSet) {
			if (!Due(a_key, a_at)) {
				Waits(a_key, false, a_at);
				return { verdict, true };
			}
			Went(a_key, a_at);
			return { verdict, false, true };
		}
		return { verdict };
	}

	// ---- a move of a scene's or a line's, in the game of the player it took ------------------------------------------

	// What this game tells the others of its own player's move. Only a call the scene's or line's own script made on the
	// player begins one (Called): a door, a fast travel, the teleport key, the console or another mod never does, and where
	// the caller can't be told nothing begins.
	class Own
	{
	public:
		static constexpr seconds SETTLES{ 2 };    // after the call and any load, before where they stand counts as landed
		static constexpr seconds GOES_WITHIN{ 15 };  // of play, for the call to take them anywhere
		static constexpr float   ELSEWHERE = 512.0f;  // units: nearer than this in the same place, it took them nowhere

		struct Place
		{
			std::uint32_t cell = 0, worldspace = 0;
			float         x = 0.0f, y = 0.0f, z = 0.0f;
		};

		// The script's call. a_from, a_at: where the player stood and when, read as it was made. a_heard: when this is told, which
		// can be after the load it led to. Another call of the same source while its move goes on is the same move (a fade, then
		// the travel); one of another source takes over, under a new number. The others follow only to a landing, so one that
		// takes over a move that hadn't landed still counts from where that one began.
		std::optional<Protocol::StoryMove> Called(std::uint32_t a_quest, std::uint32_t a_source, const Place& a_from, Clock::time_point a_at, Clock::time_point a_heard)
		{
			const auto at = (std::max)(a_at, a_heard - SETTLES);  // a load isn't play
			if (_move && _move->source == a_source) {
				_calledAt = at;
				return std::nullopt;
			}
			if (!_move) {
				_from = a_from;
			}
			_move = Protocol::StoryMove{ 0, ++_serial, Protocol::StoryStep::kBegun, a_quest, a_source };
			_calledAt = at;
			_steadyFrom.reset();
			return _move;
		}

		// Each poll of play while a move goes on. a_steady: the player is in a loaded cell, no loading screen, and nothing carries them (a vertibird).
		std::optional<Protocol::StoryMove> Poll(const Place& a_at, bool a_steady, bool a_dead, Clock::time_point a_now)
		{
			if (!_move) {
				return std::nullopt;
			}
			if (a_dead) {
				return End(Protocol::StoryStep::kEnded, {});
			}
			if (!a_steady) {
				_steadyFrom.reset();
				_calledAt = (std::max)(_calledAt, a_now - SETTLES);  // a load isn't play
				return std::nullopt;
			}
			if (!_steadyFrom) {
				_steadyFrom = a_now;
			}
			const float dx = a_at.x - _from.x, dy = a_at.y - _from.y, dz = a_at.z - _from.z;
			const bool  gone = a_at.cell != _from.cell || a_at.worldspace != _from.worldspace || dx * dx + dy * dy + dz * dz > ELSEWHERE * ELSEWHERE;
			if (gone && a_now - *_steadyFrom >= SETTLES && a_now - _calledAt >= SETTLES) {
				return End(Protocol::StoryStep::kLanded, a_at);
			}
			if (!gone && a_now - _calledAt >= GOES_WITHIN) {
				return End(Protocol::StoryStep::kEnded, {});
			}
			return std::nullopt;
		}

		bool Going() const { return _move.has_value(); }
		void Clear() { _move.reset(); }  // a load of a save, or the session's end

	private:
		std::optional<Protocol::StoryMove> End(Protocol::StoryStep a_step, const Place& a_at)
		{
			auto out = *std::exchange(_move, std::nullopt);
			out.step = a_step;
			out.cell = a_at.cell;
			out.worldspace = a_at.cell ? 0 : a_at.worldspace;
			out.x = a_at.x;
			out.y = a_at.y;
			out.z = a_at.z;
			return out;
		}

		std::uint32_t                      _serial = 0;
		std::optional<Protocol::StoryMove> _move;
		Place                              _from;
		Clock::time_point                  _calledAt{};
		std::optional<Clock::time_point>   _steadyFrom;
	};

	// ---- a move of a friend's ----------------------------------------------------------------------------------------

	class Followed
	{
	public:
		enum class Do : std::uint8_t
		{
			kNothing,
			kWait,  // tell them what it waits for (once for each reason)
			kGo,    // beside the doer's landing now
			kLost,  // the move is off: tell them
		};

		struct Step
		{
			Do                  what = Do::kNothing;
			Hold                hold = Hold::kNone;
			Protocol::StoryMove move;  // kGo: where
		};

		// The same scene or line ran here: this player is on that move already, by their own game.
		void OwnCall(std::uint32_t a_source, Clock::time_point a_now)
		{
			_own[a_source] = a_now;
			if (_move && _move->source == a_source) {
				_move.reset();
			}
		}

		// A friend's move began, landed or came to nothing. True if this player is to be warned now. The last move wins:
		// several in a row end at the last one's place, and a warning given for the first stands for them all.
		bool Heard(const Protocol::StoryMove& a_move, std::uint8_t a_warn, Clock::time_point a_now)
		{
			if (const auto it = _own.find(a_move.source); it != _own.end() && a_now - it->second < SAME_SOURCE) {
				return false;  // the same one, played here too
			}
			// Two friends in the scene at once: one move for this player, to whichever of them lands first.
			if (const auto it = _went.find(a_move.source); it != _went.end() && it->second.first != a_move.playerId && a_now - it->second.second < SAME_SOURCE) {
				return false;  // beside the other one already
			}
			if (_move && _move->source == a_move.source && _move->playerId != a_move.playerId) {
				if (a_move.step == Protocol::StoryStep::kEnded) {
					_others.erase(a_move.playerId);
				} else if (a_move.step == Protocol::StoryStep::kLanded && _move->step != Protocol::StoryStep::kLanded) {
					_others[_move->playerId] = *_move;
					_others.erase(a_move.playerId);
					_move = a_move;
					_lost = false;
				} else if (_lost) {
					_move = a_move;  // the first came to nothing, and this one is on the way
					_lost = false;
				} else {
					_others[a_move.playerId] = a_move;
				}
				return false;
			}
			const bool same = _move && _move->playerId == a_move.playerId && _move->serial == a_move.serial;
			if (a_move.step == Protocol::StoryStep::kEnded) {
				if (same) {
					Off();
				}
				return false;
			}
			if (_move && _move->playerId == a_move.playerId && !same && a_move.serial < _move->serial) {
				return false;  // an older one's landing
			}
			if (same) {
				_move = a_move;
				return false;
			}
			_others.clear();
			const bool warned = _move.has_value() || (_goneAt && a_now - *_goneAt < WARNING_COVERS);
			_move = a_move;
			_played = {};
			_last = a_now;
			_lost = false;
			_said = Hold::kNone;
			_talked = false;
			if (!warned) {
				_goesAfter = a_now + seconds{ a_warn };
			}
			return !warned;
		}

		// The doer left the session: one who hadn't landed takes nobody along, a place already told is gone to all the same.
		void Left(std::uint32_t a_player)
		{
			_others.erase(a_player);
			if (_move && _move->playerId == a_player && _move->step != Protocol::StoryStep::kLanded) {
				Off();
			}
		}

		Step Poll(Hold a_hold, Clock::time_point a_now)
		{
			if (!_move) {
				return {};
			}
			if (_lost) {
				return { Do::kLost, Hold::kNone, *std::exchange(_move, std::nullopt) };
			}
			const auto gap = a_now - std::exchange(_last, a_now);
			if (a_hold != Hold::kLoading && a_hold != Hold::kMenu) {
				_played += gap;
			}
			if (_move->step != Protocol::StoryStep::kLanded) {
				if (_played >= LANDS_WITHIN) {
					return { Do::kLost, Hold::kNone, *std::exchange(_move, std::nullopt) };
				}
				return {};
			}
			if (a_now < _goesAfter) {
				return {};
			}
			_talked = _talked || a_hold == Hold::kTalking;
			if (a_hold != Hold::kNone) {
				// never given up: what is in the way ends some time
				const bool fresh = a_hold != Hold::kLoading && std::exchange(_said, a_hold) != a_hold;
				return { fresh ? Do::kWait : Do::kNothing, a_hold, *_move };
			}
			_goneAt = a_now;
			_went[_move->source] = { _move->playerId, a_now };
			_others.clear();
			return { Do::kGo, Hold::kNone, *std::exchange(_move, std::nullopt) };
		}

		// The scene it waited for goes on without this player (SceneHang.h): true, they are warned anew, for they had no word that it
		// would. A conversation that ends is word enough.
		bool LetGo(std::uint8_t a_warn, Clock::time_point a_now)
		{
			if (!_move || _lost || !std::exchange(_talked, false)) {
				return false;
			}
			_goesAfter = a_now + seconds{ a_warn };
			_said = Hold::kNone;
			return true;
		}

		bool Pending() const { return _move.has_value(); }
		std::uint32_t Player() const { return _move ? _move->playerId : 0; }
		void Clear()
		{
			_move.reset();
			_own.clear();
			_went.clear();
			_others.clear();
			_goneAt.reset();
			_lost = false;
			_talked = false;
		}

	private:
		// The one followed came to nothing: another friend in the same scene is followed instead, or the move is off.
		void Off()
		{
			if (_others.empty()) {
				_lost = true;
				return;
			}
			_move = _others.begin()->second;
			_others.erase(_others.begin());
		}

		std::optional<Protocol::StoryMove>         _move;
		std::map<std::uint32_t, Protocol::StoryMove> _others;  // other friends' of the same scene or line, by player
		std::map<std::uint32_t, std::pair<std::uint32_t, Clock::time_point>> _went;  // a source -> beside whom this player went for it, and when
		std::map<std::uint32_t, Clock::time_point> _own;
		Clock::time_point                          _goesAfter{}, _last{};
		std::optional<Clock::time_point>           _goneAt;
		Clock::duration                            _played{};
		Hold                                       _said = Hold::kNone;
		bool                                       _talked = false;  // it waited for a scene or a conversation
		bool                                       _lost = false;
	};

	// ---- who called --------------------------------------------------------------------------------------------------

	// Whose call it is, by the script at the bottom of the call's stack (the engine started that one): a fragment of a
	// scene or of a line, by the engine's names for them. Anything else (a stage's fragment, a trigger, a timer, another
	// mod's script) is none of ours, and moves nobody.
	enum class Root : std::uint8_t
	{
		kScene,
		kLine,
		kStage,
		kOther,
	};

	inline Root RootOf(std::string_view a_baseType, std::string_view a_function)
	{
		const auto same = [](std::string_view a, std::string_view b) {
			return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return (x | 32) == (y | 32); });
		};
		const auto starts = [&](std::string_view a_text, std::string_view a_with) { return a_text.size() >= a_with.size() && same(a_text.substr(0, a_with.size()), a_with); };
		if (!starts(a_function, "Fragment_")) {
			return Root::kOther;
		}
		if (same(a_baseType, "Scene")) {
			return Root::kScene;
		}
		if (same(a_baseType, "TopicInfo")) {
			return Root::kLine;
		}
		return same(a_baseType, "Quest") && starts(a_function, "Fragment_Stage_") ? Root::kStage : Root::kOther;
	}
}
