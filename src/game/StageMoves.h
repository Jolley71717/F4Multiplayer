#pragma once

#include "StoryWire.h"
#include "game/StoryRules.h"
#include "game/StoryRuns.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

// A quest mod's stage that takes the player somewhere can do much before it does: an item to look at, a message to answer,
// a talk. Set in a friend's game as it is done, the friend's copy of the script would run past all that and carry them off
// while the one who did the stage still stands there. So the doer's game says when its own script goes on to the move, or
// ends without one, and the friends' games wait with the stage until then, however long that is.
//
// Told are only the stages the plan has as moves (StoryStage::kMoves), and only those whose script hadn't moved the doer yet
// as the stage was reported: one that had is set in the friends' games at once, as any stage is.
namespace StageMoves
{
	using Clock = std::chrono::steady_clock;
	using std::chrono::seconds;
	using Protocol::StoryStep;
	using StoryRules::Root;
	using StoryRuns::Caller;
	using StoryRuns::Stage;

	// The doer's side: this player's own stages that move, from their scripts' beginning.
	class Doer
	{
	public:
		using Place = StoryRules::Own::Place;

		struct Told
		{
			Stage     stage;
			StoryStep step = StoryStep::kBegun;
		};

		// A stage of the plan that moves is done here by this player's own play: its script begins, or it has none to run. Not
		// again for the other entries of the same stage. a_playing: its quest's scenes now, which aren't its doing.
		void Began(Stage a_stage, Clock::time_point a_now, std::span<const std::uint32_t> a_playing = {})
		{
			const auto it = runs.find(a_stage);
			if (it != runs.end() && (it->second.reported || a_now - it->second.began <= StoryRuns::ONE_RUN)) {
				return;
			}
			if (it == runs.end() && runs.size() >= MAX_RUNS) {
				return;  // not told of: the friends' games go by the stage alone
			}
			auto& run = runs[a_stage] = Run{};
			run.began = a_now;
			run.before = { a_playing.begin(), a_playing.end() };
		}

		// A script sets a stage or starts a quest (stage Book::ANY). What a moving stage sets off belongs to it: the plan has a
		// stage as a move for what it sets off, too.
		void Sets(const Caller& a_caller, Stage a_what)
		{
			for (auto& [stage, run] : runs) {
				if (a_caller.root != Root::kOther && Its(stage, run, a_caller)) {
					run.sets.insert(a_what);
				}
			}
		}

		// A script moves the player. One whose caller can't be told (a timer's, an event's) may be any stage's doing: taken for a
		// move of each, so that nobody is left behind.
		void Moves(const Caller& a_caller)
		{
			for (auto& [stage, run] : runs) {
				run.moved = run.moved || a_caller.root == Root::kOther || Its(stage, run, a_caller);
			}
		}

		// The stage is told to the others now. True: its script goes on and hasn't moved this player, so they are told to wait.
		// a_waits: how long the plan knows it to run on.
		bool Reports(Stage a_stage, Clock::duration a_waits)
		{
			const auto it = runs.find(a_stage);
			if (it == runs.end()) {
				return false;
			}
			if (it->second.moved) {
				runs.erase(it);
				return false;
			}
			it->second.waits = a_waits;
			it->second.reported = true;
			return true;
		}

		// The quests whose scenes Poll asks for.
		std::vector<std::uint32_t> Quests() const
		{
			std::set<std::uint32_t> quests;
			for (const auto& [stage, run] : runs) {
				quests.insert(stage.quest);
				for (const auto& set : run.sets) {
					quests.insert(set.quest);
				}
			}
			return { quests.begin(), quests.end() };
		}

