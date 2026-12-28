#include "Test.h"

#include "game/QuestStageWatch.h"

#include <algorithm>
#include <chrono>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace
{
	using StageLog::Clock;
	using StageLog::Stages;
	using namespace std::chrono_literals;

	constexpr std::uint32_t MQ104 = 0x0001F25E;
	constexpr std::uint32_t MQ105 = 0x000229E6;

	// A quest's done bits and the cheap digest over them, as QuestStageLayout::DigestOf reads them.
	struct FakeGame
	{
		struct Quest
		{
			std::uint16_t           current = 0;
			bool                    completed = false;
			std::set<std::uint16_t> done;
		};

		std::map<std::uint32_t, Quest> quests;
		mutable std::map<std::uint32_t, int> doneCalls;

		Quest& Add(std::uint32_t a_id) { return quests[a_id]; }

		bool Loaded(std::uint32_t a_id) const { return quests.contains(a_id); }

		StageLog::Digest DigestOf(std::uint32_t a_id) const
		{
			StageLog::Digest digest;
			const auto& q = quests.at(a_id);
			for (const auto stage : q.done) {
				digest.Add(stage);
			}
			return digest;
		}

		Stages Done(std::uint32_t a_id) const
		{
			++doneCalls[a_id];
			Stages out;
			const auto& q = quests.at(a_id);
			for (const auto stage : q.done) {
				out.push_back(stage);
			}
			return out;
		}

		std::uint16_t CurrentStage(std::uint32_t a_id) const { return quests.at(a_id).current; }

		bool Completed(std::uint32_t a_id) const { return quests.at(a_id).completed; }

		void SetStage(std::uint32_t a_id, std::uint16_t a_stage, bool a_current = true)
		{
			auto& q = quests.at(a_id);
			q.done.insert(a_stage);
			if (a_current && a_stage > q.current) {
				q.current = a_stage;
			}
		}
	};

	using Detector = QuestStageWatch::Detector<FakeGame>;

	std::vector<std::uint32_t> AllWatched(const FakeGame& a_game)
	{
		std::vector<std::uint32_t> ids;
		for (const auto& [id, q] : a_game.quests) {
			ids.push_back(id);
		}
		return ids;
	}

	std::vector<Detector::Change> Examine(Detector& a_detector, FakeGame& a_game, const std::vector<std::uint32_t>& a_ids, Clock::time_point a_now)
	{
		std::vector<Detector::Change> out;
		for (const auto id : a_ids) {
			if (auto c = a_detector.Examine(a_game, id, a_now)) {
				out.push_back(*c);
			}
		}
		return out;
	}

	// Drives Watch and Detector together, the way QuestSync::Frame will: a full sweep reads every watched quest,
	// otherwise only the quests the watch has queued. a_fullSweep forces the sweep (the caller did NoteSwept or not).
	std::vector<Detector::Change> Drive(QuestStageWatch::Watch& a_watch, Detector& a_detector, FakeGame& a_game,
		Clock::time_point a_now, bool a_fullSweep = false)
	{
		bool sweep = a_fullSweep;
		const auto due = a_fullSweep ? std::vector<std::uint32_t>{} : a_watch.TakeDue(sweep);
		if (a_fullSweep) {
			a_watch.NoteSwept();
		}
		return Examine(a_detector, a_game, sweep ? AllWatched(a_game) : due, a_now);
	}
}

TEST("quest stage watch: the first look is a baseline and reports nothing")
{
	FakeGame game;
	game.Add(MQ104).current = 30;
	game.SetStage(MQ104, 10);
	game.SetStage(MQ104, 30);

	QuestStageWatch::Watch watch;
	Detector detector;
	bool sweep = false;
	const auto due = watch.TakeDue(sweep);
	CHECK(sweep);
	CHECK(due.empty());

	const auto changes = Drive(watch, detector, game, Clock::now(), sweep);
	REQUIRE(changes.size() == 1);
	CHECK(changes[0].firstLook);
	CHECK(changes[0].fresh.empty());
	CHECK(!changes[0].stagesChanged);
	CHECK(!changes[0].currentStageChanged);
	CHECK(!changes[0].completionChanged);
}

