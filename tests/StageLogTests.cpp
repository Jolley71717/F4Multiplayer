#include "Test.h"

#include "game/SceneHang.h"
#include "game/StageLog.h"
#include "game/StageRules.h"
#include "game/StoryRules.h"

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace
{
	using StageLog::Clock;
	using Stage = StageLog::Queue::Stage;
	using namespace std::chrono_literals;

	constexpr std::uint32_t MQ102 = 0x0001CC2A;
	constexpr std::uint32_t MQ103 = 0x0001CC2B;
	constexpr std::uint32_t MQ104 = 0x0001F25E;
	constexpr std::uint32_t MQ105 = 0x000229E6;
	constexpr std::uint32_t MQ206 = 0x000B1752;
	constexpr std::uint32_t MQ207 = 0x000229EC;
	constexpr std::uint32_t SIDE = 0x0001ED86;

	// A game's quests as the queue sees them. A stage set through the console runs at the next Tick, as
	// in the game, where it is set a moment later; a stage's script runs then too (onStage).
	struct FakeGame
	{
		struct Record
		{
			std::uint16_t           flags = StageLog::QUEST_RUNNING;
			std::uint16_t           current = 0;
			std::set<std::uint16_t> done;
			std::set<std::uint16_t> missing;  // stages this quest doesn't have: setting them does nothing
		};

		std::map<std::uint32_t, Record>                                quests;
		std::vector<Stage>                                             set;       // what the queue set, in order
		std::vector<Stage>                                             commands;  // not run yet
		std::function<void(std::uint32_t, std::uint16_t)>              onStage;
		bool                                                           busy = false;
		std::set<std::uint32_t>                                        startable;  // not running, and a friend's stage starts them (Quest::kStart)
		std::set<std::uint32_t>                                        wontStart;  // ... but setting a stage here doesn't start it (its place isn't loaded)
		std::map<std::pair<std::uint32_t, std::uint16_t>, StageLog::Set> verdicts;  // kSet if not here
		std::map<std::pair<std::uint32_t, std::uint16_t>, Clock::duration> holds;
		std::set<std::pair<std::uint32_t, std::uint16_t>>              setsAnother;  // stages whose script sets another quest's
		std::set<std::pair<std::uint32_t, std::uint16_t>>              scripts;      // stages whose script the game says runs now

		bool Runs(std::uint32_t a_quest, std::uint16_t a_stage) const { return scripts.contains({ a_quest, a_stage }); }

		bool Running(std::uint32_t a_quest) { return (quests[a_quest].flags & StageLog::QUEST_RUNNING) != 0; }

		void SetStage(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			auto& quest = quests[a_quest];
			if (!(quest.flags & StageLog::QUEST_RUNNING) && startable.contains(a_quest) && !wontStart.contains(a_quest)) {
				quest.flags |= StageLog::QUEST_RUNNING;  // SetStage starts a quest that isn't running
			}
			if (!(quest.flags & StageLog::QUEST_RUNNING) || quest.missing.contains(a_stage) || quest.done.contains(a_stage)) {
				return;
			}
			quest.done.insert(a_stage);
			quest.current = (std::max)(quest.current, a_stage);
			if (onStage) {
				onStage(a_quest, a_stage);
			}
		}

		void Tick()
		{
			for (const auto& command : std::exchange(commands, {})) {
				SetStage(command.quest, command.stage);
			}
		}

		// The queue's view of this game.
		StageLog::Quest Quest(std::uint32_t a_quest)
		{
			const auto it = quests.find(a_quest);
			if (it == quests.end() || StageLog::Finished(it->second.flags)) {
				return StageLog::Quest::kGone;
			}
			if (!(it->second.flags & StageLog::QUEST_RUNNING) && startable.contains(a_quest)) {
				return busy ? StageLog::Quest::kWait : StageLog::Quest::kStart;
			}
			return !(it->second.flags & StageLog::QUEST_RUNNING) || busy ? StageLog::Quest::kWait : StageLog::Quest::kReady;
		}

		bool Settled(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			const auto& quest = quests.at(a_quest);
			return quest.done.contains(a_stage) || a_stage <= quest.current;
		}

		StageLog::Set Set(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			if (const auto it = verdicts.find({ a_quest, a_stage }); it != verdicts.end() && it->second != StageLog::Set::kSet) {
				return it->second;
			}
			set.push_back({ a_quest, a_stage });
			commands.push_back({ a_quest, a_stage });
			return StageLog::Set::kSet;
		}

		Clock::duration Hold(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			const auto it = holds.find({ a_quest, a_stage });
			return it != holds.end() ? it->second : Clock::duration::zero();
		}

		bool SetsAnother(std::uint32_t a_quest, std::uint16_t a_stage) { return setsAnother.contains({ a_quest, a_stage }); }

		// what each of those sets, where the test says
		std::map<std::pair<std::uint32_t, std::uint16_t>, std::vector<std::pair<std::uint32_t, std::uint16_t>>> targets;
		template <class Fn>
		void ForTargets(std::uint32_t a_quest, std::uint16_t a_stage, Fn&& a_fn)
		{
			if (const auto it = targets.find({ a_quest, a_stage }); it != targets.end()) {
				for (const auto& [quest, stage] : it->second) {
					a_fn(quest, stage);
				}
			}
		}

		std::vector<Stage> Poll(StageLog::Queue& a_queue, Clock::time_point a_now, bool a_paused = false) { return a_queue.Poll(a_now, *this, a_paused); }

		// Polls and runs the console until nothing is waiting (or a_polls run out).
		void Run(StageLog::Queue& a_queue, Clock::time_point& a_now, int a_polls = 50)
		{
			for (int i = 0; i < a_polls && a_queue.Size() > 0; ++i) {
				Poll(a_queue, a_now);
				Tick();
				a_now += 500ms;
			}
		}
	};

	// One whose stages come after higher ones of their quest (Poll's After). Those read settled only once done, as their
	// objective is open by then.
	struct LateGame : FakeGame
	{
		std::map<std::uint16_t, std::vector<std::uint16_t>> after;

		std::vector<std::uint16_t> After(std::uint32_t, std::uint16_t a_stage) const
		{
			const auto it = after.find(a_stage);
			return it != after.end() ? it->second : std::vector<std::uint16_t>{};
		}
		std::map<std::uint16_t, std::uint16_t> until;
		std::optional<std::uint16_t> LateUntil(std::uint32_t, std::uint16_t a_stage) const
		{
			const auto it = until.find(a_stage);
			return it != until.end() ? std::optional{ it->second } : std::nullopt;
		}
		bool Scripted(std::uint32_t a_quest, std::uint16_t a_stage) const { return scripts.contains({ a_quest, a_stage }); }
		bool Settled(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			const auto& quest = quests.at(a_quest);
			const auto  it = after.find(a_stage);
			const bool  open = it != after.end() && std::ranges::any_of(it->second, [&](std::uint16_t s) { return quest.done.contains(s) && !scripts.contains({ a_quest, s }); });
			return quest.done.contains(a_stage) || (a_stage <= quest.current && !open);
		}
		void Turns(StageLog::Queue& a_queue, Clock::time_point& a_now, int a_polls)
		{
			for (int i = 0; i < a_polls; ++i) {
				a_queue.Poll(a_now, *this);
				Tick();
				a_now += 500ms;
			}
		}
		std::vector<std::uint16_t> Order() const
		{
			std::vector<std::uint16_t> stages;
			for (const auto& s : set) {
				stages.push_back(s.stage);
			}
			return stages;
		}
	};

	Clock::time_point Start()
	{
		return Clock::time_point{} + std::chrono::hours(1);
	}
}

TEST("stage log: newly done stages are each reported once, ascending")
{
	StageLog::Stages known;
	CHECK((StageLog::NewlyDone(known, { 10, 5 }) == StageLog::Stages{ 5, 10 }));
	CHECK((known == StageLog::Stages{ 5, 10 }));
	CHECK(StageLog::NewlyDone(known, { 5, 10 }).empty());
	CHECK((StageLog::NewlyDone(known, { 12, 5, 10 }) == StageLog::Stages{ 12 }));
	// A stage's script set an earlier stage (MQ104's 17 sets 12): still new, still reported.
	CHECK((StageLog::NewlyDone(known, { 5, 10, 12, 3 }) == StageLog::Stages{ 3 }));
	// Two stages in one look (a stage whose script moves the quest on at once), and a repeat.
	CHECK((StageLog::NewlyDone(known, { 3, 5, 10, 12, 1000, 210, 210 }) == StageLog::Stages{ 210, 1000 }));
	CHECK((known == StageLog::Stages{ 3, 5, 10, 12, 210, 1000 }));
}

TEST("stage log: a reset quest's stages count again once done again")
{
	StageLog::Stages known{ 10, 20 };
	CHECK(StageLog::NewlyDone(known, {}).empty());
	CHECK(known.empty());
	CHECK((StageLog::NewlyDone(known, { 10 }) == StageLog::Stages{ 10 }));
}

TEST("stage log: a stage set from another player is known, in order, once")
{
	StageLog::Stages known{ 10, 30 };
	StageLog::Insert(known, 20);
	StageLog::Insert(known, 20);
	StageLog::Insert(known, 40);
	StageLog::Insert(known, 5);
	CHECK((known == StageLog::Stages{ 5, 10, 20, 30, 40 }));
	CHECK(StageLog::NewlyDone(known, { 5, 10, 20, 30, 40 }).empty());
}

TEST("stage log: a stage set here from a friend's is not newly done here, whether a look reads the quest before the console has run it or not")
{
	const auto t = Start();
	for (const bool between : { false, true }) {
		StageLog::Stages  known{ 10 };
		StageLog::SetHere setHere;
		const auto        look = [&](StageLog::Stages a_done, auto a_after) {
			auto fresh = StageLog::NewlyDone(known, std::move(a_done));
			setHere.TakeOut(1, fresh, known, t + a_after);
			return fresh;
		};
		StageLog::Insert(known, 15);
		setHere.Note(1, 15, t);
		if (between) {
			CHECK(look({ 10 }, 100ms).empty());
			CHECK((look({ 10, 12 }, 200ms) == StageLog::Stages{ 12 }));  // another's own stage meanwhile is as new as ever
		}
		CHECK((look({ 10, 12, 15, 20 }, 300ms) == (between ? StageLog::Stages{ 20 } : StageLog::Stages{ 12, 20 })));  // what its script set is new
		// Seen done, it is no longer waited for: the quest reset and played again here is this game's.
		CHECK(look({}, 400ms).empty());
		CHECK((look({ 15 }, 500ms) == StageLog::Stages{ 15 }));
	}
}

TEST("stage log: a friend's stage the console never set is forgotten after a while, another quest's stage is no matter, and a load forgets all")
{
	const auto        t = Start();
	StageLog::SetHere setHere;
	const auto        left = [&](std::uint32_t a_quest, auto a_after) {
		StageLog::Stages fresh{ 15 };
		setHere.TakeOut(a_quest, fresh, { 15 }, t + a_after);
		return fresh.size();
	};
	setHere.Note(1, 15, t);
	CHECK(left(2, 1s) == 1);
	CHECK(left(1, StageLog::SetHere::KEPT) == 1);
	setHere.Note(1, 15, t);
	CHECK(left(1, StageLog::SetHere::KEPT - 1ms) == 0);
	setHere.Note(1, 15, t);
	setHere.Clear();
	CHECK(left(1, 1s) == 1);
}

TEST("stage log: a quest is finished only once it is completed and stopped")
{
	CHECK(!StageLog::Finished(0));
	CHECK(!StageLog::Finished(StageLog::QUEST_RUNNING));
	CHECK(!StageLog::Finished(StageLog::QUEST_RUNNING | StageLog::QUEST_COMPLETED));
	CHECK(StageLog::Finished(StageLog::QUEST_COMPLETED));
}

TEST("stage queue: stages are set lowest first, the next once the last reads done")
{
	FakeGame game;
	game.quests[SIDE].current = 5;
	StageLog::Queue queue;
	// The session's list is in the order the stages were reported, not their order.
	CHECK(queue.Add(SIDE, 30));
	CHECK(queue.Add(SIDE, 10));
	CHECK(queue.Add(SIDE, 20));
	CHECK(!queue.Add(SIDE, 20));
	CHECK(queue.Size() == 3);
	CHECK(queue.Contains(SIDE, 20));
	CHECK(!queue.Contains(SIDE, 40));

	auto now = Start();
	game.Poll(queue, now);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 } }));
	CHECK(queue.Setting() == 1);
	// Not done yet (the console runs it a moment later): nothing more is set.
	game.Poll(queue, now + 500ms);
	CHECK(game.set.size() == 1);
	CHECK((queue.Waiting(SIDE) == StageLog::Stages{ 10, 20, 30 }));

	game.Tick();
	game.Run(queue, now);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 }, { SIDE, 20 }, { SIDE, 30 } }));
	CHECK(queue.Size() == 0);
	CHECK(queue.Setting() == 0);
	CHECK((game.quests[SIDE].done == std::set<std::uint16_t>{ 10, 20, 30 }));
}

