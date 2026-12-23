#include "Test.h"

#include "game/StageMoves.h"

#include <map>
#include <optional>
#include <set>
#include <vector>

// A quest mod's stage that moves the players only after something the doer has to see to: their friends stay until it moves
// the doer, and go nowhere alone if it never does (src/game/StageMoves.h). The doer's game, its script and up to three
// friends' games are played here second by second. The quests are made up.

namespace
{
	using namespace std::chrono_literals;
	using namespace StageMoves;
	using Protocol::StoryMove;
	using Protocol::StoryStage;
	using StoryRules::DoersMove;
	using StoryRules::Judge;
	using StoryRules::Situation;
	using StoryRules::Verdict;

	constexpr std::uint32_t QUEST = 0x07000800, OTHER = 0x07000801, SCENE = 0x07000900, DOER = 2, SECOND = 5;
	const Clock::time_point T0{ 1h };
	const Doer::Place       CITY{ 0x1E47, 0, 0.0f, 0.0f, 0.0f }, AWAY{ 0x2A728, 0, 0.0f, 0.0f, 0.0f };

	Caller ByStage(std::uint16_t a_stage, std::uint32_t a_quest = QUEST) { return { Root::kStage, a_quest, a_quest, a_stage }; }

	StoryMove Word(std::uint16_t a_stage, StoryStep a_step, std::uint32_t a_player = DOER, std::uint32_t a_quest = QUEST)
	{
		return { a_player, 1, a_step, a_quest, a_quest, 0, 0, 0.0f, 0.0f, 0.0f, a_stage };
	}

	// One friend's game, with the stages that wait in it, lowest first within a quest as StageLog::Queue has them.
	struct Friend
	{
		struct Waiting
		{
			std::uint32_t player = DOER;
			bool          live = true;
		};
		Friends                          said;
		std::map<Stage, Waiting>         waiting;
		std::map<Stage, Verdict>         set;  // what became of each
		std::vector<Stage>               order;
		std::vector<Clock::time_point>   told;
		std::optional<Clock::time_point> warnedAt;
		bool                             leavesOut = true;

		void Came(Stage a_stage, bool a_live = true, std::uint32_t a_player = DOER) { waiting[a_stage] = { a_player, a_live }; }

		// As QuestSync's JudgeStory.
		void Look(Clock::time_point a_now)
		{
			std::set<std::uint32_t> done;
			for (auto it = waiting.begin(); it != waiting.end();) {
				auto& [stage, w] = *it;
				if (!done.insert(stage.quest).second) {
					++it;
					continue;  // its quest's next one waits
				}
				if (!w.live) {
					if (const auto by = said.LiveBy(stage)) {
						w = { by, true };
					}
				}
				const std::array one{ stage };
				Situation        here{ .live = w.live, .callsLeftOut = leavesOut };
				here.doer = !w.live ? DoersMove::kUnknown : said.Behind(stage, w.player) ? DoersMove::kRuns : said.Of(one, w.player).what;
				if (warnedAt) {
					here.warned = a_now - *warnedAt;
				}
				const auto verdict = Judge(StoryStage{ stage.stage, StoryStage::kMoves, 10 }, here);
				if (verdict == Verdict::kDoerWaits) {
					if (said.Waits(stage, a_now) == Friends::Say::kTell) {
						told.push_back(a_now);
					}
				} else if (verdict == Verdict::kWarn) {
					warnedAt = a_now;
				} else if (verdict == Verdict::kSet || verdict == Verdict::kSetStaying) {
					set[stage] = verdict;
					order.push_back(stage);
					said.Done(stage);
					it = waiting.erase(it);
					continue;
				}
				++it;
			}
			said.Tidy(a_now, [&](const Stage& s) { return waiting.contains(s); });
		}
	};

	// The doer's game: which scripts run, and where they stand.
	struct Playing
	{
		Doer                                                    doer;
		std::set<Stage>                                         running;
		std::map<std::uint32_t, std::vector<std::uint32_t>>     scenes;
		Doer::Place                                             at = CITY;
		bool                                                    dead = false;
		Clock::duration                                         plays = 1s;  // each poll

