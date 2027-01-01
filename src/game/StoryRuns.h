#pragma once

#include "PlayerCalls.h"
#include "game/StoryRules.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

// The scripts of a planned story's stages while they run here, free of the game (StoryNatives keeps one).
//
// The game itself says when a stage's script begins and when it has ended: TESQuestStageItem::Run (+683860, ID 2208070)
// sends one event with a callback as it hands the script to Papyrus, and the callback sends the other once the script's
// stack is done or thrown away (StageItemFinishedCallback, +682A80, ID 2208043). So nothing here is a guess at how long a
// script waits: a Utility.Wait whose time is a variable, a loop, or a wait inside a function it calls all end when they end.
//
// A stage set for a friend long after or far away (Set with a_stays) has the calls that would move this player, or take
// their controls or screen (PlayerCalls), left out for as long as its script lives, and so have the stages it sets, of its own
// quest or another (Book::Sets), the quests it starts, and the scenes that begin because of it. A script that then asks again and again whether something is
// loaded that only loads where the others are is told that it is, or it would never end.
namespace StoryRuns
{
	using Clock = std::chrono::steady_clock;
	using std::chrono::seconds;
	using PlayerCalls::Kind;

	inline constexpr seconds SETS_OFF{ 10 };  // for the game to begin what a stage sets off
	inline constexpr seconds PASSES_ON{ 60 };  // from its setting: how long a script's own quest's stages and scenes count as set off by it. Past it a loop's quest is the player's own again
	inline constexpr int     ASKS = 4;        // so often the same script hears that a reference isn't loaded; a wait for one to unload ends at the first
	inline constexpr seconds FORGOTTEN{ 600 };
	inline constexpr std::size_t MAX_ASKS = 256;

	// The co-save's record (Pack): a quest, a stage and the entry's index each. 1 (unreleased builds) had no index.
	inline constexpr std::uint32_t RECORD_VERSION = 2;
	inline constexpr std::size_t   RECORD_SIZE = 7;
	inline constexpr std::size_t   MAX_RECORDS = 4096;
	inline constexpr std::chrono::milliseconds ONE_RUN{ 250 };  // an entry with no script is told done and then begun in one go: no more than this between the two

	// What the script goes on with where a call of its is left out.
	enum class Answer : std::uint8_t
	{
		kNone,
		kTrue,
	};

	// A latent call's script was put to sleep before the call: `true` says that the call began and will wake it, so a call left
	// out wakes it itself, with its answer. a_wake(answers true).
	template <class Wake>
	Answer LeftOut(bool a_latent, bool a_answersTrue, Wake&& a_wake)
	{
		if (a_latent) {
			a_wake(a_answersTrue);
			return Answer::kTrue;
		}
		return a_answersTrue ? Answer::kTrue : Answer::kNone;
	}

	struct Stage
	{
		std::uint32_t quest = 0;
		std::uint16_t stage = 0;
		auto          operator<=>(const Stage&) const = default;
	};

	// The stages of the plan that only the host's game sets and runs (StoryStage::hostsBench): their scripts damage the pieces
	// of a workbench, which here would be this player's own. A script of this game may set one by itself (a timer that an
	// earlier stage started here too): that call is answered without being made, and the stage comes from the host as any does.
	class HostsStages
	{
	public:
		// a_quests: those shared here. a_otherHosts: another player's game hosts. On a dedicated server nobody's does, so
		// nobody else would set the stage. a_checking: some quests of the plan are not checked yet. The ones known before stay
		// until they are, beside those found so far: a link that failed is back, with the same plan told again, and a timer may
		// end meanwhile.
		void Set(std::span<const Protocol::StoryQuest> a_quests, bool a_otherHosts, bool a_checking = false)
		{
			if (!a_otherHosts || !a_checking) {
				_stages.clear();
			}
			if (a_otherHosts) {
				for (const auto& quest : a_quests) {
					for (const auto& stage : quest.stages) {
						if (stage.hostsBench) {
							_stages.insert({ quest.quest, stage.stage });
						}
					}
				}
			}
			std::erase_if(_said, [&](const Stage& s) { return !_stages.contains(s); });
		}
		[[nodiscard]] bool Has(const Stage& a_stage) const { return _stages.contains(a_stage); }
		// The first call of this stage that was left out: the log says it once, though a timer may ask each hour.
		[[nodiscard]] bool SayIt(const Stage& a_stage) { return _said.insert(a_stage).second; }