TEST("stage queue: a stage whose script runs on for as long as nobody can tell is not overtaken by its quest's next, and holds no other quest")
{
	FakeGame game;
	game.quests[SIDE].current = 5;
	game.quests[MQ104].current = 5;
	game.onStage = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
		if (a_quest == SIDE && a_stage == 10) {
			game.scripts.insert({ SIDE, 10 });  // waits a property's time, then takes the controls; 20 gives them back
		}
	};
	StageLog::Queue queue;
	queue.Add(SIDE, 10);
	queue.Add(SIDE, 20);
	queue.Add(MQ104, 10);
	auto now = Start();
	for (int k = 0; k < 60; ++k) {  // 30 s
		game.Poll(queue, now += 500ms);
		game.Tick();
	}
	CHECK(!game.quests[SIDE].done.contains(20));
	CHECK(game.quests[MQ104].done.contains(10));
	game.scripts.clear();
	for (int k = 0; k < 3; ++k) {
		game.Poll(queue, now += 500ms);
		game.Tick();
	}
	CHECK(game.quests[SIDE].done.contains(20));

	// One that waits for that very stage: not for good.
	game.quests[SIDE] = { .current = 5 };
	queue.Add(SIDE, 10);
	queue.Add(SIDE, 20);
	const auto from = now;
	while (!game.quests[SIDE].done.contains(20)) {
		game.Poll(queue, now += 500ms);
		game.Tick();
		REQUIRE(now - from < 90s);
	}
	CHECK(now - from >= StageLog::Queue::MAX_SCRIPT);
}

TEST("stage queue: a quest another quest's stage starts gets its stages then (MQ104 210 starts MQ105)")
{
	FakeGame game;
	game.quests[MQ104].current = 205;
	game.quests[MQ105].flags = 0;
	// MQ104's stage 210: starts MQ105 at 10, then MQ104 is done.
	game.onStage = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
		if (a_quest == MQ104 && a_stage == 210) {
			game.quests[MQ105].flags = StageLog::QUEST_RUNNING;
			game.SetStage(MQ105, 10);
			game.SetStage(MQ104, 1000);
			game.quests[MQ104].flags = StageLog::QUEST_COMPLETED;
		}
	};
	StageLog::Queue queue;
	// As the other game reported them: MQ104's last stages, and MQ105's that its 210 started.
	for (const auto& [quest, stage] : std::vector<Stage>{ { MQ104, 210 }, { MQ104, 1000 }, { MQ105, 10 }, { MQ105, 20 }, { MQ105, 30 } }) {
		CHECK(queue.Add(quest, stage));
	}

	auto now = Start();
	game.Poll(queue, now);
	// MQ105 isn't running here yet: its stages wait, they aren't dropped.
	CHECK((game.set == std::vector<Stage>{ { MQ104, 210 } }));
	CHECK((queue.Waiting(MQ105) == StageLog::Stages{ 10, 20, 30 }));

	game.Tick();
	game.Run(queue, now);
	// MQ104's 1000 and MQ105's 10 came with 210; the rest of MQ105 follows.
	CHECK((game.set == std::vector<Stage>{ { MQ104, 210 }, { MQ105, 20 }, { MQ105, 30 } }));
	CHECK(queue.Size() == 0);
	CHECK(game.quests[MQ105].current == 30);
}

TEST("stage queue: a stage that completes its quest but leaves it running doesn't drop the stages after it (MQ102 65)")
{
	FakeGame game;
	game.quests[MQ102].current = 60;
	game.quests[MQ103].flags = 0;
	game.onStage = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
		if (a_quest == MQ102 && a_stage == 65) {
			game.quests[MQ102].flags |= StageLog::QUEST_COMPLETED;  // the Complete Quest log entry: still running
		} else if (a_quest == MQ102 && a_stage == 150) {
			game.quests[MQ103].flags = StageLog::QUEST_RUNNING;
			game.SetStage(MQ103, 10);
		} else if (a_quest == MQ102 && a_stage == 200) {
			game.quests[MQ102].flags = StageLog::QUEST_COMPLETED;  // Stop()
		}
	};
	StageLog::Queue queue;
	for (const auto stage : { 61, 62, 65, 70, 90, 150, 200 }) {
		queue.Add(MQ102, static_cast<std::uint16_t>(stage));
	}
	queue.Add(MQ103, 10);
	queue.Add(MQ103, 20);

	auto now = Start();
	game.Run(queue, now);
	CHECK((game.set == std::vector<Stage>{ { MQ102, 61 }, { MQ102, 62 }, { MQ102, 65 }, { MQ102, 70 }, { MQ102, 90 }, { MQ102, 150 }, { MQ102, 200 }, { MQ103, 20 } }));
	CHECK(queue.Size() == 0);
	CHECK(game.quests[MQ103].current == 20);
	// Once it is stopped too, whatever else comes for it is dropped.
	queue.Add(MQ102, 300);
	game.Poll(queue, now);
	CHECK(queue.Size() == 0);
}

TEST("stage queue: a stage that never reads done is given up on after the timeout, then the next goes")
{
	FakeGame game;
	game.quests[SIDE].missing = { 50 };
	StageLog::Queue queue;
	queue.Add(SIDE, 50);
	queue.Add(SIDE, 60);

	const auto start = Start();
	CHECK(game.Poll(queue, start).empty());
	game.Tick();
	CHECK(game.Poll(queue, start + 4s).empty());
	CHECK(game.set.size() == 1);
	const auto gaveUp = game.Poll(queue, start + StageLog::Queue::TIMEOUT);
	CHECK((gaveUp == std::vector<Stage>{ { SIDE, 50 } }));
	CHECK((game.set == std::vector<Stage>{ { SIDE, 50 }, { SIDE, 60 } }));
	game.Tick();
	game.Poll(queue, start + StageLog::Queue::TIMEOUT + 500ms);
	CHECK(queue.Size() == 0);
}

TEST("stage queue: stages done here or already passed are dropped, and a finished quest's all")
{
	FakeGame game;
	game.quests[SIDE].current = 40;
	game.quests[SIDE].done = { 10, 40, 45 };
	game.quests[MQ104].flags = StageLog::QUEST_COMPLETED;
	StageLog::Queue queue;
	for (const auto stage : StageLog::Stages{ 20, 30, 40, 45, 50 }) {
		queue.Add(SIDE, stage);
	}
	queue.Add(MQ104, 300);
	queue.Add(0x00ABCDEF, 10);  // a quest this game doesn't have
	CHECK(queue.Size() == 7);

	game.Poll(queue, Start());
	CHECK((game.set == std::vector<Stage>{ { SIDE, 50 } }));
	CHECK(queue.Size() == 1);
	CHECK(queue.Waiting(MQ104).empty());
}

TEST("stage queue: a quest not started here keeps its stages; what it reached by itself is dropped once it starts")
{
	FakeGame game;
	game.quests[SIDE].flags = 0;
	StageLog::Queue queue;
	for (const auto stage : StageLog::Stages{ 10, 20, 30 }) {
		queue.Add(SIDE, stage);
	}
	auto now = Start();
	for (int i = 0; i < 10; ++i) {
		game.Poll(queue, now);
		now += 1s;
	}
	CHECK(game.set.empty());
	CHECK(queue.Size() == 3);
	// The player starts it and gets to 20 on their own.
	game.quests[SIDE].flags = StageLog::QUEST_RUNNING;
	game.SetStage(SIDE, 20);
	game.Run(queue, now);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 30 } }));
	CHECK(queue.Size() == 0);
}

TEST("stage queue: nothing is set while the player is busy, and it waits")
{
	FakeGame game;
	game.quests[SIDE].current = 5;
	game.busy = true;
	StageLog::Queue queue;
	queue.Add(SIDE, 10);
	auto now = Start();
	for (int i = 0; i < 20; ++i) {
		game.Poll(queue, now);
		now += 1s;
	}
	CHECK(game.set.empty());
	CHECK(queue.Size() == 1);
	game.busy = false;
	game.Poll(queue, now);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 } }));
}

TEST("stage queue: two moves held behind the same scene go in the order they came once it hangs, the second's shorter warning or not")
{
	// The friend's game: a scene of the base game holds every quest, until it has stood still long enough for the stories' stages.
	struct HeldGame : FakeGame
	{
		SceneHang::Watch                          scene;
		StoryRules::Turns                         turns;
		Clock::time_point                         now{};
		std::optional<Clock::time_point>          warnedAt;
		std::map<std::uint32_t, std::uint8_t>     warn;
		std::vector<std::pair<Stage, Clock::time_point>> went;
		bool                                      turnWaited = false;

		StageLog::Quest Quest(std::uint32_t a_quest)
		{
			busy = !scene.Hangs(0x900);
			return FakeGame::Quest(a_quest);
		}
		StageLog::Set Set(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			StoryRules::Situation s;
			s.live = true;
			if (warnedAt) {
				s.warned = now - *warnedAt;
			}
			const auto key = static_cast<std::uint64_t>(a_quest) << 16 | a_stage;
			const auto turned = turns.Judge(key, { a_stage, Protocol::StoryStage::kMoves, warn.at(a_quest) }, s, now);  // as JudgeStory does
			if (turned.verdict == StoryRules::Verdict::kWarn) {
				warnedAt = now;
			}
			if (turned.verdict != StoryRules::Verdict::kSet || turned.turnWaits) {
				turnWaited = turnWaited || turned.turnWaits;
				return StageLog::Set::kStartsWait;
			}
			went.push_back({ { a_quest, a_stage }, now });
			return FakeGame::Set(a_quest, a_stage);
		}
	};
	HeldGame game;
	game.quests[MQ206].current = 5;
	game.quests[SIDE].current = 5;
	game.warn = { { MQ206, std::uint8_t{ 10 } }, { SIDE, std::uint8_t{ 5 } } };
	StageLog::Queue queue;
	queue.Add(MQ206, 10);
	queue.Add(SIDE, 10);
	const auto start = Start();
	for (game.now = start; game.now < start + 200s; game.now += 500ms) {
		game.scene.Advance({ .scene = 0x900, .phase = 3, .game = true }, 500ms);
		queue.Poll(game.now, game);
		game.Tick();
	}
	REQUIRE(game.went.size() == 2);
	CHECK((game.went[0].first == Stage{ MQ206, 10 }));
	CHECK((game.went[1].first == Stage{ SIDE, 10 }));
	CHECK(game.turnWaited);  // the second's warning ran out first
	CHECK(game.went[0].second >= start + SceneHang::HANGS + 10s);  // warned once it hangs, and not before
	CHECK(game.went[0].second <= start + SceneHang::HANGS + 12s);
	CHECK(game.went[1].second - game.went[0].second >= StoryRules::Turns::GAP);
}

TEST("stage queue: two moves held by a flight wait for all of it and go in the order they came once the player is off")
{
	// The friend's game, as JudgeStory asks: the same flight holds both missions' moves.
	struct FlyingGame : FakeGame
	{
		StoryRules::Turns                                 turns;
		Clock::time_point                                 now{}, lands{};
		std::map<std::uint32_t, Clock::time_point>        warnedAt;
		std::map<std::uint32_t, std::uint8_t>             warn;
		std::vector<std::pair<Stage, Clock::time_point>>  went;

		StageLog::Set Set(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			StoryRules::Situation s;
			s.live = true;
			s.hold = StoryRules::HoldOf({ .flies = now < lands, .seated = now < lands });
			if (const auto it = warnedAt.find(a_quest); it != warnedAt.end()) {
				s.warned = now - it->second;
			}
			const auto key = static_cast<std::uint64_t>(a_quest) << 16 | a_stage;
			const auto turned = turns.Judge(key, { a_stage, Protocol::StoryStage::kMoves, warn.at(a_quest) }, s, now);
			if (turned.verdict == StoryRules::Verdict::kWarn) {
				warnedAt[a_quest] = now;
			}
			if (turned.verdict != StoryRules::Verdict::kSet || turned.turnWaits) {
				return StageLog::Set::kStartsWait;
			}
			went.push_back({ { a_quest, a_stage }, now });
			return FakeGame::Set(a_quest, a_stage);
		}
	};
	FlyingGame game;
	game.quests[MQ206].current = 5;
	game.quests[SIDE].current = 5;
	game.warn = { { MQ206, std::uint8_t{ 10 } }, { SIDE, std::uint8_t{ 5 } } };  // the second's warning runs out first
	StageLog::Queue queue;
	queue.Add(MQ206, 10);
	queue.Add(SIDE, 10);
	const auto start = Start();
	game.lands = start + 400s;  // far past the seat's 30 s and the 3 minutes
	for (game.now = start; game.now < start + 450s; game.now += 500ms) {
		queue.Poll(game.now, game);
		game.Tick();
	}
	REQUIRE(game.went.size() == 2);
	CHECK((game.went[0].first == Stage{ MQ206, 10 }));
	CHECK((game.went[1].first == Stage{ SIDE, 10 }));
	CHECK(game.went[0].second >= game.lands + 10s);  // warned as they get off, not in the air
	CHECK(game.went[1].second - game.went[0].second >= StoryRules::Turns::GAP);
}