		std::vector<Doer::Told> Poll()
		{
			return doer.Poll(
				plays, dead, at,
				[&](const Stage& s) { return s.stage == StoryRuns::Book::ANY ? std::ranges::any_of(running, [&](const Stage& r) { return r.quest == s.quest; }) : running.contains(s); },
				[&](std::uint32_t q) { return scenes[q]; });
		}

		// A stage's script begins, and QuestSync reports the stage: the word ahead of it, if any.
		bool Does(std::uint16_t a_stage, Clock::time_point a_now, std::uint32_t a_quest = QUEST, Clock::duration a_waits = {})
		{
			doer.Began({ a_quest, a_stage }, a_now);
			running.insert({ a_quest, a_stage });
			return doer.Reports({ a_quest, a_stage }, a_waits);
		}
	};

	std::optional<StoryStep> Only(const std::vector<Doer::Told>& a_told, std::uint16_t a_stage)
	{
		return a_told.size() == 1 && a_told[0].stage == Stage{ QUEST, a_stage } ? std::optional{ a_told[0].step } : std::nullopt;
	}
}

TEST("stage moves: the doer looks at an item for 60 s, and every friend stays put until the script takes the doer away")
{
	Playing game;
	Friend  one, two;
	auto    now = T0;
	REQUIRE(game.Does(50, now));
	for (auto* f : { &one, &two }) {
		f->said.Heard(Word(50, StoryStep::kRuns), now);
		f->Came({ QUEST, 50 });
	}
	game.plays = 0s;  // the item's menu stops the doer's game, its Utility.Wait with it
	for (; now < T0 + 60s; now += 1s) {
		CHECK(game.Poll().empty());
		for (auto* f : { &one, &two }) {
			f->Look(now);
			CHECK(f->set.empty() && !f->warnedAt);  // not even warned: nothing takes them along yet
		}
	}
	game.plays = 1s;
	game.doer.Moves(ByStage(50));
	REQUIRE(Only(game.Poll(), 50) == StoryStep::kBegun);
	for (auto* f : { &one, &two }) {
		f->said.Heard(Word(50, StoryStep::kBegun), now);
		for (auto t = now; t <= now + 10s; t += 1s) {
			CHECK(f->set.empty());
			f->Look(t);
		}
		CHECK(f->set[(Stage{ QUEST, 50 })] == Verdict::kSet);  // with its move, warned 10 s ahead as ever
		CHECK(f->told.empty());
	}
	CHECK(!game.doer.Any());
}

TEST("stage moves: a script that moved the doer before the stage was reported is waited for by nobody")
{
	Playing game;
	game.doer.Began({ QUEST, 50 }, T0);
	game.running.insert({ QUEST, 50 });
	game.doer.Moves(ByStage(50));
	CHECK(!game.doer.Reports({ QUEST, 50 }, 0s));
	CHECK(game.Poll().empty());
	CHECK(!game.doer.Reports({ QUEST, 60 }, 0s));  // never seen to begin: nothing is said of it
	Friend f;
	f.Came({ QUEST, 50 });
	f.Look(T0);
	CHECK(f.warnedAt == T0);
}

TEST("stage moves: a script that ends without a move sets the rest of the stage in the friend's game, and carries nobody off")
{
	Playing game;
	REQUIRE(game.Does(50, T0, QUEST, 20s));
	for (int k = 0; k < 5; ++k) {
		CHECK(game.Poll().empty());
	}
	game.running.clear();
	std::optional<int> endedAt;
	for (int k = 5; k < 60 && !endedAt; ++k) {
		if (const auto told = game.Poll(); !told.empty()) {
			CHECK(Only(told, 50) == StoryStep::kEnded);
			endedAt = k;
		}
	}
	CHECK(endedAt == 19);  // what it is known to wait for, and time enough for something it set off to begin
	Friend f;
	f.said.Heard(Word(50, StoryStep::kRuns), T0);
	f.Came({ QUEST, 50 });
	f.Look(T0);
	f.said.Heard(Word(50, StoryStep::kEnded), T0 + 20s);
	f.Look(T0 + 20s);
	CHECK(f.set[(Stage{ QUEST, 50 })] == Verdict::kSetStaying);
	CHECK(!f.warnedAt);
}