TEST("quest stage watch: a stage-change event reaches the detector without a full sweep")
{
	FakeGame game;
	game.Add(MQ104);
	QuestStageWatch::Watch watch;
	Detector detector;
	auto now = Clock::now();

	Drive(watch, detector, game, now, true);
	const auto baselineDoneCalls = game.doneCalls[MQ104];
	game.SetStage(MQ104, 20);
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);

	bool sweep = true;
	const auto due = watch.TakeDue(sweep);
	CHECK(!sweep);
	REQUIRE(due.size() == 1);
	CHECK(due[0] == MQ104);

	const auto changes = Examine(detector, game, due, now);
	REQUIRE(changes.size() == 1);
	CHECK(changes[0].fresh == Stages{ 20 });
	CHECK(changes[0].stagesChanged);
	CHECK(changes[0].currentStageChanged);
	CHECK(changes[0].currentStage == 20);
	CHECK(detector.DoneOf(MQ104) && *detector.DoneOf(MQ104) == Stages{ 20 });
	CHECK(game.doneCalls[MQ104] == baselineDoneCalls + 1);  // only the changed quest's stages were read
}

TEST("quest stage watch: every engine event type schedules its quest")
{
	for (const auto type : { QuestStageWatch::kUpdateQuestActiveStatus, QuestStageWatch::kUpdateQuestEnableStatus,
	                         QuestStageWatch::kUpdateQuestStageChange, QuestStageWatch::kUpdateMiscQuestVisibility }) {
		QuestStageWatch::Watch watch;
		watch.NoteSwept();
		watch.OnEvent(MQ104, type);
		bool sweep = true;
		const auto due = watch.TakeDue(sweep);
		CHECK(!sweep);
		REQUIRE(due.size() == 1);
		CHECK(due[0] == MQ104);
	}
}

TEST("quest stage watch: repeated events for one quest are handed out once, in first-seen order")
{
	QuestStageWatch::Watch watch;
	watch.NoteSwept();
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);
	watch.OnEvent(MQ105, QuestStageWatch::kUpdateQuestStageChange);
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestActiveStatus);
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);

	bool sweep = true;
	const auto due = watch.TakeDue(sweep);
	CHECK(!sweep);
	REQUIRE((due == std::vector<std::uint32_t>{ MQ104, MQ105 }));
	CHECK(watch.TakeDue(sweep).empty());
	CHECK(watch.Statistics().events == 4);
	CHECK(watch.Statistics().stageChanges == 3);
}

TEST("quest stage watch: Pending peeks without draining, so a poll can decide to run early")
{
	QuestStageWatch::Watch watch;
	watch.NoteSwept();
	CHECK(!watch.Pending());  // nothing pending after a sweep is noted
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);
	CHECK(watch.Pending());
	CHECK(watch.Pending());  // a peek does not drain
	bool sweep = true;
	const auto due = watch.TakeDue(sweep);
	CHECK(!sweep);
	REQUIRE(due.size() == 1);
	CHECK(!watch.Pending());  // drained
	watch.Settle();
	CHECK(watch.Pending());  // a settle asks for a sweep, which Pending sees
	bool sweep2 = false;
	CHECK(watch.TakeDue(sweep2).empty());
	CHECK(sweep2);
	CHECK(!watch.Pending());
}

TEST("quest stage watch: a drain hands out at most MAX_PER_POLL and keeps the rest for the next drain")
{
	QuestStageWatch::Watch watch;
	watch.NoteSwept();
	for (std::uint32_t id = 1; id <= QuestStageWatch::Watch::MAX_PER_POLL + 10; ++id) {
		watch.OnEvent(id, QuestStageWatch::kUpdateQuestStageChange);
	}
	bool sweep = true;
	const auto first = watch.TakeDue(sweep);
	CHECK(!sweep);
	CHECK(first.size() == QuestStageWatch::Watch::MAX_PER_POLL);
	const auto second = watch.TakeDue(sweep);
	CHECK(!sweep);
	CHECK(second.size() == 10);
	CHECK(first.front() == 1);
	CHECK(second.front() == QuestStageWatch::Watch::MAX_PER_POLL + 1);
}