TEST("stage queue: stages are set in the order they came, a few per poll")
{
	FakeGame game;
	StageLog::Queue queue;
	// Reported as they were done: each quest's 10, then each quest's 20.
	for (const auto stage : std::initializer_list<std::uint16_t>{ 10, 20 }) {
		for (std::uint32_t quest = 6; quest >= 1; --quest) {
			game.quests[quest];
			queue.Add(quest, stage);
		}
	}
	auto now = Start();
	game.Poll(queue, now);
	CHECK(game.set.size() == StageLog::Queue::MAX_PER_POLL);
	CHECK((game.set == std::vector<Stage>{ { 6, 10 }, { 5, 10 }, { 4, 10 }, { 3, 10 } }));
	game.Tick();
	game.set.clear();
	game.Poll(queue, now + 500ms);
	// 2 and 1 came before any 20.
	CHECK((game.set == std::vector<Stage>{ { 2, 10 }, { 1, 10 }, { 6, 20 }, { 5, 20 } }));
	game.Tick();
	game.Run(queue, now);
	CHECK(queue.Size() == 0);
	for (std::uint32_t quest = 1; quest <= 6; ++quest) {
		CHECK((game.quests[quest].done == std::set<std::uint16_t>{ 10, 20 }));
	}
}

TEST("stage queue: after a stage whose script waits, nothing that came after it is set until it has run (MQ206 1000)")
{
	FakeGame game;
	game.quests[MQ206].current = 700;
	game.quests[SIDE];
	game.quests[MQ207].flags = 0;
	game.holds[{ MQ206, 1000 }] = 5s;  // Wait 4, then the player goes through the door
	game.holds[{ MQ206, 1050 }] = 3s;  // Wait 2, then 1200
	StageLog::Queue queue;
	queue.Add(MQ207, 10);  // came first; MQ207 isn't running yet, which holds nothing up
	queue.Add(MQ206, 1000);
	queue.Add(SIDE, 10);
	queue.Add(MQ206, 1050);
	queue.Add(MQ206, 1200);
	queue.Add(SIDE, 20);

	auto now = Start();
	game.Poll(queue, now);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 1000 } }));
	game.Tick();
	// 1000 reads done at the next poll, but its script runs for 5 s more: SIDE 10 came after it and waits.
	for (int i = 1; i <= 10; ++i) {
		game.Poll(queue, now + i * 500ms);
		game.Tick();
	}
	CHECK(game.set.size() == 1);
	// Then what came next, in order: SIDE 10, and MQ206's 1050 (its 3 s hold up the rest).
	game.Poll(queue, now + 5500ms);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 1000 }, { SIDE, 10 }, { MQ206, 1050 } }));
	game.Tick();
	for (int i = 12; i < 18; ++i) {
		game.Poll(queue, now + i * 500ms);
		game.Tick();
	}
	CHECK(game.set.size() == 3);
	auto later = now + 9s;
	game.Run(queue, later);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 1000 }, { SIDE, 10 }, { MQ206, 1050 }, { MQ206, 1200 }, { SIDE, 20 } }));
	CHECK((queue.Waiting(MQ207) == StageLog::Stages{ 10 }));
}

TEST("stage queue: a skipped stage is dropped and the next goes; one for later holds up what came after it")
{
	FakeGame game;
	game.quests[SIDE].current = 5;
	game.quests[MQ105].current = 170;
	game.verdicts[{ MQ105, 177 }] = StageLog::Set::kSkipped;  // a bribe
	game.verdicts[{ SIDE, 10 }] = StageLog::Set::kLater;
	StageLog::Queue queue;
	queue.Add(MQ105, 177);
	queue.Add(MQ105, 180);
	queue.Add(SIDE, 10);
	queue.Add(MQ105, 185);

	auto now = Start();
	game.Run(queue, now, 10);
	// 177 is gone; 180 came before SIDE's 10, 185 after it.
	CHECK((game.set == std::vector<Stage>{ { MQ105, 180 } }));
	CHECK((queue.Waiting(MQ105) == StageLog::Stages{ 185 }));
	CHECK(!game.quests[MQ105].done.contains(177));

	game.verdicts.erase({ SIDE, 10 });
	game.Run(queue, now);
	CHECK((game.set == std::vector<Stage>{ { MQ105, 180 }, { SIDE, 10 }, { MQ105, 185 } }));
	CHECK(queue.Size() == 0);
}

TEST("stage queue: a lock whose release never comes holds up only its own quest (MQ206 500 without 1200)")
{
	FakeGame game;
	game.quests[MQ206].current = 400;
	game.quests[SIDE].current = 5;
	game.quests[MQ105].current = 170;
	game.verdicts[{ MQ206, 500 }] = StageLog::Set::kQuestWaits;  // 1200 isn't waiting here
	StageLog::Queue queue;
	queue.Add(MQ206, 500);
	queue.Add(MQ206, 1000);
	queue.Add(SIDE, 10);  // came after it
	queue.Add(MQ105, 180);

	auto now = Start();
	game.Run(queue, now, 20);
	// Everything else goes; MQ206 waits, 1000 behind its 500.
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 }, { MQ105, 180 } }));
	CHECK((queue.Waiting(MQ206) == StageLog::Stages{ 500, 1000 }));
	CHECK(queue.Size() == 2);

	// The release comes: 500 goes, then 1000, then 1200.
	queue.Add(MQ206, 1200);
	game.verdicts.erase({ MQ206, 500 });
	game.Run(queue, now);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 }, { MQ105, 180 }, { MQ206, 500 }, { MQ206, 1000 }, { MQ206, 1200 } }));
	CHECK(queue.Size() == 0);
}

TEST("stage queue: when the session ends with the player's controls taken, only the lock's quest is kept")
{
	FakeGame game;
	game.quests[MQ206].current = 500;
	game.quests[SIDE].current = 5;
	game.quests[MQ207].flags = 0;
	StageLog::Queue queue;
	queue.Add(MQ206, 1000);
	queue.Add(SIDE, 10);
	queue.Add(MQ207, 10);
	queue.Add(MQ206, 1050);
	queue.Add(MQ206, 1200);
	queue.Add(SIDE, 20);
	CHECK(queue.Size() == 6);

	queue.Keep({ MQ206, MQ206 });
	CHECK(queue.Size() == 3);
	CHECK((queue.Waiting(MQ206) == StageLog::Stages{ 1000, 1050, 1200 }));
	CHECK(!queue.Contains(SIDE));
	CHECK(!queue.Contains(MQ207));

	auto now = Start();
	game.Run(queue, now);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 1000 }, { MQ206, 1050 }, { MQ206, 1200 } }));
	CHECK(queue.Size() == 0);
}

TEST("stage queue: while the game is paused nothing is set, and holds and timeouts don't run down")
{
	FakeGame game;
	game.quests[MQ206].current = 700;
	game.quests[SIDE];
	game.holds[{ MQ206, 1000 }] = 5s;
	StageLog::Queue queue;
	queue.Add(MQ206, 1000);
	queue.Add(SIDE, 10);

	const auto start = Start();
	game.Poll(queue, start);
	game.Tick();
	game.Poll(queue, start + 500ms);  // 1000 reads done; its script runs on for 5 s
	CHECK((game.set == std::vector<Stage>{ { MQ206, 1000 } }));
	// The Pip-Boy is open from 1 s to 4 s: the script's wait doesn't advance, so neither does the hold.
	game.Poll(queue, start + 1s, true);
	game.Poll(queue, start + 4s, true);
	game.Poll(queue, start + 5500ms);
	CHECK(game.set.size() == 1);
	game.Poll(queue, start + 8s);
	CHECK(game.set.size() == 1);
	// The half second before the first paused poll counts as paused too: the hold ends at 9 s.
	game.Poll(queue, start + 8500ms);
	CHECK(game.set.size() == 1);
	game.Poll(queue, start + 9s);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 1000 }, { SIDE, 10 } }));

	// A stage set just before a pause isn't given up on for the time paused.
	game.quests[SIDE].missing = { 20 };
	queue.Add(SIDE, 20);
	game.Tick();
	game.Poll(queue, start + 9500ms);
	CHECK(game.set.size() == 3);
	game.Poll(queue, start + 10s, true);
	CHECK(game.Poll(queue, start + 30s, true).empty());
	CHECK(game.Poll(queue, start + 33s).empty());
	CHECK(!game.Poll(queue, start + 35s).empty());
	// Nothing is set while paused, either.
	queue.Add(SIDE, 30);
	game.Poll(queue, start + 36s, true);
	CHECK(game.set.size() == 3);
	game.Poll(queue, start + 36500ms);
	CHECK(game.set.size() == 4);
}

TEST("stage queue: a full queue refuses more, and clears")
{
	StageLog::Queue queue;
	for (std::size_t i = 0; i < StageLog::Queue::MAX_WAITING; ++i) {
		CHECK(queue.Add(static_cast<std::uint32_t>(1 + i / 100), static_cast<std::uint16_t>(i % 100)));
	}
	CHECK(queue.Size() == StageLog::Queue::MAX_WAITING);
	CHECK(!queue.Add(0x00FFFFFF, 1));
	queue.Clear();
	CHECK(queue.Size() == 0);
	CHECK(queue.Add(0x00FFFFFF, 1));
}

TEST("stage queue: a 90 s pause between a lock stage and the teleport doesn't give the player their controls back (MQ206 500, 1000)")
{
	FakeGame game;
	game.quests[MQ206].current = 400;
	game.holds[{ MQ206, 500 }] = 1100ms;
	game.holds[{ MQ206, 1000 }] = 5s;  // FireTeleporter, Wait(4), the door
	StageLog::Queue queue;
	queue.Add(MQ206, 500);
	queue.Add(MQ206, 1000);
	queue.Add(MQ206, 1050);
	queue.Add(MQ206, 1200);

	auto now = Start();
	game.Poll(queue, now);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 500 } }));
	queue.Lock(MQ206, MQ206);  // as QuestSync does once it sets 500
	game.Tick();
	now += 500ms;
	game.Poll(queue, now);  // 500 reads done; its script runs on for 1.1 s

	// The player alt-tabs (the pause menu) before 1000 is set, for 90 s.
	for (int i = 0; i < 181; ++i) {
		now += 500ms;
		game.Poll(queue, now, true);
		CHECK(!queue.LockOverdue());
	}
	CHECK((game.set == std::vector<Stage>{ { MQ206, 500 } }));

	// Back in the game: 1000 is set, and the Pip-Boy is open for 90 s while its script waits.
	bool pausedInTeleport = false;
	for (int i = 0; i < 60 && queue.Size() > 0; ++i) {
		now += 500ms;
		game.Poll(queue, now);
		CHECK(!queue.LockOverdue());
		game.Tick();
		if (!pausedInTeleport && game.quests[MQ206].done.contains(1000)) {
			pausedInTeleport = true;
			for (int j = 0; j < 181; ++j) {
				now += 500ms;
				game.Poll(queue, now, true);
				CHECK(!queue.LockOverdue());
			}
		}
	}
	CHECK(pausedInTeleport);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 500 }, { MQ206, 1000 }, { MQ206, 1050 }, { MQ206, 1200 } }));
	CHECK(queue.Size() == 0);
	CHECK(!queue.LockOverdue());
}