TEST("stage moves: what a stage sets off may move the doer later, and then it is the stage's move")
{
	// It sets another stage, which moves.
	Playing game;
	REQUIRE(game.Does(50, T0));
	game.doer.Sets(ByStage(50), { OTHER, 10 });
	game.running = { { OTHER, 10 } };
	for (int k = 0; k < 30; ++k) {
		CHECK(game.Poll().empty());
	}
	game.doer.Moves(ByStage(20, OTHER));  // one it didn't set: another story's
	CHECK(game.Poll().empty());
	game.doer.Moves(ByStage(10, OTHER));
	CHECK(Only(game.Poll(), 50) == StoryStep::kBegun);

	// It starts a scene, which moves in its last phase. One that played before is not its doing.
	Playing scene;
	scene.doer.Began({ QUEST, 50 }, T0, std::vector{ SCENE + 1 });
	scene.scenes[QUEST] = { SCENE + 1, SCENE };
	REQUIRE(scene.doer.Reports({ QUEST, 50 }, 0s));
	for (int k = 0; k < 120; ++k) {
		CHECK(scene.Poll().empty());
	}
	scene.doer.Moves({ Root::kScene, SCENE + 1, QUEST });
	CHECK(scene.Poll().empty());
	scene.doer.Moves({ Root::kScene, SCENE, QUEST });
	CHECK(Only(scene.Poll(), 50) == StoryStep::kBegun);

	// It starts a quest, whose first stage moves; and a timer, whose caller nobody can tell.
	Playing quest;
	REQUIRE(quest.Does(50, T0));
	quest.doer.Sets(ByStage(50), { OTHER, StoryRuns::Book::ANY });
	quest.doer.Moves(ByStage(0, OTHER));
	CHECK(Only(quest.Poll(), 50) == StoryStep::kBegun);
	Playing timer;
	REQUIRE(timer.Does(50, T0));
	timer.doer.Moves({});
	CHECK(Only(timer.Poll(), 50) == StoryStep::kBegun);
}

TEST("stage moves: the doer leaves, or their game crashes, and the friend's wait ends without a move")
{
	Friend f;
	f.said.Heard(Word(50, StoryStep::kRuns), T0);
	f.Came({ QUEST, 50 });
	f.Look(T0);
	CHECK(f.said.Left(SECOND, T0 + 5s) == 0);  // somebody else
	f.Look(T0 + 5s);
	CHECK(f.set.empty());
	CHECK(f.said.Left(DOER, T0 + 40s) == 1);  // a crash is a leave: the server says it once the link is dead
	f.Look(T0 + 40s);
	CHECK(f.set[(Stage{ QUEST, 50 })] == Verdict::kSetStaying);
	// One already on their way as they leave is as before.
	Friend g;
	g.said.Heard(Word(50, StoryStep::kRuns), T0);
	g.said.Heard(Word(50, StoryStep::kBegun), T0 + 1s);
	CHECK(g.said.Left(DOER, T0 + 2s) == 0);
}

TEST("stage moves: the doer loads a save, or dies and comes back elsewhere, and the wait ends; up again on the spot, it goes on")
{
	Playing game;
	REQUIRE(game.Does(50, T0));
	game.doer.Began({ QUEST, 60 }, T0);  // not reported yet: nobody waits
	const auto told = game.doer.Loaded();
	CHECK(Only(told, 50) == StoryStep::kEnded);
	CHECK(!game.doer.Any());

	Playing fell;
	REQUIRE(fell.Does(50, T0));
	fell.dead = true;
	CHECK(fell.Poll().empty());
	fell.dead = false;
	for (int k = 0; k < 30; ++k) {
		CHECK(fell.Poll().empty());  // helped up: the script still runs
	}
	fell.dead = true;
	CHECK(fell.Poll().empty());
	fell.dead = false;
	fell.at = AWAY;
	CHECK(Only(fell.Poll(), 50) == StoryStep::kEnded);
}