TEST("quest stage watch: an overflow asks for a full sweep rather than dropping a quest")
{
	QuestStageWatch::Watch watch;
	watch.NoteSwept();
	for (std::uint32_t id = 1; id <= QuestStageWatch::Watch::MAX_PENDING + 5; ++id) {
		watch.OnEvent(id, QuestStageWatch::kUpdateQuestStageChange);
	}
	bool sweep = false;
	const auto due = watch.TakeDue(sweep);
	CHECK(sweep);
	CHECK(due.empty());
	CHECK(watch.Statistics().overflows == 1);  // the queue clears on overflow, so one full sweep is asked for
}

TEST("quest stage watch: settling drops pre-load events and asks for one full reconciliation")
{
	QuestStageWatch::Watch watch;
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);  // an event from before the load
	watch.Settle();                                                  // the load: drop them, ask for one full sweep
	CHECK(watch.Pending());
	bool sweep = true;
	CHECK(watch.TakeDue(sweep).empty());  // the queue was dropped
	CHECK(sweep);                         // and a full sweep is asked for
	CHECK(!watch.Pending());
	CHECK(watch.Statistics().settled == 1);
	// events after a settle queue as usual
	watch.OnEvent(MQ105, QuestStageWatch::kUpdateQuestStageChange);
	CHECK(watch.Pending());
	bool sweep2 = false;
	const auto due = watch.TakeDue(sweep2);
	CHECK(!sweep2);
	REQUIRE(due.size() == 1);
	CHECK(due[0] == MQ105);
}

TEST("quest stage watch: a stage set and immediately moved past by its script is still found")
{
	FakeGame game;
	auto& q = game.Add(MQ104);
	QuestStageWatch::Watch watch;
	Detector detector;
	auto now = Clock::now();
	Drive(watch, detector, game, now, true);

	// MQ104's 210 stops the quest at once, so currentStage never reads 210; the done bit stays set.
	game.SetStage(MQ104, 210, false);
	q.current = 220;
	game.SetStage(MQ104, 220);
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);

	const auto changes = Drive(watch, detector, game, now);
	REQUIRE(changes.size() == 1);
	CHECK((changes[0].fresh == Stages{ 210, 220 }));
	CHECK(changes[0].currentStage == 220);
}

TEST("quest stage watch: an unchanged digest skips the Done walk but still sees current stage and completion")
{
	FakeGame game;
	auto& q = game.Add(MQ104);
	QuestStageWatch::Watch watch;
	Detector detector;
	auto now = Clock::now();
	Drive(watch, detector, game, now, true);
	const auto doneCalls = game.doneCalls[MQ104];

	q.current = 40;
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestActiveStatus);
	const auto changes = Drive(watch, detector, game, now);
	REQUIRE(changes.size() == 1);
	CHECK(changes[0].currentStageChanged);
	CHECK(changes[0].currentStage == 40);
	CHECK(!changes[0].stagesChanged);
	CHECK(game.doneCalls[MQ104] == doneCalls);

	q.completed = true;
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);
	const auto next = Drive(watch, detector, game, now);
	REQUIRE(next.size() == 1);
	CHECK(next[0].completionChanged);
	CHECK(next[0].completed);
	CHECK(!next[0].stagesChanged);
	CHECK(game.doneCalls[MQ104] == doneCalls);
}

TEST("quest stage watch: a friend's stage set here is suppressed until it reads done, then forgotten")
{
	FakeGame game;
	game.Add(MQ104);
	QuestStageWatch::Watch watch;
	Detector detector;
	auto now = Clock::now();
	Drive(watch, detector, game, now, true);

	detector.NoteSetHere(MQ104, 10, now);
	game.SetStage(MQ104, 10);
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);
	auto changes = Drive(watch, detector, game, now);
	REQUIRE(changes.size() == 1);
	CHECK(changes[0].stagesChanged);  // the digest moved
	CHECK(changes[0].fresh.empty());  // but the friend's stage is not our progress

	// A console refusal that never reads done is forgotten after KEPT, so a later stage 10 is ours.
	detector.NoteSetHere(MQ104, 20, now);
	game.SetStage(MQ104, 20);
	now += StageLog::SetHere::KEPT + 1s;
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);
	changes = Drive(watch, detector, game, now);
	REQUIRE(changes.size() == 1);
	CHECK(changes[0].fresh == Stages{ 20 });
}