TEST("stage queue: a lock whose quest does nothing for 90 s of play is overdue, time paused not counted")
{
	// 1000 is set but never reads done (given up on after 5 s), and nothing else of MQ206 comes.
	FakeGame game;
	game.quests[MQ206].current = 400;
	game.quests[MQ206].missing = { 1000 };
	game.holds[{ MQ206, 500 }] = 1100ms;
	StageLog::Queue queue;
	queue.Add(MQ206, 500);
	queue.Add(MQ206, 1000);

	const auto start = Start();
	auto       now = start;
	game.Poll(queue, now);
	queue.Lock(MQ206, MQ206);
	std::optional<Clock::time_point> overdueAt;
	std::size_t                      gaveUp = 0;
	while (now < start + 200s && !overdueAt) {
		game.Tick();
		now += 500ms;
		const bool paused = now > start + 40s && now <= start + 100s;  // the pause menu for 60 s
		gaveUp += game.Poll(queue, now, paused).size();
		if (queue.LockOverdue()) {
			overdueAt = now;
		}
	}
	CHECK(gaveUp == 1);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 500 }, { MQ206, 1000 } }));
	// 1000 set at 2 s, given up on at 7 s; 90 s of play after that, plus the 60 s paused.
	CHECK(overdueAt.has_value());
	CHECK(*overdueAt >= start + 156s && *overdueAt <= start + 157s);
	queue.Unlock();
	CHECK(!queue.LockOverdue());
}

TEST("stage queue: a lock whose next stage can never be set is overdue 90 s of play after its own script ran")
{
	FakeGame game;
	game.quests[MQ206].current = 400;
	game.holds[{ MQ206, 500 }] = 1100ms;
	StageLog::Queue queue;
	queue.Add(MQ206, 500);
	queue.Add(MQ206, 1000);

	const auto start = Start();
	auto       now = start;
	game.Poll(queue, now);
	queue.Lock(MQ206, MQ206);
	game.Tick();
	game.busy = true;  // something keeps MQ206 from taking its 1000
	std::optional<Clock::time_point> overdueAt;
	while (now < start + 200s && !overdueAt) {
		now += 500ms;
		game.Poll(queue, now);
		if (queue.LockOverdue()) {
			overdueAt = now;
		}
	}
	CHECK((game.set == std::vector<Stage>{ { MQ206, 500 } }));
	CHECK((queue.Waiting(MQ206) == StageLog::Stages{ 1000 }));
	// 500's script ran on until 1.6 s.
	CHECK(overdueAt.has_value());
	CHECK(*overdueAt >= start + 91s && *overdueAt <= start + 92s);
	queue.Clear();
	CHECK(!queue.LockOverdue());
}

TEST("stage queue: while the player's controls are taken, another quest's stage that waits doesn't hold up the lock's")
{
	FakeGame game;
	game.quests[MQ206].current = 500;
	game.quests[SIDE];
	game.verdicts[{ SIDE, 10 }] = StageLog::Set::kLater;  // a combat hold, say
	StageLog::Queue queue;
	queue.Add(SIDE, 10);  // came before them
	queue.Add(MQ206, 1000);
	queue.Add(MQ206, 1200);

	auto now = Start();
	game.Run(queue, now, 10);
	CHECK(game.set.empty());  // in the order they came, without a lock

	queue.Lock(MQ206, MQ206);
	game.Run(queue, now, 10);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 1000 }, { MQ206, 1200 } }));
	CHECK((queue.Waiting(SIDE) == StageLog::Stages{ 10 }));
}

namespace
{
	template <class Report>
	using Outbox = StageLog::Outbox<Report>;

	constexpr Outbox<int>::Link SENDING{ true, true, true };
	constexpr Outbox<int>::Link RECONNECTING{ false, true, false };
	constexpr Outbox<int>::Link ALONE{ false, false, false };
}

TEST("stage outbox: a stage reached while the connection is being remade is sent once it is back, in order")
{
	Outbox<int> outbox;
	auto        now = Start();
	outbox.Add(1);
	outbox.Add(2);
	CHECK(outbox.Take(now, RECONNECTING).empty());  // joining, or reconnecting
	CHECK(outbox.Size() == 2);
	outbox.Add(3);
	now += 30s;
	CHECK((outbox.Take(now, SENDING) == std::vector<int>{ 1, 2, 3 }));
	CHECK(outbox.Size() == 0);
	CHECK(outbox.Take(now, SENDING).empty());  // and not twice
}

TEST("stage outbox: the story's stages reached while the connection is down are kept, and sent only into a session that shares the story")
{
	Outbox<int> outbox;
	auto        now = Start();
	outbox.Add(210, true);  // MQ104's 210, with the story the player's own while the connection is down
	outbox.Add(10);
	CHECK(outbox.Take(now, RECONNECTING).empty());
	CHECK(outbox.Size() == 2);
	CHECK((outbox.Take(now, SENDING) == std::vector<int>{ 210, 10 }));

	outbox.Add(1000, true);
	outbox.Add(20);
	CHECK((outbox.Take(now + 2s, { true, true, false }) == std::vector<int>{ 20 }));  // each player's own story
	CHECK(outbox.Size() == 0);
}

TEST("stage outbox: progress made playing alone never reaches a session joined later")
{
	Outbox<int> outbox;
	const auto  now = Start();
	outbox.Add(1);
	CHECK(outbox.Take(now, ALONE).empty());  // no session
	CHECK(outbox.Size() == 0);
	CHECK(outbox.Take(now, SENDING).empty());  // then a join
}

TEST("stage outbox: what was kept for a host who stopped answering doesn't go to another host's session")
{
	Outbox<int> outbox;
	const auto  now = Start();
	outbox.Add(1);
	CHECK(outbox.Take(now, RECONNECTING).empty());
	outbox.NewSession();  // a friend's invite accepted
	CHECK(outbox.Take(now + 1s, SENDING).empty());
}

TEST("stage outbox: after minutes of trying a host who doesn't answer, the player is playing alone, and nothing of it is sent when the host is back")
{
	Outbox<int> outbox;
	auto        now = Start();
	outbox.Add(1);
	CHECK(outbox.Take(now, RECONNECTING).empty());
	now += Outbox<int>::RECONNECT_GRACE - 1s;
	CHECK(outbox.Take(now, RECONNECTING).empty());
	CHECK(outbox.Size() == 1);  // a slow reconnect still gets it
	now += 1s;
	outbox.Add(2);
	CHECK(outbox.Take(now, RECONNECTING).empty());
	CHECK(outbox.Size() == 0);
	outbox.Add(3);  // still alone
	CHECK(outbox.Take(now + 10min, RECONNECTING).empty());
	CHECK(outbox.Take(now + 11min, SENDING).empty());

	// Back in the session, a drop starts the grace again.
	outbox.Add(4);
	CHECK(outbox.Take(now + 12min, RECONNECTING).empty());
	CHECK((outbox.Take(now + 13min, SENDING) == std::vector<int>{ 4 }));
}

TEST("stage outbox: a long backlog goes a couple of hundred a second, oldest first, under the server's budget of events")
{
	Outbox<std::size_t> outbox;
	auto                now = Start();
	const auto          total = Outbox<std::size_t>::MAX_PER_SECOND * 2 + 10;
	for (std::size_t i = 0; i < total; ++i) {
		outbox.Add(i);
	}
	CHECK(outbox.Take(now, { false, true, false }).empty());
	std::vector<std::size_t> sent;
	for (int frame = 0; frame < 60; ++frame) {  // a second of frames
		const auto some = outbox.Take(now + frame * 16ms, { true, true, true });
		sent.insert(sent.end(), some.begin(), some.end());
	}
	CHECK(sent.size() == Outbox<std::size_t>::MAX_PER_SECOND);
	CHECK(sent.front() == 0);
	now += 1s;
	for (int second = 0; second < 2; ++second, now += 1s) {
		const auto some = outbox.Take(now, { true, true, true });
		sent.insert(sent.end(), some.begin(), some.end());
	}
	REQUIRE(sent.size() == total);
	CHECK(std::ranges::is_sorted(sent));
	static_assert(Outbox<std::size_t>::MAX_PER_SECOND <= 250, "half the server's 500 events a second, the rest for everything else");
}

TEST("stage outbox: a connection down for a long time keeps the oldest stages, without growing")
{
	Outbox<std::size_t> outbox;
	const auto          total = Outbox<std::size_t>::MAX_UNSENT + 10;
	for (std::size_t i = 0; i < total; ++i) {
		outbox.Add(i);
	}
	auto now = Start();
	CHECK(outbox.Take(now, { false, true, false }).empty());
	CHECK(outbox.Size() == Outbox<std::size_t>::MAX_UNSENT);
	std::vector<std::size_t> sent;
	for (int second = 0; second < 10; ++second, now += 1s) {
		const auto some = outbox.Take(now, { true, true, true });
		sent.insert(sent.end(), some.begin(), some.end());
	}
	REQUIRE(sent.size() == Outbox<std::size_t>::MAX_UNSENT);
	CHECK(sent.front() == 0);  // what came first starts what came after (MQ104's 210 starts MQ105)
	CHECK(sent.back() == Outbox<std::size_t>::MAX_UNSENT - 1);
}

TEST("stage outbox: a stage handed to a connection that had already failed is sent again after the next welcome")
{
	// The server stopped hearing us (its 20 s timeout) before our game noticed: what went out meanwhile is lost with
	// the connection. The server drops a stage it has, so it is sent again once we are back; the rest only once.
	Outbox<int> outbox;
	auto        now = Start();
	outbox.Add(1, false, false, true);
	CHECK((outbox.Take(now, SENDING) == std::vector<int>{ 1 }));
	now += 2min;
	outbox.Add(2, false, false, true);
	outbox.Add(20);  // a quest's completion, a radiant's run: relayed as they come, so never twice
	CHECK((outbox.Take(now, SENDING) == std::vector<int>{ 2, 20 }));  // into the dead connection
	now += 25s;
	CHECK(outbox.Take(now, RECONNECTING).empty());  // our game notices
	outbox.Add(3, false, false, true);
	now += 5s;
	CHECK((outbox.Take(now, SENDING) == std::vector<int>{ 2, 3 }));  // 1 went long before: the server had it
	now += 2min;
	CHECK(outbox.Take(now, RECONNECTING).empty());  // a drop long after sends nothing a second time
	CHECK(outbox.Take(now + 1s, SENDING).empty());
}

TEST("stage outbox: a save loaded drops the progress of the game before it")
{
	Outbox<int> outbox;
	outbox.Add(1);
	outbox.Clear();
	CHECK(outbox.Take(Start(), SENDING).empty());
}

TEST("stage queue: a friend's stage is set here when the session shares its quest, or when a lock begun in the session needs it after leaving")
{
	CHECK(StageLog::Settable(true, false));
	CHECK(StageLog::Settable(false, true));   // the teleport goes on with the story the player's own again
	CHECK(StageLog::Settable(true, true));
	CHECK(!StageLog::Settable(false, false));  // the story after leaving: nothing of the session's is set
}

TEST("stage queue: a lock's stage that has to wait doesn't let a stage overtake another quest's script still running")
{
	FakeGame game;
	game.quests[SIDE];
	game.quests[MQ105];
	game.quests[MQ206].current = 500;
	game.holds[{ SIDE, 10 }] = 10s;  // its script waits
	StageLog::Queue queue;
	queue.Add(SIDE, 10);
	queue.Add(MQ105, 100);  // came after SIDE's 10: waits for its script
	queue.Add(MQ206, 1000);
	queue.Lock(MQ206, MQ206);
	game.verdicts[{ MQ206, 1000 }] = StageLog::Set::kQuestWaits;

	auto now = Start();
	game.Poll(queue, now);
	game.Tick();
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 } }));

	game.verdicts[{ MQ206, 1000 }] = StageLog::Set::kLater;  // its warning, say
	for (int i = 0; i < 4; ++i) {
		now += 500ms;
		game.Poll(queue, now);
		game.Tick();
	}
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 } }));  // MQ105's 100 still waits for SIDE's 10 to have run
	CHECK((queue.Waiting(MQ105) == StageLog::Stages{ 100 }));

	now += 10s;
	game.Poll(queue, now);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 }, { MQ105, 100 } }));
}

TEST("stage log: a friend's stages say why they wait: a quest not running or not started here, a conversation, a loading screen, the opening")
{
	using StageLog::Wait;
	StageLog::QuestHere quest;
	CHECK(StageLog::WaitsFor(quest) == Wait::kNotRunning);
	quest.running = true;
	CHECK(StageLog::WaitsFor(quest) == Wait::kNotStarted);  // Vault 81 at its door: running, no objective shown
	quest.started = true;
	CHECK(StageLog::WaitsFor(quest) == Wait::kNone);
	quest.scriptOwed = true;
	CHECK(StageLog::WaitsFor(quest) == Wait::kScript);  // a friend's run just started here
	quest.busy = true;
	CHECK(StageLog::WaitsFor(quest) == Wait::kBusy);
	quest.inWorld = false;
	CHECK(StageLog::WaitsFor(quest) == Wait::kLoading);
	quest.inWorld = true;
	quest.opening = true;
	CHECK(StageLog::WaitsFor(quest) == Wait::kOpening);
}