TEST("stage moves: a friend who joins during the wait, or loads a save in it, waits as the others do and goes along")
{
	Friend late;
	late.said.Heard(Word(50, StoryStep::kRuns), T0);  // the server's word, ahead of the stages done
	late.Came({ QUEST, 40 }, false);
	late.Came({ QUEST, 50 }, false);
	late.Look(T0);
	CHECK(late.set[(Stage{ QUEST, 40 })] == Verdict::kSetStaying);  // long ago
	late.Look(T0 + 1s);
	late.Look(T0 + 30s);
	CHECK(!late.set.contains({ QUEST, 50 }));
	// they load a save: the stages come again as those of long ago
	late.said.Loaded();
	late.waiting.clear();
	late.Came({ QUEST, 50 }, false);
	late.Look(T0 + 40s);
	CHECK(!late.set.contains({ QUEST, 50 }));
	late.said.Heard(Word(50, StoryStep::kBegun), T0 + 60s);
	late.Look(T0 + 60s);
	late.Look(T0 + 70s);
	CHECK(late.set[(Stage{ QUEST, 50 })] == Verdict::kSet);
	// Loaded after it was over: history.
	late.said.Heard(Word(50, StoryStep::kBegun), T0 + 71s);
	late.said.Loaded();
	late.Came({ QUEST, 50 }, false);
	late.Look(T0 + 80s);
	CHECK(late.set[(Stage{ QUEST, 50 })] == Verdict::kSetStaying);
}

TEST("stage moves: of two that move one after the other, neither overtakes the other, in one quest or two")
{
	const Stage first{ QUEST, 50 };
	for (const auto& second : { Stage{ QUEST, 60 }, Stage{ OTHER, 10 }, Stage{ QUEST - 1, 10 } }) {
		Friend f;
		f.said.Heard(Word(50, StoryStep::kRuns), T0);
		f.Came(first);
		f.Look(T0);
		// the second one is done and over with while the first still shows its item
		f.said.Heard(Word(second.stage, StoryStep::kRuns, DOER, second.quest), T0 + 1s);
		f.Came(second);
		f.said.Heard(Word(second.stage, StoryStep::kBegun, DOER, second.quest), T0 + 2s);
		for (auto t = T0 + 1s; t < T0 + 60s; t += 1s) {
			f.Look(t);
		}
		CHECK(f.set.empty());
		f.said.Heard(Word(50, StoryStep::kBegun), T0 + 60s);
		for (auto t = T0 + 60s; t < T0 + 100s; t += 1s) {
			f.Look(t);
		}
		CHECK((f.order == std::vector{ first, second }));
	}
	// Another player's stage waits behind nobody but its own doer.
	Friend f;
	f.said.Heard(Word(50, StoryStep::kRuns), T0);
	f.Came(first);
	f.Look(T0);
	f.Came({ OTHER, 10 }, true, SECOND);
	for (auto t = T0; t < T0 + 20s; t += 1s) {
		f.Look(t);
	}
	CHECK((f.order == std::vector{ Stage{ OTHER, 10 } }));
}

TEST("stage moves: the wait has no end of its own, and after three minutes the player is told once for whom they wait")
{
	Friend f;
	f.said.Heard(Word(50, StoryStep::kRuns), T0);
	f.Came({ QUEST, 50 });
	for (auto t = T0; t < T0 + 2h; t += 1s) {
		f.Look(t);
	}
	CHECK(f.set.empty());
	CHECK((f.told == std::vector{ T0 + 180s }));
	const std::array one{ Stage{ QUEST, 50 } };
	CHECK(f.said.Of(one, DOER).player == DOER);
}

TEST("stage moves: without the watch on the script's calls a stage that moved nobody is set as before, and words on stages long set are forgotten")
{
	Friend f;
	f.leavesOut = false;
	f.said.Heard(Word(50, StoryStep::kEnded), T0);
	f.Came({ QUEST, 50 });
	f.Look(T0);
	CHECK(f.warnedAt == T0);
	f.waiting.clear();
	f.Look(T0 + Friends::KEPT);
	const std::array one{ Stage{ QUEST, 50 } };
	CHECK(f.said.Of(one, DOER).player == 0);
	// A stage that starts its quest is judged with the ones the start runs first: one of them still running holds them all.
	f.said.Heard(Word(0, StoryStep::kRuns), T0);
	f.said.Heard(Word(20, StoryStep::kEnded), T0);
	const std::array both{ Stage{ QUEST, 0 }, Stage{ QUEST, 20 } };
	CHECK(f.said.Of(both, DOER).what == DoersMove::kRuns);
	f.said.Heard(Word(0, StoryStep::kEnded), T0);
	CHECK(f.said.Of(both, DOER).what == DoersMove::kStayed);
	f.said.Heard(Word(0, StoryStep::kBegun), T0);
	CHECK(f.said.Of(both, DOER).what == DoersMove::kUnknown);
}