	private:
		std::set<Stage> _stages, _said;
	};

	// How a timer's event has its timer started again, once a call it made was left out (HostsStages). The script takes its
	// timer for spent, as the stage was to come of it: were the timer not started again, a player who leaves the session, or
	// loads a save of it alone, would wait for that stage forever. The event asks its own conditions anew each time.
	struct TimerAgain
	{
		std::string_view function;   // of the script: how long, which timer
		float            after = 0;  // game hours, or seconds
	};
	inline std::optional<TimerAgain> AgainFor(std::string_view a_event)
	{
		if (PlayerCalls::Same(a_event, "OnTimerGameTime")) {
			return TimerAgain{ "StartTimerGameTime", 1.0f };
		}
		if (PlayerCalls::Same(a_event, "OnTimer")) {
			return TimerAgain{ "StartTimer", 60.0f };
		}
		return std::nullopt;
	}

	// One entry of a stage: each has its own conditions and its own script, by the index the game's events give (+15 of the
	// entry). An entry whose conditions fail is told done and never begun, whatever the stage's others do meanwhile.
	struct Entry
	{
		Stage        stage;
		std::uint8_t index = 0;
		auto         operator<=>(const Entry&) const = default;
	};

	// Whose call it is: the root of the script's stack.
	struct Caller
	{
		StoryRules::Root root = StoryRules::Root::kOther;
		std::uint32_t    form = 0;   // the quest, the scene or the line
		std::uint32_t    quest = 0;  // whose scene or line it is, or the quest itself
		std::uint16_t    stage = 0;
		bool             byPlayer = false;  // of another script: it answers something this player did themselves (ByWhom)
	};

	// Whether a script that began with this event answers what the one it names did: they walked into a trigger or used
	// something. Every such call that a script makes on the player is left out of a friend's stage (PlayerCalls::CALLS), so
	// where it names the player it is their own doing. Which argument names them, or none. Another object's event, heard by a
	// script that registered for it ("::remote_ObjectReference_OnActivate"), has that object first.
	inline std::optional<std::uint32_t> ByWhom(std::string_view a_function)
	{
		constexpr std::string_view REMOTE = "::remote_";
		const auto                 is = [&](std::string_view a_end) {
            return a_function.size() >= a_end.size() && PlayerCalls::Same(a_function.substr(a_function.size() - a_end.size()), a_end);
		};
		if (!is("OnTriggerEnter") && !is("OnActivate")) {
			return std::nullopt;
		}
		return a_function.size() > REMOTE.size() && PlayerCalls::Same(a_function.substr(0, REMOTE.size()), REMOTE) ? 1u : 0u;
	}

	// Which scenes of a quest play. now: read just now. Else the game was loading or freeing them, or it was asked off the main
	// thread, and these are the last known: who waits for one of them to end waits on, and none is taken for new.
	struct Playing
	{
		Playing() = default;
		Playing(std::vector<std::uint32_t> a_scenes, bool a_now = true) :
			scenes(std::move(a_scenes)),
			now(a_now)
		{}

		std::vector<std::uint32_t> scenes;
		bool                       now = true;
	};

	// The last known of each quest (StoryNatives keeps one, with a lock of its own).
	class LastPlaying
	{
	public:
		Playing Read(std::uint32_t a_quest, std::vector<std::uint32_t> a_scenes)
		{
			if (a_scenes.empty()) {
				quests.erase(a_quest);
			} else {
				quests[a_quest] = a_scenes;
			}
			return { std::move(a_scenes), true };
		}
		Playing Last(std::uint32_t a_quest) const
		{
			const auto it = quests.find(a_quest);
			return { it == quests.end() ? std::vector<std::uint32_t>{} : it->second, false };
		}
		void Clear() { quests.clear(); }

	private:
		std::map<std::uint32_t, std::vector<std::uint32_t>> quests;
	};