TEST("stage log: stages reached just before a quest was started are reported with it, ones from long before aren't")
{
	StageLog::Unstarted unstarted;
	const auto          start = Clock::time_point{} + 1h;
	CHECK((unstarted.Take(SIDE, { 20 }, start) == StageLog::Stages{ 20 }));

	unstarted.Add(SIDE, { 5 }, start);  // the game moved it on in the background
	unstarted.Add(MQ105, { 10 }, start);
	unstarted.Expire(start + StageLog::Unstarted::WINDOW);
	CHECK(!unstarted.Has(SIDE));
	CHECK(unstarted.Size() == 0);

	unstarted.Add(SIDE, { 10, 15 }, start);       // the conversation that starts it
	unstarted.Add(SIDE, { 55 }, start + 30s);     // the stage whose script shows the first objective
	CHECK(unstarted.Has(SIDE));
	CHECK(unstarted.Size() == 3);
	CHECK((unstarted.Take(SIDE, {}, start + 31s) == StageLog::Stages{ 10, 15, 55 }));
	CHECK(!unstarted.Has(SIDE));

	unstarted.Add(SIDE, { 10 }, start);
	unstarted.Add(SIDE, { 50 }, start + 50s);
	CHECK((unstarted.Take(SIDE, { 20, 60 }, start + 70s) == StageLog::Stages{ 20, 50, 60 }));  // 10 is too old

	unstarted.Add(SIDE, { 10 }, start);
	unstarted.Clear();
	CHECK(!unstarted.Has(SIDE));
}

TEST("stage log: in a session, a shared quest not started here is started by friends' stages, unless it ran here and was stopped")
{
	using StageLog::Wait;
	StageLog::QuestHere quest;
	quest.inSession = true;
	CHECK(StageLog::WaitsFor(quest) == Wait::kStart);  // not running here: the first stage starts it
	quest.running = true;
	CHECK(StageLog::WaitsFor(quest) == Wait::kStart);  // Vault 81 at its door: running in the background, no objective shown
	quest.busy = true;
	CHECK(StageLog::WaitsFor(quest) == Wait::kBusy);
	quest.busy = false;
	quest.startedHere = true;  // a friend's stage started it, and none of its objectives is shown yet
	CHECK(StageLog::WaitsFor(quest) == Wait::kNone);
	quest.startedHere = false;
	quest.started = true;
	CHECK(StageLog::WaitsFor(quest) == Wait::kNone);

	StageLog::QuestHere stopped;
	stopped.inSession = true;
	stopped.ranBefore = true;  // failed, or stopped by its own script: starting it again would start it over
	CHECK(StageLog::WaitsFor(stopped) == Wait::kStopped);
	stopped.inSession = false;
	CHECK(StageLog::WaitsFor(stopped) == Wait::kNotRunning);

	StageLog::QuestHere alone;  // out of a session (a lock's quest after leaving): the player's own
	CHECK(StageLog::WaitsFor(alone) == Wait::kNotRunning);
	alone.running = true;
	CHECK(StageLog::WaitsFor(alone) == Wait::kNotStarted);
	alone.inWorld = false;
	alone.inSession = true;
	CHECK(StageLog::WaitsFor(alone) == Wait::kLoading);
	alone.inWorld = true;
	alone.opening = true;
	CHECK(StageLog::WaitsFor(alone) == Wait::kOpening);
}

TEST("stage queue: a quest not started here is started by the first of its stages, in order, once nothing before it is still to be set")
{
	FakeGame game;
	game.quests[SIDE].current = 5;
	game.quests[MQ207].flags = 0;
	game.startable = { MQ207 };
	StageLog::Queue queue;
	queue.Add(SIDE, 10);
	queue.Add(SIDE, 20);
	queue.Add(MQ207, 10);  // came after SIDE's
	queue.Add(MQ207, 20);
	queue.Add(SIDE, 30);   // came after MQ207's first: doesn't hold it up once SIDE's 10 and 20 are set

	auto now = Start();
	game.Poll(queue, now);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 } }));
	game.Run(queue, now);
	CHECK(queue.Size() == 0);
	// SIDE's first stages, then MQ207 is started (by its 10) a moment after SIDE's last read done, and goes on.
	CHECK(std::ranges::find(game.set, Stage{ MQ207, 10 }) > std::ranges::find(game.set, Stage{ SIDE, 20 }));
	CHECK(std::ranges::find(game.set, Stage{ MQ207, 20 }) > std::ranges::find(game.set, Stage{ MQ207, 10 }));
	CHECK(game.quests[MQ207].current == 20);
	CHECK(game.quests[SIDE].current == 30);
}

TEST("stage queue: a quest another quest's stage starts isn't started again by the queue (MQ104 210 starts MQ105), even when it could start itself")
{
	FakeGame game;
	game.quests[MQ104].flags = 0;
	game.quests[MQ105].flags = 0;
	game.startable = { MQ104, MQ105 };  // the friend hasn't started either
	std::vector<Stage> started;  // by MQ104's 210
	game.onStage = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
		if (a_quest == MQ104 && a_stage == 210) {
			started.push_back({ MQ105, 10 });
			game.SetStage(MQ105, 10);
			game.SetStage(MQ104, 1000);
		}
	};
	StageLog::Queue queue;
	for (const auto& [quest, stage] : std::vector<Stage>{ { MQ104, 200 }, { MQ104, 210 }, { MQ104, 1000 }, { MQ105, 10 }, { MQ105, 20 } }) {
		CHECK(queue.Add(quest, stage));
	}

	auto now = Start();
	game.Run(queue, now);
	CHECK(queue.Size() == 0);
	// The queue started MQ104 with its 200; MQ105 was started by 210's script, never by the queue.
	CHECK((game.set == std::vector<Stage>{ { MQ104, 200 }, { MQ104, 210 }, { MQ105, 20 } }));
	CHECK((started == std::vector<Stage>{ { MQ105, 10 } }));
	CHECK(game.quests[MQ105].current == 20);
}

TEST("stage queue: a quest not started here waits a moment after the last stage set here read done, its script may start it")
{
	FakeGame game;
	game.quests[SIDE].current = 5;
	game.quests[MQ207].flags = 0;
	game.startable = { MQ207 };
	StageLog::Queue queue;
	queue.Add(SIDE, 10);
	queue.Add(MQ207, 10);

	auto now = Start();
	game.Poll(queue, now);  // SIDE's 10 set
	game.Tick();
	now += 500ms;
	game.Poll(queue, now);  // it reads done: MQ207 waits START_GRACE
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 } }));
	now += StageLog::Queue::START_GRACE - 500ms;
	game.Poll(queue, now);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 } }));
	now += 500ms;
	game.Poll(queue, now);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 }, { MQ207, 10 } }));
}

TEST("stage queue: a quest waiting for good, or a lock waiting for its release, holds up no start")
{
	FakeGame game;
	game.quests[SIDE].flags = 0;  // stopped here before: kWait for good
	game.quests[MQ206].current = 400;
	game.verdicts[{ MQ206, 500 }] = StageLog::Set::kQuestWaits;  // 1200 isn't coming
	game.quests[MQ207].flags = 0;
	game.startable = { MQ207 };
	StageLog::Queue queue;
	queue.Add(SIDE, 10);
	queue.Add(MQ206, 500);
	queue.Add(MQ207, 10);

	auto now = Start();
	game.Run(queue, now, 10);
	CHECK((game.set == std::vector<Stage>{ { MQ207, 10 } }));
	CHECK((queue.Waiting(SIDE) == StageLog::Stages{ 10 }));
	CHECK((queue.Waiting(MQ206) == StageLog::Stages{ 500 }));
}

TEST("stage queue: a quest not started here isn't started while the player is busy or the game is paused")
{
	FakeGame game;
	game.quests[MQ207].flags = 0;
	game.startable = { MQ207 };
	StageLog::Queue queue;
	queue.Add(MQ207, 10);

	auto now = Start();
	game.busy = true;
	game.Run(queue, now, 10);
	CHECK(game.set.empty());
	game.busy = false;
	game.Poll(queue, now, true);
	CHECK(game.set.empty());
	game.Run(queue, now, 10);
	CHECK((game.set == std::vector<Stage>{ { MQ207, 10 } }));
	CHECK(game.Running(MQ207));
}

TEST("stage queue: a quest whose start didn't take has the rest of its stages dropped, not each tried for TIMEOUT, and a later catch-up tries again")
{
	// A friend rejoins away from Rotten Landfill: the landfill's fight (a quest the game starts only as its place
	// loads) doesn't start from there. Six stages of it came with the catch-up, and a quest after it (SIDE) waits
	// its turn.
	constexpr std::uint32_t FIGHT = 0x000BACBC;
	FakeGame game;
	game.quests[FIGHT].flags = 0;
	game.quests[SIDE].flags = 0;
	game.startable = { FIGHT, SIDE };
	game.wontStart = { FIGHT };
	StageLog::Queue queue;
	for (const auto stage : { 10, 20, 30, 40, 200, 255 }) {
		queue.Add(FIGHT, static_cast<std::uint16_t>(stage));
	}
	queue.Add(SIDE, 10);
	queue.Add(SIDE, 20);

	auto now = Start();
	game.Poll(queue, now);
	game.Tick();
	CHECK((game.set == std::vector<Stage>{ { FIGHT, 10 } }));
	CHECK(queue.FailedStarts().empty());
	// Its 10 never reads done and the quest isn't running: given up on, and its other five go with it.
	CHECK(game.Poll(queue, now + 4500ms).empty());
	const auto gaveUp = game.Poll(queue, now + StageLog::Queue::TIMEOUT);
	CHECK((gaveUp == std::vector<Stage>{ { FIGHT, 10 } }));
	CHECK((queue.FailedStarts() == std::vector<StageLog::Queue::FailedStart>{ { FIGHT, 10, 5 } }));
	CHECK(queue.Waiting(FIGHT).empty());
	CHECK(!queue.Contains(FIGHT));
	// The next poll forgets it.
	now += StageLog::Queue::TIMEOUT + 500ms;
	game.Poll(queue, now);
	CHECK(queue.FailedStarts().empty());
	// SIDE goes on at once, not 25 s later.
	game.Tick();
	game.Run(queue, now);
	CHECK((game.set == std::vector<Stage>{ { FIGHT, 10 }, { SIDE, 10 }, { SIDE, 20 } }));
	CHECK(queue.Size() == 0);
	CHECK(game.quests[SIDE].current == 20);

	// The next catch-up (a load, a rejoin) sends them again: tried once more. Here the player stands at the landfill
	// now, and it takes.
	game.wontStart.clear();
	for (const auto stage : { 10, 20, 30, 40, 200, 255 }) {
		queue.Add(FIGHT, static_cast<std::uint16_t>(stage));
	}
	game.Run(queue, now);
	CHECK(queue.Size() == 0);
	CHECK(game.Running(FIGHT));
	CHECK((game.quests[FIGHT].done == std::set<std::uint16_t>{ 10, 20, 30, 40, 200, 255 }));
}