		// Each poll. a_played: play since the last (none while the game stands still). a_running(Stage): its script runs (stage
		// Book::ANY: any of the quest's). a_playing(quest): its scenes that play now (StoryRuns::Playing; while that can't be told
		// it isn't over). a_at: where the player stands, none while
		// they load. A script that has ended may still have set something off that moves: it is over once nothing of that has
		// run for SETS_OFF.
		template <class Running, class Playing>
		std::vector<Told> Poll(Clock::duration a_played, bool a_dead, std::optional<Place> a_at, Running&& a_running, Playing&& a_playing)
		{
			std::vector<Told> told;
			for (auto it = runs.begin(); it != runs.end();) {
				const auto& stage = it->first;
				auto&       run = it->second;
				run.played += a_played;
				if (run.reported && run.moved) {
					told.push_back({ stage, StoryStep::kBegun });
					it = runs.erase(it);
					continue;
				}
				bool elsewhere = false;
				if (a_dead) {
					if (!run.died) {
						run.died = a_at;
					}
				} else if (run.died && a_at) {
					elsewhere = Elsewhere(*run.died, *a_at);  // up again where they fell, it goes on
					run.died.reset();
				}
				const auto scenes = [&](std::uint32_t a_quest) {
					const StoryRuns::Playing playing = a_playing(a_quest);
					return !playing.now || std::ranges::any_of(playing.scenes, [&](std::uint32_t s) { return !run.before.contains(s); });
				};
				const bool busy = a_running(stage) || scenes(stage.quest) || std::ranges::any_of(run.sets, [&](const Stage& s) { return a_running(s) || scenes(s.quest); });
				run.quiet = busy ? Clock::duration{} : run.quiet + a_played;
				const bool over = run.quiet >= StoryRuns::SETS_OFF && run.played >= run.waits;
				if (run.reported && (over || elsewhere)) {
					told.push_back({ stage, StoryStep::kEnded });
					it = runs.erase(it);
				} else if (!run.reported && over && run.played >= UNREPORTED) {
					it = runs.erase(it);  // never the others' to hear of
				} else {
					++it;
				}
			}
			return told;
		}

		// A save was loaded: the scripts are gone, whatever the save brings back isn't what the others wait for.
		std::vector<Told> Loaded()
		{
			std::vector<Told> told;
			for (const auto& [stage, run] : runs) {
				if (run.reported) {
					told.push_back({ stage, run.moved ? StoryStep::kBegun : StoryStep::kEnded });
				}
			}
			runs.clear();
			return told;
		}

		bool Any() const { return !runs.empty(); }
		void Clear() { runs.clear(); }

	private:
		static constexpr std::size_t MAX_RUNS = 64;
		static constexpr seconds     UNREPORTED{ 60 };

		struct Run
		{
			Clock::time_point       began{};
			std::set<std::uint32_t> before;  // its quest's scenes that played already
			std::set<Stage>         sets;    // what it set off, and what that did
			bool                    moved = false, reported = false;
			Clock::duration         waits{}, played{}, quiet{};
			std::optional<Place>    died;  // where they fell
		};

		static bool Its(const Stage& a_stage, const Run& a_run, const Caller& a_caller)
		{
			if (a_caller.root == Root::kStage) {
				const Stage by{ a_caller.form, a_caller.stage };
				return by == a_stage || a_run.sets.contains(by) || a_run.sets.contains({ by.quest, StoryRuns::Book::ANY });
			}
			return !a_run.before.contains(a_caller.form) &&
			       (a_caller.quest == a_stage.quest || std::ranges::any_of(a_run.sets, [&](const Stage& s) { return s.quest == a_caller.quest; }));
		}

		static bool Elsewhere(const Place& a_one, const Place& a_two)
		{
			const float dx = a_one.x - a_two.x, dy = a_one.y - a_two.y, dz = a_one.z - a_two.z;
			return a_one.cell != a_two.cell || a_one.worldspace != a_two.worldspace || dx * dx + dy * dy + dz * dz > StoryRules::Own::ELSEWHERE * StoryRules::Own::ELSEWHERE;
		}

		std::map<Stage, Run> runs;
	};

	// The friends' side: what the doers said of their stages, whether or not the stage itself has come.
	class Friends
	{
	public:
		static constexpr seconds TELL_AFTER{ 180 };  // of waiting, before the player is told for whom
		static constexpr seconds KEPT{ 600 };        // a word on a stage that doesn't wait here

		void Heard(const Protocol::StoryMove& a_move, Clock::time_point a_now)
		{
			said[{ a_move.quest, a_move.stage }][a_move.playerId] = { a_move.step, a_now };
		}

		// They left, or their game is gone: their script moves nobody any more. How many stages waited for them.
		std::size_t Left(std::uint32_t a_player, Clock::time_point a_now)
		{
			std::size_t waited = 0;
			for (auto& [stage, by] : said) {
				if (const auto it = by.find(a_player); it != by.end() && it->second.step == StoryStep::kRuns) {
					it->second = { StoryStep::kEnded, a_now };
					++waited;
				}
			}
			return waited;
		}