	inline std::vector<std::uint8_t> Pack(std::span<const Entry> a_kept)
	{
		std::vector<std::uint8_t> bytes;
		for (const auto& [of, index] : a_kept.first((std::min)(a_kept.size(), MAX_RECORDS))) {
			for (int k = 0; k < 4; ++k) {
				bytes.push_back(static_cast<std::uint8_t>(of.quest >> (8 * k)));
			}
			bytes.push_back(static_cast<std::uint8_t>(of.stage));
			bytes.push_back(static_cast<std::uint8_t>(of.stage >> 8));
			bytes.push_back(index);
		}
		return bytes;
	}
	// None: another version's, or damaged.
	inline std::vector<Entry> Unpack(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes)
	{
		std::vector<Entry> kept;
		if (a_version != RECORD_VERSION || a_bytes.size() % RECORD_SIZE != 0 || a_bytes.size() > RECORD_SIZE * MAX_RECORDS) {
			return kept;
		}
		for (std::size_t at = 0; at < a_bytes.size(); at += RECORD_SIZE) {
			Entry entry;
			for (int k = 0; k < 4; ++k) {
				entry.stage.quest |= static_cast<std::uint32_t>(a_bytes[at + k]) << (8 * k);
			}
			entry.stage.stage = static_cast<std::uint16_t>(a_bytes[at + 4] | a_bytes[at + 5] << 8);
			entry.index = a_bytes[at + 6];
			kept.push_back(entry);
		}
		return kept;
	}

	class Book
	{
	public:
		// A friend's stage is about to be set here. a_stays: this player's to stay out of. a_for: how long what it sets off
		// counts at the least (its known waits); a_moves: the plan says that it moves the player.
		void Set(Stage a_stage, bool a_stays, bool a_moves, Clock::duration a_for, Clock::time_point a_now, std::span<const std::uint32_t> a_playing = {})
		{
			runs[a_stage] = Run{ a_stays, a_moves, a_now + a_for, a_now };
			std::erase_if(open, [&](const auto& o) { return o.first.stage == a_stage && o.second.scripts == 0; });  // an end told before now is no word on this run
			if (a_stays) {
				Touch(a_stage.quest, a_moves, a_now + a_for);
				before[a_stage.quest].insert(a_playing.begin(), a_playing.end());
			}
		}

		// The game's two events. An entry with no script is told done before it is told begun, both while it is being set. An
		// end with nothing begun is that, or an entry the game refused: it never counts against another entry, or a later run.
		void Began(const Entry& a_entry, Clock::time_point a_now)
		{
			const auto a_stage = a_entry.stage;
			auto&      now = open[a_entry];
			if (const auto ended = std::exchange(now.ended, std::nullopt); !ended || a_now - *ended > ONE_RUN) {
				++now.scripts;
			}
			if (const auto it = runs.find(a_stage); it != runs.end()) {
				return;
			}
			for (const auto& of : { Stage{ a_stage }, Stage{ a_stage.quest, ANY } }) {
				if (const auto it = passed.find(of); it != passed.end() && a_now < it->second.until) {
					it->second.until = (std::min)(it->second.until, a_now + SETS_OFF);  // the started quest's other first stages, and then it is the player's own
					runs[a_stage] = Run{ true, it->second.moves, a_now + SETS_OFF, a_now };
					Touch(a_stage.quest, it->second.moves, a_now + SETS_OFF);
					return;
				}
				if (const auto it = mine.find(of); it != mine.end() && a_now < it->second) {
					return;  // set by a script of this player's own play, whatever else of the quest runs for a friend
				}
			}
			for (const auto& [key, run] : runs) {
				if (key.quest == a_stage.quest && run.stays && a_now - run.setAt < PASSES_ON && Alive(key, run, a_now)) {
					const auto from = run;  // set by that script: it is no more this player's than the script that sets it
					runs[a_stage] = Run{ true, from.moves, a_now + SETS_OFF, from.setAt };
					return;
				}
			}
		}
		void Ended(const Entry& a_entry, Clock::time_point a_now)
		{
			auto& now = open[a_entry];
			if (now.scripts > 0) {
				--now.scripts;
			} else {
				now.ended = a_now;
			}
		}