TEST("stage queue: stages waiting for their quest to start that a stage set before them did are dropped as already done, said once, and hold nothing up")
{
	// A friend joins from a save at Out of Time's 20; the session has it at 115, the Museum of Freedom's 1 and When
	// Freedom Calls' 20. Neither quest is started here, so their stages wait for Out of Time's to be set first, whose
	// scripts start both (55 the museum's at its 1, 115 When Freedom Calls at its 20): nothing is left to set of them.
	constexpr std::uint32_t MUSEUM = 0x0001D806;
	constexpr std::uint32_t FREEDOM = 0x001A001C;
	FakeGame game;
	game.quests[MQ102].current = 20;
	game.quests[MQ102].done = { 20 };
	game.quests[MUSEUM].flags = 0;
	game.quests[FREEDOM].flags = 0;
	game.startable = { MUSEUM, FREEDOM };
	game.onStage = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
		if (a_quest == MQ102 && a_stage == 55) {
			game.quests[MUSEUM].flags = StageLog::QUEST_RUNNING;
			game.SetStage(MUSEUM, 1);
		} else if (a_quest == MQ102 && a_stage == 115) {
			game.quests[FREEDOM].flags = StageLog::QUEST_RUNNING;
			game.SetStage(FREEDOM, 20);
		}
	};
	StageLog::Queue queue;
	for (const auto stage : { 32, 34, 55, 115 }) {
		queue.Add(MQ102, static_cast<std::uint16_t>(stage));
	}
	queue.Add(MUSEUM, 1);
	queue.Add(FREEDOM, 20);

	auto now = Start();
	game.Poll(queue, now);
	CHECK(queue.AlreadyDone().empty());
	CHECK((queue.Waiting(MUSEUM) == StageLog::Stages{ 1 }));
	CHECK((queue.Waiting(FREEDOM) == StageLog::Stages{ 20 }));
	std::vector<Stage> alreadyDone;
	for (int i = 0; i < 50 && queue.Size() > 0; ++i) {
		game.Tick();
		now += 500ms;
		game.Poll(queue, now);
		alreadyDone.insert(alreadyDone.end(), queue.AlreadyDone().begin(), queue.AlreadyDone().end());
	}
	CHECK(queue.Size() == 0);
	CHECK((game.set == std::vector<Stage>{ { MQ102, 32 }, { MQ102, 34 }, { MQ102, 55 }, { MQ102, 115 } }));
	CHECK((alreadyDone == std::vector<Stage>{ { MUSEUM, 1 }, { FREEDOM, 20 } }));
	CHECK((game.quests[MUSEUM].done == std::set<std::uint16_t>{ 1 }));
	CHECK((game.quests[FREEDOM].done == std::set<std::uint16_t>{ 20 }));
	// The next poll has nothing more to say.
	game.Poll(queue, now + 500ms);
	CHECK(queue.AlreadyDone().empty());

	// A friend's live stage of a quest not started here, after them, starts it: nothing of theirs holds it up.
	game.quests[SIDE].flags = 0;
	game.startable.insert(SIDE);
	queue.Add(SIDE, 10);
	now += StageLog::Queue::START_GRACE;
	game.Run(queue, now);
	CHECK((game.set.back() == Stage{ SIDE, 10 }));
	CHECK(game.Running(SIDE));
}

TEST("stage queue: a stage being set reads done as it should, and isn't counted as already done")
{
	FakeGame game;
	game.quests[SIDE];
	StageLog::Queue queue;
	queue.Add(SIDE, 10);
	auto now = Start();
	game.Poll(queue, now);
	game.Tick();
	game.Poll(queue, now + 500ms);
	CHECK(queue.Size() == 0);
	CHECK(queue.AlreadyDone().empty());
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 } }));
}

TEST("stage queue: a stage that never reads done is given up on alone when its quest did start (or was running), the rest of it goes on")
{
	// Started by its 10, which isn't one this quest reads done (missing): the quest runs, so its 20 goes on.
	FakeGame game;
	game.quests[MQ207].flags = 0;
	game.quests[MQ207].missing = { 10 };
	game.startable = { MQ207 };
	StageLog::Queue queue;
	queue.Add(MQ207, 10);
	queue.Add(MQ207, 20);

	const auto start = Start();
	game.Poll(queue, start);
	game.Tick();
	CHECK(game.Running(MQ207));
	const auto gaveUp = game.Poll(queue, start + StageLog::Queue::TIMEOUT);
	CHECK((gaveUp == std::vector<Stage>{ { MQ207, 10 } }));
	CHECK(queue.FailedStarts().empty());
	CHECK((game.set == std::vector<Stage>{ { MQ207, 10 }, { MQ207, 20 } }));
	game.Tick();
	game.Poll(queue, start + StageLog::Queue::TIMEOUT + 500ms);
	CHECK(queue.Size() == 0);
	CHECK(game.quests[MQ207].current == 20);
}

TEST("stage log: a stage kept for an unstarted quest is reported until exactly WINDOW after it, not at it")
{
	StageLog::Unstarted unstarted;
	const auto          start = Clock::time_point{} + 1h;
	const auto          window = StageLog::Unstarted::WINDOW;

	// A nanosecond short of WINDOW it is still reported with the quest.
	unstarted.Add(SIDE, { 10 }, start);
	CHECK((unstarted.Take(SIDE, {}, start + window - 1ns) == StageLog::Stages{ 10 }));
	CHECK(!unstarted.Has(SIDE));

	// At WINDOW it is too old, as Expire counts it, and only the stage that came with the start is reported.
	unstarted.Add(SIDE, { 10 }, start);
	unstarted.Add(SIDE, { 20 }, start + 1s);
	CHECK((unstarted.Take(SIDE, { 30 }, start + window) == StageLog::Stages{ 20, 30 }));
	CHECK(!unstarted.Has(SIDE));

	// Expire and Take agree on the edge: what Expire drops at WINDOW, Take does not report at WINDOW.
	unstarted.Add(MQ105, { 5 }, start);
	unstarted.Expire(start + window - 1ns);
	CHECK(unstarted.Has(MQ105));
	unstarted.Expire(start + window);
	CHECK(!unstarted.Has(MQ105));
}

TEST("stage queue: a quest is contained while it has a stage waiting, not once its stages were all taken or when it is unknown")
{
	FakeGame game;
	game.quests[SIDE].current = 5;
	// Its script runs on for a while after the stage reads done: the queue keeps the quest's place for the hold.
	game.holds[{ SIDE, 10 }] = 5s;
	StageLog::Queue queue;

	CHECK(!queue.Contains(SIDE));  // unknown
	CHECK(!queue.Contains(MQ105));
	CHECK(queue.Add(SIDE, 10));
	CHECK(queue.Contains(SIDE));  // a stage waiting
	CHECK(!queue.Contains(MQ105));
	CHECK(queue.Contains(SIDE, 10));

	auto now = Start();
	game.Poll(queue, now);
	game.Tick();
	game.Poll(queue, now + 500ms);  // the stage is done: taken off, the hold runs
	CHECK(queue.Size() == 0);
	CHECK(queue.Waiting(SIDE).empty());
	CHECK(!queue.Contains(SIDE));  // the quest is still booked, with none of its stages waiting
	CHECK(!queue.Contains(SIDE, 10));
	CHECK(!queue.Contains(MQ105));

	// More come while it holds: contained again.
	CHECK(queue.Add(SIDE, 20));
	CHECK(queue.Contains(SIDE));
}

namespace
{
	constexpr std::uint32_t CODSWORTH = 0x0001E64E;  // DialogueCodsworthPostWar: its 50 sets MQ102's 30, its 200 MQ102's 50
}

TEST("stage queue: a stage whose script sets another quest's waits for that quest's stages that came before it (Codsworth's 50 and 200, Out of Time's 30 and 50)")
{
	FakeGame game;
	game.quests[MQ102].current = 15;
	game.quests[CODSWORTH].current = 5;
	game.setsAnother = { { CODSWORTH, 50 }, { CODSWORTH, 200 } };
	game.onStage = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
		if (a_quest == CODSWORTH && a_stage == 50) {
			game.SetStage(MQ102, 30);
		} else if (a_quest == CODSWORTH && a_stage == 200) {
			game.SetStage(MQ102, 50);
		}
	};
	StageLog::Queue queue;
	// A friend's Sanctuary, caught up all at once, in the order it came.
	for (const auto stage : StageLog::Stages{ 20, 22, 25, 30 }) {
		queue.Add(MQ102, stage);
	}
	queue.Add(CODSWORTH, 50);
	for (const auto stage : StageLog::Stages{ 32, 34, 36, 38, 40 }) {
		queue.Add(MQ102, stage);
	}
	queue.Add(CODSWORTH, 100);
	queue.Add(CODSWORTH, 200);
	queue.Add(MQ102, 60);

	auto now = Start();
	game.Run(queue, now);
	CHECK(queue.Size() == 0);
	// Every stage of Out of Time ran, in order: none was taken for one already behind it.
	std::vector<std::uint16_t> outOfTime;
	std::vector<std::uint16_t> codsworth;
	for (const auto& stage : game.set) {
		(stage.quest == MQ102 ? outOfTime : codsworth).push_back(stage.stage);
	}
	CHECK((outOfTime == std::vector<std::uint16_t>{ 20, 22, 25, 30, 32, 34, 36, 38, 40, 60 }));
	CHECK((codsworth == std::vector<std::uint16_t>{ 50, 100, 200 }));
	// Codsworth's 50 only once Out of Time's 30 was set; his 100 sets nothing elsewhere and didn't wait for Out of Time's 32 to 40.
	const auto at = [&](std::uint32_t a_quest, std::uint16_t a_stage) { return std::ranges::find(game.set, Stage{ a_quest, a_stage }) - game.set.begin(); };
	CHECK(at(CODSWORTH, 50) > at(MQ102, 30));
	CHECK(at(CODSWORTH, 100) < at(MQ102, 40));
	CHECK(at(CODSWORTH, 200) > at(MQ102, 40));
}

TEST("stage queue: two quests whose next stages set each other's never wait for each other, and one waiting for good holds neither up")
{
	FakeGame game;
	game.quests[MQ102].current = 5;
	game.quests[CODSWORTH].current = 5;
	game.quests[SIDE].flags = 0;  // stopped here before: kWait for good
	game.setsAnother = { { MQ102, 10 }, { CODSWORTH, 50 } };
	StageLog::Queue queue;
	queue.Add(SIDE, 10);       // the oldest, but it never goes
	queue.Add(MQ102, 20);      // MQ102's oldest; its 10 (next to be set) came later
	queue.Add(CODSWORTH, 50);
	queue.Add(MQ102, 10);

	auto now = Start();
	game.Run(queue, now, 20);
	CHECK((game.set == std::vector<Stage>{ { MQ102, 10 }, { MQ102, 20 }, { CODSWORTH, 50 } }));
	CHECK((queue.Waiting(SIDE) == StageLog::Stages{ 10 }));
}

TEST("stage queue: a lock's stage that sets another quest's isn't held up by other quests (MQ206's 500 starts MQ207)")
{
	FakeGame game;
	game.quests[SIDE].current = 5;
	game.quests[MQ206].current = 400;
	game.setsAnother = { { MQ206, 500 } };
	game.verdicts[{ SIDE, 10 }] = StageLog::Set::kLater;  // a fight holds it
	StageLog::Queue queue;
	queue.Add(SIDE, 10);
	queue.Add(MQ206, 500);
	queue.Lock(MQ206, MQ206);

	auto now = Start();
	game.Run(queue, now, 3);
	CHECK((game.set == std::vector<Stage>{ { MQ206, 500 } }));
}

TEST("stage queue: a bridge that waits (kStartsWait) holds the quests not started here and the stages that set another's, not the quests running here")
{
	// MQ206's 1000 (it starts MQ207) waits on a faction near (the hostile hold): SIDE's stages, which came after it, go on;
	// MQ207, not started here, and Codsworth's 50, which sets Out of Time's, wait behind it; once it is set they go.
	FakeGame game;
	game.quests[MQ206].current = 900;
	game.quests[SIDE].current = 5;
	game.quests[MQ207].flags = 0;
	game.startable = { MQ207 };
	game.quests[MQ102].current = 15;
	game.quests[CODSWORTH].current = 5;
	game.setsAnother = { { CODSWORTH, 50 } };
	game.verdicts[{ MQ206, 1000 }] = StageLog::Set::kStartsWait;
	StageLog::Queue queue;
	queue.Add(MQ206, 1000);
	queue.Add(SIDE, 10);
	queue.Add(MQ207, 10);
	queue.Add(CODSWORTH, 50);
	queue.Add(SIDE, 20);
	queue.Add(MQ102, 20);

	auto now = Start();
	game.Run(queue, now, 20);
	CHECK((game.set == std::vector<Stage>{ { SIDE, 10 }, { MQ102, 20 }, { SIDE, 20 } }));
	CHECK((queue.Waiting(MQ206) == StageLog::Stages{ 1000 }));
	CHECK((queue.Waiting(MQ207) == StageLog::Stages{ 10 }));
	CHECK((queue.Waiting(CODSWORTH) == StageLog::Stages{ 50 }));
	CHECK(queue.Size() == 3);

	// The faction is out of sight: the bridge is set, then what waited behind it.
	game.verdicts.erase({ MQ206, 1000 });
	game.Run(queue, now, 20);
	CHECK(queue.Size() == 0);
	const auto at = [&](std::uint32_t a_quest, std::uint16_t a_stage) { return std::ranges::find(game.set, Stage{ a_quest, a_stage }) - game.set.begin(); };
	CHECK(at(MQ206, 1000) == 3);
	CHECK(at(MQ207, 10) > at(MQ206, 1000));
	CHECK(at(CODSWORTH, 50) > at(MQ206, 1000));

	// Held with kQuestWaits instead (no quest to start), the same bridge holds neither: a start or a setter behind it goes.
	FakeGame other;
	other.quests[MQ206].current = 900;
	other.quests[MQ207].flags = 0;
	other.startable = { MQ207 };
	other.quests[CODSWORTH].current = 5;
	other.quests[MQ102].current = 15;
	other.setsAnother = { { CODSWORTH, 50 } };
	other.verdicts[{ MQ206, 1000 }] = StageLog::Set::kQuestWaits;
	StageLog::Queue second;
	second.Add(MQ206, 1000);
	second.Add(MQ207, 10);
	second.Add(CODSWORTH, 50);
	now = Start();
	other.Run(second, now, 20);
	CHECK(other.set.size() == 2);
	CHECK(std::ranges::find(other.set, Stage{ MQ207, 10 }) != other.set.end());
	CHECK(std::ranges::find(other.set, Stage{ CODSWORTH, 50 }) != other.set.end());
	CHECK((second.Waiting(MQ206) == StageLog::Stages{ 1000 }));
}