TEST("quest stage watch: a reset quest forgets its old done stages and reports them again once re-done")
{
	FakeGame game;
	game.Add(MQ104);
	QuestStageWatch::Watch watch;
	Detector detector;
	auto now = Clock::now();
	Drive(watch, detector, game, now, true);

	game.SetStage(MQ104, 10);
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);
	CHECK(Drive(watch, detector, game, now)[0].fresh == Stages{ 10 });

	game.quests[MQ104].done.clear();
	game.quests[MQ104].current = 0;
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestActiveStatus);
	CHECK(Drive(watch, detector, game, now)[0].fresh.empty());
	CHECK(detector.DoneOf(MQ104) && detector.DoneOf(MQ104)->empty());

	game.SetStage(MQ104, 10);
	watch.OnEvent(MQ104, QuestStageWatch::kUpdateQuestStageChange);
	const auto again = Drive(watch, detector, game, now);
	REQUIRE(again.size() == 1);
	CHECK(again[0].fresh == Stages{ 10 });
}

TEST("quest stage watch: a quest that unloads is forgotten and its return is a new baseline")
{
	FakeGame game;
	game.Add(MQ104);
	QuestStageWatch::Watch watch;
	Detector detector;
	auto now = Clock::now();
	Drive(watch, detector, game, now, true);
	game.SetStage(MQ104, 10);
	CHECK(Drive(watch, detector, game, now, true)[0].fresh == Stages{ 10 });

	game.quests.erase(MQ104);
	CHECK(detector.Examine(game, MQ104, now) == std::nullopt);
	CHECK(detector.DoneOf(MQ104) == nullptr);

	game.Add(MQ104).done = { 10 };
	const auto back = detector.Examine(game, MQ104, now);
	REQUIRE(back.has_value());
	CHECK(back->firstLook);
	CHECK(back->fresh.empty());
}

TEST("quest stage watch: a periodic sweep catches a change no event reported")
{
	FakeGame game;
	game.Add(MQ104);
	game.Add(MQ105);
	QuestStageWatch::Watch watch;
	Detector detector;
	auto now = Clock::now();
	Drive(watch, detector, game, now, true);

	game.SetStage(MQ104, 10);
	game.SetStage(MQ105, 20);
	const auto changes = Drive(watch, detector, game, now, true);
	REQUIRE(changes.size() == 2);
	CHECK(changes[0].fresh == Stages{ 10 });
	CHECK(changes[1].fresh == Stages{ 20 });
}

TEST("quest stage watch: setters and Clear keep the detector's cache aligned with QuestSync's overrides")
{
	FakeGame game;
	game.Add(MQ104);
	Detector detector;
	auto now = Clock::now();
	CHECK(detector.Examine(game, MQ104, now)->firstLook);

	detector.SetKnownCurrentStage(MQ104, 50);
	CHECK(detector.KnownCurrentStage(MQ104) == 50);
	game.quests[MQ104].current = 50;
	CHECK(detector.Examine(game, MQ104, now)->currentStageChanged == false);

	detector.Forget(MQ104);
	CHECK(detector.DoneOf(MQ104) == nullptr);
	CHECK(detector.KnownCurrentStage(MQ104, 7) == 7);

	game.Add(MQ105);
	CHECK(detector.Examine(game, MQ105, now)->firstLook);
	detector.NoteSetHere(MQ105, 12, now);
	detector.Clear();
	CHECK(detector.DoneOf(MQ104) == nullptr);
	CHECK(detector.Examine(game, MQ105, now)->firstLook);  // Clear resets the baseline too
	game.quests[MQ105].done = { 12 };
	CHECK(detector.Examine(game, MQ105, now)->fresh == Stages{ 12 });  // setHere cleared too
}