		// A script here is about to set a stage of a quest, or to start one (a_stage ANY: whichever stages it begins with). Set by
		// a script kept off the player, or by a scene that one began, it is kept off them too, whosever quest it is.
		// a_playing: that quest's scenes now.
		static constexpr std::uint16_t ANY = 0xFFFF;
		bool Sets(const Caller& a_caller, Stage a_stage, Clock::time_point a_now, std::span<const std::uint32_t> a_playing = {})
		{
			bool moves = true;
			if (a_caller.root == StoryRules::Root::kStage) {
				const auto it = runs.find({ a_caller.form, a_caller.stage });
				if (it == runs.end() || !it->second.stays || !Alive(it->first, it->second, a_now)) {
					Mine(a_stage, a_now);
					return false;
				}
				moves = it->second.moves;
			} else {
				const auto it = staged.find(a_caller.quest);
				if (a_caller.root != StoryRules::Root::kScene || it == staged.end() || !it->second.contains(a_caller.form)) {
					if (a_caller.root == StoryRules::Root::kOther ? a_caller.byPlayer : !TalkOfFriends(a_caller, Kind::kTakes, a_now)) {
						Mine(a_stage, a_now);
						return false;
					}
					if (a_caller.root == StoryRules::Root::kOther) {
						return false;  // a timer, say: whose it is can't be told
					}
					// a line, or a scene no poll has seen since a friend's stage began it
					moves = TalkOfFriends(a_caller, Kind::kMoves, a_now);
				}
			}
			mine.erase(a_stage);
			passed[a_stage] = Passed{ moves, a_now + PASSES_ON };
			Touch(a_stage.quest, moves, a_now + SETS_OFF);
			if (const auto it = runs.find(a_stage); it != runs.end() && !Alive(it->first, it->second, a_now)) {
				runs.erase(it);  // done once more: this run of it is that script's
			}
			before[a_stage.quest].insert(a_playing.begin(), a_playing.end());
			return true;
		}

		bool Running(Stage a_stage) const
		{
			for (auto it = open.lower_bound({ a_stage, 0 }); it != open.end() && it->first.stage == a_stage; ++it) {
				if (it->second.scripts > 0) {
					return true;
				}
			}
			return false;
		}
		bool RunningAny(std::uint32_t a_quest) const
		{
			return std::ranges::any_of(open, [&](const auto& o) { return o.first.stage.quest == a_quest && o.second.scripts > 0; });
		}

		// One of a stage set here to be kept off the player.
		bool Stays(Stage a_stage) const
		{
			const auto it = runs.find(a_stage);
			return it != runs.end() && it->second.stays;
		}

		// Set here for a friend, now or a moment ago: not this player's own doing.
		bool ForFriend(Stage a_stage, Clock::time_point a_now) const
		{
			const auto it = runs.find(a_stage);
			return it != runs.end() && (a_now - it->second.setAt < SETS_OFF || Alive(it->first, it->second, a_now));
		}

		// A script of a stage set here for a friend still runs.
		bool AnyRunning(std::uint32_t a_quest) const
		{
			return std::ranges::any_of(runs, [&](const auto& r) { return r.first.quest == a_quest && Running(r.first); });
		}

		// The quests whose scenes that play now are wanted, each poll: those that began because of a stage kept out of are too.
		std::vector<std::uint32_t> WantsScenes() const
		{
			std::vector<std::uint32_t> wanted;
			for (const auto* of : { &before, &staged }) {
				for (const auto& [quest, scenes] : *of) {
					if (std::ranges::find(wanted, quest) == wanted.end()) {
						wanted.push_back(quest);
					}
				}
			}
			return wanted;
		}
		void Scenes(std::uint32_t a_quest, const Playing& a_read, Clock::time_point a_now)
		{
			if (!a_read.now) {
				return;  // asked again at the next poll
			}
			const auto& a_playing = a_read.scenes;
			const auto playing = [&](std::uint32_t a_scene) { return std::ranges::find(a_playing, a_scene) != a_playing.end(); };
			const bool sets = std::ranges::any_of(runs, [&](const auto& r) { return r.first.quest == a_quest && r.second.stays && a_now - r.second.setAt < PASSES_ON && Alive(r.first, r.second, a_now); });
			auto&      its = staged[a_quest];
			std::erase_if(its, [&](std::uint32_t s) { return !playing(s); });
			if (const auto it = before.find(a_quest); it != before.end()) {
				std::erase_if(it->second, [&](std::uint32_t s) { return !playing(s); });  // begun again, it is another run of it
				if (sets) {
					for (const auto s : a_playing) {
						if (!it->second.contains(s)) {
							its.insert(s);
						}
					}
				} else {
					before.erase(it);
				}
			}
			if (its.empty()) {
				staged.erase(a_quest);
			}
		}