TEST("stage outbox: a stage of a quest sQuests = safe shares goes only into a session that shares the story and those quests")
{
	Outbox<int> outbox;
	const auto  now = Start();
	outbox.Add(1, true, true);  // safe quests are shared with the story only
	outbox.Add(2);
	outbox.Add(3, true);
	CHECK((outbox.Take(now, { true, true, true, false }) == std::vector<int>{ 2, 3 }));  // sQuests = story
	CHECK(outbox.Size() == 0);

	outbox.Add(4, true, true);
	outbox.Add(5, false, true);  // a safe quest's done report
	CHECK((outbox.Take(now + 2s, { true, true, true, true }) == std::vector<int>{ 4, 5 }));
	outbox.Add(6, true, true);
	outbox.Add(7, false, true);
	CHECK(outbox.Take(now + 4s, { true, true, false, true }).empty());  // sQuests = safe means nothing with each player's own story
	CHECK(outbox.Size() == 0);

	// Kept while the connection is remade, then judged by the session's rules once it is back.
	outbox.Add(8, true, true);
	CHECK(outbox.Take(now + 6s, RECONNECTING).empty());
	CHECK(outbox.Size() == 1);
	CHECK((outbox.Take(now + 8s, { true, true, true, true }) == std::vector<int>{ 8 }));
}

TEST("stage log: a quest's done stages have one digest whatever the order they are read in, and another for other stages")
{
	const auto of = [](std::initializer_list<std::uint16_t> a_stages) {
		StageLog::Digest digest;
		for (const auto stage : a_stages) {
			digest.Add(stage);
		}
		return digest;
	};
	CHECK(of({}) == StageLog::Digest{});
	CHECK(of({ 10, 20, 30 }) == of({ 30, 10, 20 }));
	CHECK(of({ 10, 20, 30 }) != of({ 10, 20 }));
	CHECK(of({ 10, 20, 30 }) != of({ 10, 20, 40 }));
	CHECK(of({ 0 }) != of({}));
	CHECK(of({ 1, 2 }) != of({ 3 }));  // counted, and mixed: not a sum of the indexes
	CHECK(of({ 0, 3 }) != of({ 1, 2 }));
	// One stage more or less, whichever: a quest whose stages were reset reads another digest.
	for (std::uint16_t stage = 0; stage < 2000; stage += 5) {
		CHECK(of({ 10, 20 }) != of({ 10, 20, static_cast<std::uint16_t>(stage + 21) }));
	}
}

TEST("stage log: a stage marked done without its script logs the entries the game would, in order, and starts no quest by it")
{
	using StageLog::LogItem;
	using Plan = std::vector<std::size_t>;
	const auto plan = [](std::initializer_list<LogItem> a_items) {
		const std::vector<LogItem> items{ a_items };
		return StageLog::LogPlan(items);
	};
	constexpr LogItem WORDS{ true, true, false, false };
	constexpr LogItem NO_TEXT{ false, true, false, false };
	constexpr LogItem NOT_HOLDING{ true, false, false, false };
	constexpr LogItem COMPLETES{ true, true, true, false };
	constexpr LogItem COMPLETES_AND_STARTS{ true, true, true, true };
	constexpr LogItem NAMES_NEXT{ true, true, false, true };  // a next quest on an entry that doesn't complete: the game starts nothing by it

	CHECK(plan({}).empty());
	CHECK((plan({ WORDS }) == Plan{ 0 }));
	// In the stage's order: the last one logged is the quest's description.
	CHECK((plan({ WORDS, WORDS, WORDS }) == Plan{ 0, 1, 2 }));
	// An entry with no text is no journal entry (a stage with a script only), and one whose conditions don't hold here isn't
	// this player's.
	CHECK(plan({ NO_TEXT }).empty());
	CHECK(plan({ NOT_HOLDING }).empty());
	CHECK((plan({ NOT_HOLDING, WORDS, NO_TEXT, WORDS }) == Plan{ 1, 3 }));
	// The entry of the stage that completes the quest is logged: the quest's last words. The one that would start a next
	// quest as it is logged is not.
	CHECK((plan({ COMPLETES }) == Plan{ 0 }));
	CHECK(plan({ COMPLETES_AND_STARTS }).empty());
	CHECK((plan({ WORDS, COMPLETES_AND_STARTS, NAMES_NEXT }) == Plan{ 0, 2 }));
	// Text alone never logs an entry that doesn't hold, whatever else it is.
	CHECK(plan({ LogItem{ false, false, true, true }, LogItem{ true, false, true, false } }).empty());
}

// The game's rule, read in its walk of a set stage's entries (1.11.240, +683340: every entry is run, each asks its own
// conditions, and no entry's result ends the walk), for the shape RR101's 300 and Inst301's 600 have: an entry with
// conditions, then one with none.
TEST("stage log: a conditional entry followed by a fallback logs both when the condition holds, the fallback alone when it doesn't")
{
	using StageLog::LogItem;
	using Plan = std::vector<std::size_t>;
	const auto plan = [](std::initializer_list<LogItem> a_items) {
		const std::vector<LogItem> items{ a_items };
		return StageLog::LogPlan(items);
	};
	constexpr LogItem CONDITION_HOLDS{ true, true, false, false };
	constexpr LogItem CONDITION_FAILS{ true, false, false, false };
	constexpr LogItem FALLBACK{ true, true, false, false };  // no conditions: holds always
	constexpr LogItem SCRIPT_ONLY{ false, true, false, false };

	// Both, in the stage's order: the fallback is logged last, so it is the one the Pip-Boy describes the quest by, as
	// in the game that set the stage with its script. The first entry passing does not keep the second out.
	CHECK((plan({ CONDITION_HOLDS, FALLBACK }) == Plan{ 0, 1 }));
	CHECK(plan({ CONDITION_HOLDS, FALLBACK }).back() == 1);
	// The condition failing leaves the fallback alone.
	CHECK((plan({ CONDITION_FAILS, FALLBACK }) == Plan{ 1 }));
	// An entry with no text between them (a script's own) changes neither.
	CHECK((plan({ CONDITION_HOLDS, SCRIPT_ONLY, FALLBACK }) == Plan{ 0, 2 }));
	CHECK((plan({ CONDITION_FAILS, SCRIPT_ONLY, FALLBACK }) == Plan{ 2 }));
	// Several conditional entries before the fallback (InstM03's 2000): each that holds, and the fallback.
	CHECK((plan({ CONDITION_FAILS, CONDITION_HOLDS, CONDITION_FAILS, CONDITION_HOLDS, FALLBACK }) == Plan{ 1, 3, 4 }));
	// The fallback first, the conditional after it: the conditional is the description when it holds.
	CHECK((plan({ FALLBACK, CONDITION_HOLDS }) == Plan{ 0, 1 }));
	CHECK((plan({ FALLBACK, CONDITION_FAILS }) == Plan{ 0 }));
	// Entries made exclusive by their own conditions (one on a stage done, the next on it not done): the one that holds.
	CHECK((plan({ CONDITION_HOLDS, CONDITION_FAILS }) == Plan{ 0 }));
	CHECK((plan({ CONDITION_FAILS, CONDITION_HOLDS }) == Plan{ 1 }));
}

TEST("stage log: a quest the host's player starts is news once, unless the catch-up had it or a friend began it, and only while hosting")
{
	StageLog::HostStarts starts;
	CHECK(!starts.News(SIDE));  // not hosting
	starts.Know(MQ102);         // nor is anything known yet
	starts.Begin();
	starts.Know(MQ103);
	CHECK(starts.News(MQ102));
	CHECK(!starts.News(MQ102));
	CHECK(!starts.News(MQ103));
	starts.Begin();  // a load: the next catch-up
	CHECK(starts.News(MQ103));
	starts.Clear();
	CHECK(!starts.News(SIDE));
}

TEST("stage log: a stage done moments after a friend's is held, and reported only if no friend has it, went on past it, or a scene played")
{
	const auto start = StageLog::Clock::time_point{} + std::chrono::hours(1);
	const auto later = start + StageLog::QuickSteps::ANSWER;
	// a_held: in doubt at first. One a friend has already is answered at once.
	const auto run = [&](auto&& a_before, auto&& a_after, bool a_held = true) {
		StageLog::QuickSteps steps;
		steps.Told(SIDE, 10);
		steps.Set(SIDE, 10);
		a_before(steps);
		CHECK(steps.Step(SIDE, { 20 }, true, start).empty());
		CHECK(steps.Has(SIDE) == a_held);
		a_after(steps);
		CHECK(steps.Step(SIDE, {}, false, later - std::chrono::seconds(1)).empty());
		CHECK(steps.Step(SIDE, {}, true, later).empty());  // another friend's stage was just set: later
		const auto out = steps.Step(SIDE, {}, false, later);
		CHECK(!steps.Has(SIDE));
		return out;
	};
	const auto nothing = [](StageLog::QuickSteps&) {};
	CHECK((run(nothing, nothing) == StageLog::Stages{ 20 }));                                                    // the player's own
	CHECK(run(nothing, [](StageLog::QuickSteps& a_steps) { a_steps.Told(SIDE, 20); }).empty());                  // the friend's script set it too
	CHECK(run([](StageLog::QuickSteps& a_steps) { a_steps.Told(SIDE, 20); }, nothing, false).empty());                  // ... or the session's list had it
	CHECK(run(nothing, [](StageLog::QuickSteps& a_steps) { a_steps.Told(SIDE, 15); }).empty());                  // the friend's script went another way
	CHECK(run([](StageLog::QuickSteps& a_steps) { a_steps.SceneSeen(SIDE); }, nothing).empty());                 // this game's copy of a scene
	CHECK((run(nothing, [](StageLog::QuickSteps& a_steps) { a_steps.Told(MQ102, 20); }) == StageLog::Stages{ 20 }));  // another quest's says nothing

	// With no friend's stage about, nothing is held.
	StageLog::QuickSteps steps;
	CHECK((steps.Step(SIDE, { 10, 20 }, false, start) == StageLog::Stages{ 10, 20 }));
	// One done while another is held goes after it, whatever becomes of that one.
	steps.Set(SIDE, 10);
	CHECK(steps.Step(SIDE, { 20 }, true, start).empty());
	CHECK(steps.Step(SIDE, { 30 }, false, start + std::chrono::seconds(4)).empty());
	CHECK((steps.Step(SIDE, {}, false, later) == StageLog::Stages{ 20, 30 }));
}

TEST("stage log: every stage held moments after a friend's and then not reported is named, with the reason")
{
	using Steps = StageLog::QuickSteps;
	using Drop = Steps::Drop;
	const auto start = StageLog::Clock::time_point{} + std::chrono::hours(1);
	const auto later = start + Steps::ANSWER;
	const auto run = [&](auto&& a_meanwhile) {
		Steps                       steps;
		std::vector<Steps::Dropped> dropped;
		steps.Told(SIDE, 60);
		steps.Set(SIDE, 60);
		CHECK(steps.Step(SIDE, {}, true, start, &dropped).empty());
		a_meanwhile(steps);
		CHECK(steps.Step(SIDE, { 70 }, true, start, &dropped).empty());
		const auto out = steps.Step(SIDE, {}, false, later, &dropped);
		CHECK(out.size() + dropped.size() == 1);  // reported or named, never neither
		return dropped;
	};
	CHECK(run([](Steps&) {}).empty());
	CHECK((run([](Steps& s) { s.SceneSeen(SIDE); }) == std::vector{ Steps::Dropped{ 70, 60, Drop::kScene } }));
	CHECK((run([](Steps& s) { s.Told(SIDE, 80); }) == std::vector{ Steps::Dropped{ 70, 60, Drop::kPast } }));
	CHECK((run([](Steps& s) { s.Told(SIDE, 70); }) == std::vector{ Steps::Dropped{ 70, 60, Drop::kTheirs } }));
	Steps                       none;
	std::vector<Steps::Dropped> dropped;
	CHECK(none.Step(SIDE, { 5 }, true, start, &dropped).empty());  // the start-up stage of a quest started here for a friend
	CHECK((dropped == std::vector{ Steps::Dropped{ 5, 0, Drop::kStart } }));
	for (const auto why : { Drop::kTheirs, Drop::kScene, Drop::kPast, Drop::kStart }) {
		CHECK(!Steps::Why(why).empty());
	}
}