		// Whose script of this stage goes on or went on to its move, though the stage came with those of long ago: this player
		// joined, or loaded a save, while it ran. It is as live here as for those who were there. 0: nobody's.
		std::uint32_t LiveBy(Stage a_stage) const
		{
			const auto it = said.find(a_stage);
			if (it == said.end()) {
				return 0;
			}
			for (const auto& [player, word] : it->second) {
				if (word.step != StoryStep::kEnded) {
					return player;
				}
			}
			return 0;
		}

		struct State
		{
			StoryRules::DoersMove what = StoryRules::DoersMove::kUnknown;
			std::uint32_t         player = 0;  // kRuns: who is waited for
		};

		// How it stands with a stage a_player did (0: whoever did), and with those its start runs first. a_moving: those of
		// them that move.
		State Of(std::span<const Stage> a_moving, std::uint32_t a_player) const
		{
			using StoryRules::DoersMove;
			std::optional<State> all;
			for (const auto& stage : a_moving) {
				State one;
				if (const auto* word = WordOf(stage, a_player)) {
					one = { word->second.step == StoryStep::kRuns ? DoersMove::kRuns : word->second.step == StoryStep::kEnded ? DoersMove::kStayed : DoersMove::kUnknown, word->first };
				}
				if (one.what == DoersMove::kRuns) {
					return one;
				}
				if (!all || one.what == DoersMove::kUnknown) {
					all = one;
				}
			}
			return all.value_or(State{});
		}

		enum class Say : std::uint8_t
		{
			kNothing,
			kFirst,  // it waits from now on: for the log
			kTell,   // it has waited for TELL_AFTER: the player is told for whom, once
		};

		// Each time the stage is looked at and waits for its doer.
		Say Waits(Stage a_stage, Clock::time_point a_now)
		{
			const auto [it, first] = waits.try_emplace(a_stage, Wait{ next, a_now, false });
			if (first) {
				++next;
				return Say::kFirst;
			}
			if (it->second.told || a_now - it->second.since < TELL_AFTER) {
				return Say::kNothing;
			}
			it->second.told = true;
			return Say::kTell;
		}

		// A stage of another quest, by the same doer, waited for them before this one and isn't set here yet: this one waits
		// behind it. Within a quest its own order does that, and StoryShare::Keeps.
		bool Behind(Stage a_stage, std::uint32_t a_player) const
		{
			const auto mine = waits.find(a_stage);
			return std::ranges::any_of(waits, [&](const auto& w) {
				return w.first.quest != a_stage.quest && (mine == waits.end() || w.second.order < mine->second.order) && WordOf(w.first, a_player);
			});
		}

		// Set here.
		void Done(Stage a_stage)
		{
			said.erase(a_stage);
			waits.erase(a_stage);
		}

		// Each poll. a_waits(Stage): it is still to be set here.
		template <class Still>
		void Tidy(Clock::time_point a_now, Still&& a_waits)
		{
			std::erase_if(waits, [&](const auto& w) { return !a_waits(w.first); });
			std::erase_if(said, [&](auto& s) {
				std::erase_if(s.second, [&](const auto& w) { return w.second.step != StoryStep::kRuns && a_now - w.second.at >= KEPT && !a_waits(s.first); });
				return s.second.empty();
			});
		}

		// This player loaded a save: the stages come again as those of long ago, and only a script that goes on now says otherwise.
		void Loaded()
		{
			waits.clear();
			std::erase_if(said, [](auto& s) {
				std::erase_if(s.second, [](const auto& w) { return w.second.step != StoryStep::kRuns; });
				return s.second.empty();
			});
		}

		void Clear()
		{
			said.clear();
			waits.clear();
		}

	private:
		struct Word
		{
			StoryStep         step = StoryStep::kRuns;
			Clock::time_point at{};
		};
		struct Wait
		{
			std::uint64_t     order = 0;
			Clock::time_point since{};
			bool              told = false;
		};

		const std::pair<const std::uint32_t, Word>* WordOf(const Stage& a_stage, std::uint32_t a_player) const
		{
			const auto it = said.find(a_stage);
			if (it == said.end() || it->second.empty()) {
				return nullptr;
			}
			const auto by = a_player ? it->second.find(a_player) : it->second.begin();
			return by == it->second.end() ? nullptr : &*by;
		}

		std::map<Stage, std::map<std::uint32_t, Word>> said;  // by player
		std::map<Stage, Wait>                          waits;
		std::uint64_t                                  next = 0;
	};
}