		// Whether a call on this player is left out. a_planned: its quest is the plan's, and no rules file leaves it be.
		bool Leaves(Kind a_kind, const Caller& a_caller, bool a_planned, Clock::time_point a_now) const
		{
			using StoryRules::Root;
			const bool talk = a_caller.root == Root::kScene || a_caller.root == Root::kLine;
			if (a_caller.root == Root::kStage) {
				if (const auto it = runs.find({ a_caller.form, a_caller.stage }); it != runs.end() && Alive(it->first, it->second, a_now)) {
					return a_kind == Kind::kGives || it->second.stays;  // caps are the doer's to pay, wherever the others stand
				}
			}
			if (a_kind == Kind::kGives) {
				return false;
			}
			// A stage a friend's sets off is in runs from its script's beginning (Began). One that runs and isn't there is this
			// player's own, and its move is their own way on: left out, it would never come again.
			return a_planned && talk && TalkOfFriends(a_caller, a_kind, a_now);
		}

		// A script asks whether a reference is loaded and hears that it isn't: true, tell it that it is.
		bool Asked(std::uint32_t a_stack, std::uint32_t a_ref, const Caller& a_caller, bool a_planned, Clock::time_point a_now)
		{
			if (!Leaves(Kind::kAsks, a_caller, a_planned, a_now)) {
				return false;
			}
			if (asks.size() >= MAX_ASKS) {
				asks.clear();
			}
			return ++asks[{ a_stack, a_ref }] > ASKS;
		}

		// Whether anything may be left out at all: the hooks ask no more when not.
		bool Active() const { return !runs.empty() || !staged.empty(); }

		// A stage of this quest was set here for a friend lately, or its script still runs.
		bool Friends(std::uint32_t a_quest) const
		{
			return std::ranges::any_of(runs, [&](const auto& r) { return r.first.quest == a_quest; });
		}

		void Tidy(Clock::time_point a_now)
		{
			// A script sets stages in the VM's update (Quest.SetCurrentStageID, +11862C0, ID 2254380), which runs on the game's job threads
			// as well as on the main one, so this may come between an entry's end and its beginning. Without that
			// end the beginning would count a script that never ends.
			std::erase_if(open, [&](const auto& o) { return o.second.scripts == 0 && (!o.second.ended || a_now - *o.second.ended > ONE_RUN); });
			std::erase_if(passed, [&](const auto& s) { return a_now >= s.second.until; });
			std::erase_if(mine, [&](const auto& s) { return a_now >= s.second; });
			std::erase_if(touched, [&](const auto& t) { return a_now >= t.second.setOff && a_now >= t.second.moves; });
			std::erase_if(runs, [&](const auto& r) { return !Alive(r.first, r.second, a_now) && a_now - r.second.setAt >= FORGOTTEN; });
			if (runs.empty()) {
				asks.clear();
			}
		}

		// Those a save is made with while their scripts run, so that the game which loads it leaves the same calls out.
		std::vector<Entry> Kept() const
		{
			std::vector<Entry> kept;
			for (const auto& [entry, now] : open) {
				if (now.scripts > 0 && Stays(entry.stage)) {
					kept.push_back(entry);
				}
			}
			return kept;
		}
		void Restore(const Entry& a_entry, Clock::time_point a_now)
		{
			runs[a_entry.stage] = Run{ true, true, a_now + SETS_OFF, a_now };
			open[a_entry] = { 1, std::nullopt };  // its end is told after the load as before it: the callback is saved with its stack
		}

		void Clear() { *this = {}; }

	private:
		struct Run
		{
			bool              stays = false, moves = false;
			Clock::time_point until{}, setAt{};
		};

		struct Passed
		{
			bool              moves = false;
			Clock::time_point until{};
		};

		struct Open
		{
			int                              scripts = 0;  // begun and not ended
			std::optional<Clock::time_point> ended;        // an end told with none begun
		};

		struct Touched
		{
			Clock::time_point setOff{}, moves{};  // until when its scenes and lines count as a friend's stage's doing: all they do, and their moves
		};