TEST("stage log: a quest's first report in a session brings the stages done below it, once")
{
	StageLog::FirstReports reports;
	CHECK(reports.Below(SIDE, {}, { 10, 20 }).empty());  // nothing to report yet: not its first
	CHECK((reports.Below(SIDE, { 30 }, { 10, 20, 30, 50 }) == StageLog::Stages{ 10, 20 }));
	CHECK(reports.Below(SIDE, { 40 }, { 10, 20, 30, 40, 50 }).empty());
	CHECK((reports.Below(MQ102, { 20, 40 }, { 10, 20, 30, 40 }) == StageLog::Stages{ 10, 30 }));
	reports.Told(MQ103, 10);  // the session has it
	CHECK((reports.Below(MQ103, { 30 }, { 10, 20, 30 }) == StageLog::Stages{ 20 }));
	reports.Clear();  // another session, or a load
	CHECK((reports.Below(SIDE, { 40 }, { 30, 40 }) == StageLog::Stages{ 30 }));
}

TEST("stage log: a stage a player reports below one they reported before comes after it, while the quest is no further here")
{
	StageLog::PlayedBack back;
	back.Report(1, SIDE, 30);
	back.Report(2, SIDE, 10);  // another player's says nothing of the first's
	CHECK(!back.ComesAfter(SIDE, 10, 30));
	back.Report(1, SIDE, 20);
	CHECK(back.ComesAfter(SIDE, 20, 30));
	CHECK(!back.ComesAfter(SIDE, 20, 40));
	CHECK(!back.ComesAfter(MQ102, 20, 30));
	back.Report(1, SIDE, 40);  // on again
	back.Report(1, SIDE, 35);
	CHECK(back.ComesAfter(SIDE, 35, 40));
	back.Report(0, SIDE, 40);  // nobody's: told late, not just done
	back.Report(0, SIDE, 25);
	CHECK(!back.ComesAfter(SIDE, 25, 30));
	back.Clear();
	CHECK(!back.ComesAfter(SIDE, 35, 40));
}

TEST("stage log: what friends report can't grow the lower stages' tables past their bound, and what is in them goes on working")
{
	StageLog::PlayedBack back;
	back.Report(1, SIDE, 30);
	for (std::uint32_t quest = 1; quest <= StageLog::PlayedBack::MAX_KEPT + 10; ++quest) {
		back.Report(2, 0x01000000 + quest, 30);
	}
	CHECK(back.Size() == StageLog::PlayedBack::MAX_KEPT);
	back.Report(2, 0x01000000 + StageLog::PlayedBack::MAX_KEPT + 10, 20);  // not remembered: passed as before
	CHECK(!back.ComesAfter(0x01000000 + StageLog::PlayedBack::MAX_KEPT + 10, 20, 30));
	back.Report(1, SIDE, 20);
	CHECK(back.ComesAfter(SIDE, 20, 30));
	for (std::uint32_t stage = 0; stage < StageLog::PlayedBack::MAX_KEPT + 10; ++stage) {
		back.Report(3, MQ102, static_cast<std::uint16_t>(60000));
		back.Report(1, SIDE, static_cast<std::uint16_t>(50000));
		back.Report(1, SIDE, static_cast<std::uint16_t>(stage + 100));
	}
	CHECK(back.Size() <= 2 * StageLog::PlayedBack::MAX_KEPT);
}

TEST("stage queue: a stage its quest has done after a higher one waits for that one and its script, whatever its number")
{
	using Order = std::vector<std::uint16_t>;
	LateGame        game;
	StageLog::Queue queue;
	auto            now = Start();
	game.quests[SIDE];
	game.after = { { 40, { 100 } } };
	for (const std::uint16_t stage : std::initializer_list<std::uint16_t>{ 20, 40, 100, 200 }) {
		CHECK(queue.Add(SIDE, stage));
	}
	game.onStage = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
		if (a_stage == 100) {
			game.scripts.insert({ a_quest, a_stage });
		}
	};
	game.Turns(queue, now, 20);
	CHECK((game.Order() == Order{ 20, 100 }));
	CHECK(queue.Contains(SIDE, 40));  // passed by number, and its objective not shown yet: it is kept all the same
	game.scripts.clear();
	game.Turns(queue, now, 10);
	CHECK((game.Order() == Order{ 20, 100, 40, 200 }));
	CHECK(queue.Size() == 0);
}

TEST("stage queue: stages that come after each other go lowest first, and a script that never ends holds one that comes after it a minute of play")
{
	using Order = std::vector<std::uint16_t>;
	{
		LateGame        game;
		StageLog::Queue queue;
		auto            now = Start();
		game.quests[SIDE];
		game.after = { { 40, { 100 } }, { 100, { 40 } } };
		queue.Add(SIDE, 100);
		queue.Add(SIDE, 40);
		game.Turns(queue, now, 10);
		CHECK((game.Order() == Order{ 40, 100 }));
		CHECK(queue.Size() == 0);
	}
	LateGame        game;
	StageLog::Queue queue;
	auto            now = Start();
	game.quests[SIDE].done = { 100 };  // the player's own
	game.quests[SIDE].current = 100;
	game.quests[MQ103];
	game.scripts = { { SIDE, 100 } };
	game.after = { { 40, { 100 } } };
	queue.Add(SIDE, 40);
	queue.Add(MQ103, 10);
	game.Turns(queue, now, 60);
	CHECK((game.Order() == Order{ 10 }));  // another quest's goes on
	queue.Poll(now, game, true);           // a menu open for an hour is no play
	now += std::chrono::hours(1);
	queue.Poll(now, game, true);
	game.Turns(queue, now, 40);
	CHECK(queue.Contains(SIDE, 40));
	game.Turns(queue, now, 40);
	CHECK(queue.Size() == 0);  // given up: it reads settled
	CHECK((game.Order() == Order{ 10 }));
}

TEST("stage queue: while a goal waits for the script of the player's own stage, no stage above the one it counts up to is set, for a minute at most")
{
	using Order = std::vector<std::uint16_t>;
	for (const bool ends : { true, false }) {
		LateGame        game;
		StageLog::Queue queue;
		auto            now = Start();
		game.quests[SIDE].done = { 100 };  // the player did it, and its script runs
		game.quests[SIDE].current = 100;
		game.quests[MQ103];
		game.scripts = { { SIDE, 100 } };
		game.after = { { 40, { 100 } } };
		game.until = { { 40, 150 } };
		for (const std::uint16_t stage : std::initializer_list<std::uint16_t>{ 40, 120, 200 }) {
			queue.Add(SIDE, stage);
		}
		queue.Add(MQ103, 10);
		game.Turns(queue, now, 20);
		CHECK(std::ranges::count(game.Order(), 120) == 1);  // up to there it still counts
		CHECK(std::ranges::count(game.Order(), 200) == 0);
		CHECK(std::ranges::count(game.Order(), 10) == 1);  // another quest's goes on
		if (ends) {
			game.scripts.clear();
			game.Turns(queue, now, 10);
			CHECK((game.quests[SIDE].done == std::set<std::uint16_t>{ 40, 100, 120, 200 }));
			const auto order = game.Order();
			CHECK(std::ranges::find(order, 40) < std::ranges::find(order, 200));
		} else {
			game.Turns(queue, now, 90);  // 10 s and 45 s
			CHECK(std::ranges::count(game.Order(), 200) == 0);
			game.Turns(queue, now, 30);
			CHECK(std::ranges::count(game.Order(), 200) == 1);
		}
		CHECK(queue.Size() == 0);
	}
}

TEST("stage queue: a friend blows up the submarine, our player's own blast never comes, and the quest goes on")
{
	constexpr std::uint32_t MS02 = 0x000229F7;  // Here There Be Monsters
	// Live beside the friend, live far from them, and caught up by a player who joins (or loads a save) after it.
	for (const auto& situation : { StageRules::Situation{ .sharedStory = true, .live = true, .nearFriend = true },
			 StageRules::Situation{ .sharedStory = true, .live = true }, StageRules::Situation{ .sharedStory = true } }) {
		FakeGame game;
		game.quests[MS02].current = 5;
		int blasts = 0;
		game.onStage = [&](std::uint32_t a_quest, std::uint16_t a_stage) { blasts += a_quest == MS02 && a_stage == 7 ? 1 : 0; };
		StageLog::Queue queue;
		for (const std::uint16_t stage : std::initializer_list<std::uint16_t>{ 1000, 7, 900 }) {
			const auto verdict = StageRules::Judge(StageRules::Find(StageRules::File::kFallout4, MS02, stage), situation);
			game.verdicts[{ MS02, stage }] = verdict == StageRules::Verdict::kSkip ? StageLog::Set::kSkipped : StageLog::Set::kSet;
			CHECK(queue.Add(MS02, stage));
		}
		auto now = Start();
		game.Run(queue, now);
		CHECK(blasts == 0);
		CHECK((game.set == std::vector<Stage>{ { MS02, 900 }, { MS02, 1000 } }));
		CHECK(queue.Size() == 0);
		// Not marked done either: our own player can still make the same choice.
		CHECK(!game.quests[MS02].done.contains(7));
		game.SetStage(MS02, 7);
		CHECK(blasts == 1);
	}
}

TEST("stage log: a quest cut short here is completed only as a run-once main quest with one ending this game went past (StoppedAs)")
{
	using namespace StageLog;
	const auto quest = [](bool a_wentPast) {
		return std::vector<StoppedStage>{ { .index = 25, .done = true }, { .index = 65, .completes = true, .completesHere = true }, { .index = 200, .done = a_wentPast },
			{ .index = 1000, .done = true, .shutsDown = true } };
	};
	const std::set<std::uint16_t> missed{ 30, 65 };
	CHECK(StoppedAs(quest(true), missed, true, MAIN_QUEST) == Stopped::kComplete);
	CHECK(StoppedAs(quest(true), { 30 }, true, MAIN_QUEST) == Stopped::kNothing);
	CHECK(StoppedAs(quest(true), missed, false, MAIN_QUEST) == Stopped::kRunsAgain);
	CHECK(StoppedAs(quest(true), missed, true, 2) == Stopped::kNotMain);     // BoS202, closed by its faction's kick-out
	CHECK(StoppedAs(quest(false), missed, true, MAIN_QUEST) == Stopped::kNotPast);  // MQ206, stopped by the Minutemen's way in
	auto fails = quest(true);
	fails.push_back({ .index = 750, .fails = true });
	CHECK(StoppedAs(fails, missed, true, MAIN_QUEST) == Stopped::kOtherEnds);
	auto twoEnds = quest(true);
	twoEnds.push_back({ .index = 80, .completes = true });
	CHECK(StoppedAs(twoEnds, missed, true, MAIN_QUEST) == Stopped::kOtherEnds);
	auto last = quest(true);
	last.back().completes = true;  // a Complete Quest entry on the shutdown stage is no second ending
	CHECK(StoppedAs(last, missed, true, MAIN_QUEST) == Stopped::kComplete);
	auto unmet = quest(true);
	unmet[1].completesHere = false;
	CHECK(StoppedAs(unmet, missed, true, MAIN_QUEST) == Stopped::kConditions);

	StoppedShort shortOnes;
	CHECK(shortOnes.TakeNews() == nullptr);
	CHECK(!shortOnes.Told(1, 65, true, true, false));   // it runs
	CHECK(!shortOnes.Told(1, 65, false, false, false));  // it never ran here
	CHECK(!shortOnes.Told(1, 65, false, true, true));   // done here
	CHECK(shortOnes.TakeNews() == nullptr);
	CHECK(shortOnes.Told(1, 30, false, true, false));
	CHECK(!shortOnes.Told(1, 65, false, true, false));
	const auto news = shortOnes.TakeNews();
	REQUIRE(news != nullptr);
	CHECK(news->at(1) == missed);
	CHECK(shortOnes.TakeNews() == nullptr);
}