		bool Alive(const Stage& a_key, const Run& a_run, Clock::time_point a_now) const { return a_now < a_run.until || Running(a_key); }

		void Touch(std::uint32_t a_quest, bool a_moves, Clock::time_point a_until)
		{
			auto& t = touched[a_quest];
			t.setOff = (std::max)(t.setOff, a_until);
			if (a_moves) {
				t.moves = (std::max)(t.moves, a_until);
			}
		}

		// A stage, or a start, asked for by a script that is this player's own play.
		void Mine(Stage a_stage, Clock::time_point a_now)
		{
			passed.erase(a_stage);
			mine[a_stage] = a_now + SETS_OFF;
		}

		// A scene or a line that a stage kept off the player began, or may have: one of a quest that such a stage is of, set or
		// started, in the time the game needs to begin it. A scene that played before isn't, and no other quest's is.
		bool TalkOfFriends(const Caller& a_caller, Kind a_kind, Clock::time_point a_now) const
		{
			const bool line = a_caller.root == StoryRules::Root::kLine;
			if (const auto it = staged.find(a_caller.quest); it != staged.end() && (line || it->second.contains(a_caller.form))) {
				return true;
			}
			if (const auto it = before.find(a_caller.quest); !line && it != before.end() && it->second.contains(a_caller.form)) {
				return false;
			}
			const auto it = touched.find(a_caller.quest);
			return it != touched.end() && a_now < (a_kind == Kind::kMoves ? it->second.moves : it->second.setOff);
		}

		std::map<Stage, Run>                                  runs;
		std::map<Entry, Open>                                 open;
		std::map<Stage, Passed>                               passed;  // a script kept off the player sets it, or starts the quest: not begun yet
		std::map<Stage, Clock::time_point>                    mine;    // one of this player's own play does, and until when that counts
		std::map<std::uint32_t, Touched>                      touched;
		std::map<std::uint32_t, std::set<std::uint32_t>>      before, staged;  // a quest's scenes: playing before the stage, begun because of it
		std::map<std::pair<std::uint32_t, std::uint32_t>, int> asks;
	};

	// The player's controls, taken by a script of a friend's stage that was let run (they are beside the one who did it).
	// What gives them back may never come: its stage is done here already, or is never done. After HOLDS of play in which
	// nothing of that quest runs here they are given back, as StageLog::Queue::LOCK_TIMEOUT does for the game's own quests.
	class Bound
	{
	public:
		static constexpr seconds HOLDS{ 90 };

		struct Layer
		{
			std::uint32_t quest = 0;
			std::uint32_t layer = 0;
			std::uint32_t user = 0, other = 0;  // the flags it took
		};

		void Take(const Layer& a_layer)
		{
			for (auto& t : taken) {
				if (t.what.layer == a_layer.layer) {
					t.what.quest = a_layer.quest;
					t.what.user |= a_layer.user;
					t.what.other |= a_layer.other;
					t.idle = {};
					return;
				}
			}
			taken.push_back({ a_layer });
		}

		// Each poll. a_inScene: the player is in a scene, whoever's it is, which gives them back itself or needs them kept. a_still(layer) -> what of it is still taken (none: given back, or the layer is gone); a_busy(quest):
		// a script or a scene of it runs here, or a stage of it is being set. Returns the layers to give back now.
		template <class Still, class Busy>
		std::vector<Layer> Poll(Clock::duration a_played, bool a_inScene, Still&& a_still, Busy&& a_busy)
		{
			std::vector<Layer> back;
			std::erase_if(taken, [&](Entry& t) {
				if (!a_still(t.what)) {
					return true;
				}
				t.idle = a_inScene || a_busy(t.what.quest) ? Clock::duration{} : t.idle + a_played;
				if (t.idle < HOLDS) {
					return false;
				}
				back.push_back(t.what);
				return true;
			});
			return back;
		}

		bool Any() const { return !taken.empty(); }
		void Clear() { taken.clear(); }

		// The quests whose scenes Poll asks for.
		std::set<std::uint32_t> Quests() const
		{
			std::set<std::uint32_t> quests;
			for (const auto& t : taken) {
				quests.insert(t.what.quest);
			}
			return quests;
		}

	private:
		struct Entry
		{
			Layer           what;
			Clock::duration idle{};
		};
		std::vector<Entry> taken;
	};
}
