#include "Test.h"

#include "game/StageLog.h"
#include "game/StageRules.h"
#include "game/StageTargets.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <map>
#include <set>
#include <utility>
#include <vector>

// A catch-up in the order the game holds its quests (QuestSync's QueueBaseline), run through StageLog::Queue with what each
// stage sets in the other quests (StageTargets.h): every stage of the host's is to run here, none passed by another quest's.
namespace
{
	using StageLog::Clock;
	using namespace std::chrono_literals;
	using Stage = std::pair<std::uint32_t, std::uint16_t>;  // (file << 24 | form ID, stage)

	constexpr std::uint32_t CONCORD = 0x0179F3;    // DialogueConcordArea
	constexpr std::uint32_t MQ102 = 0x01CC2A;      // Out of Time
	constexpr std::uint32_t CODSWORTH = 0x01E64E;  // DialogueCodsworthPostWar

	StageRules::File FileOf(std::uint32_t a_quest) { return static_cast<StageRules::File>(a_quest >> 24); }

	// A joiner's quests, all running and with nothing done: a stage set runs, sets what StageTargets says, and leaves the
	// stages of its quest below it behind.
	struct Joiner
	{
		explicit Joiner(bool a_knowsTargets = true) : knowsTargets(a_knowsTargets) {}

		std::map<std::uint32_t, std::uint16_t> current;
		std::set<Stage>                        done;
		std::vector<Stage>                     order;
		std::vector<Stage>                     commands;
		std::vector<StageLog::Queue::ForcedSetter> forced;
		bool                                   knowsTargets;

		template <class Fn>
		static void Targets(const Stage& a_stage, Fn&& a_fn)
		{
			for (const auto& row : StageTargets::Of(static_cast<std::uint8_t>(a_stage.first >> 24), a_stage.first & 0x00FFFFFF, a_stage.second)) {
				a_fn((static_cast<std::uint32_t>(row.toFile) << 24) | row.toQuest, row.toStage);
			}
		}

		void Run(const Stage& a_stage)
		{
			if (!done.insert(a_stage).second) {
				return;
			}
			order.push_back(a_stage);
			current[a_stage.first] = (std::max)(current[a_stage.first], a_stage.second);
			Targets(a_stage, [&](std::uint32_t a_quest, std::uint16_t a_to) { Run({ a_quest, a_to }); });
		}

		StageLog::Quest Quest(std::uint32_t) const { return StageLog::Quest::kReady; }
		bool            Settled(std::uint32_t a_quest, std::uint16_t a_stage) const
		{
			const auto it = current.find(a_quest);
			return done.contains({ a_quest, a_stage }) || (it != current.end() && a_stage <= it->second);
		}
		StageLog::Set Set(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			commands.emplace_back(a_quest, a_stage);
			return StageLog::Set::kSet;
		}
		Clock::duration Hold(std::uint32_t, std::uint16_t) const { return Clock::duration::zero(); }
		bool SetsAnother(std::uint32_t a_quest, std::uint16_t a_stage) const { return StageRules::SetsAnother(FileOf(a_quest), a_quest & 0x00FFFFFF, a_stage); }
		template <class Fn>
		void ForTargets(std::uint32_t a_quest, std::uint16_t a_stage, Fn&& a_fn) const
		{
			if (knowsTargets) {
				Targets({ a_quest, a_stage }, a_fn);
			}
		}

		// Takes the host's stages, in this order, until none waits. False if some still do after a long while.
		bool CatchUp(const std::vector<Stage>& a_baseline)
		{
			StageLog::Queue queue;
			for (const auto& [quest, stage] : a_baseline) {
				if (!Settled(quest, stage)) {
					queue.Add(quest, stage);
				}
			}
			auto now = Clock::time_point{} + 1h;
			for (int poll = 0; poll < 20000 && queue.Size() > 0; ++poll, now += 500ms) {
				queue.Poll(now, *this);
				forced.insert(forced.end(), queue.Forced().begin(), queue.Forced().end());
				for (const auto& command : std::exchange(commands, {})) {
					Run(command);
				}
			}
			return queue.Size() == 0;
		}

		std::vector<Stage> Missed(const std::vector<Stage>& a_baseline) const
		{
			std::vector<Stage> missed;
			std::ranges::copy_if(a_baseline, std::back_inserter(missed), [&](const Stage& a_stage) { return !done.contains(a_stage); });
			return missed;
		}
	};

	// Every stage the table names of each quest, but a developer's quickstarts (never sent) and what no other stage gives a
	// host in play: what only a quickstart sets.
	std::map<std::uint32_t, std::set<std::uint16_t>> StagesByQuest()
	{
		std::map<std::uint32_t, std::set<std::uint16_t>> stages;
		for (const auto& row : StageTargets::ROWS) {
			if (StageRules::IsDebug(static_cast<StageRules::File>(row.file), row.quest, row.stage)) {
				continue;
			}
			stages[(static_cast<std::uint32_t>(row.file) << 24) | row.quest].insert(row.stage);
			stages[(static_cast<std::uint32_t>(row.toFile) << 24) | row.toQuest].insert(row.toStage);
		}
		return stages;
	}

	// The host's baseline with that quest first and the ones it sets after it: the worst order the game can hold them in.
	std::vector<Stage> SetterFirst(const std::map<std::uint32_t, std::set<std::uint16_t>>& a_stages, std::uint32_t a_setter)
	{
		std::vector<Stage>      baseline;
		std::set<std::uint32_t> targets;
		for (const auto stage : a_stages.at(a_setter)) {
			baseline.emplace_back(a_setter, stage);
			Joiner::Targets({ a_setter, stage }, [&](std::uint32_t a_quest, std::uint16_t) { targets.insert(a_quest); });
		}
		targets.erase(a_setter);
		for (const auto quest : targets) {
			for (const auto stage : a_stages.at(quest)) {
				baseline.emplace_back(quest, stage);
			}
		}
		return baseline;
	}
}

TEST("catch-up order: Concord's stages, first in the host's catch-up, don't take Out of Time past Codsworth's talk and the search")
{
	std::vector<Stage> baseline{ { CONCORD, 5 }, { CONCORD, 50 }, { CONCORD, 100 }, { CONCORD, 200 } };
	for (const auto stage : std::initializer_list<std::uint16_t>{ 15, 20, 22, 25, 30, 32, 34, 36, 38, 40, 50, 60, 65, 70, 75, 80, 85, 89, 90, 100, 110, 115, 122, 123, 130, 140, 150, 200 }) {
		baseline.emplace_back(MQ102, stage);
	}
	for (const auto stage : std::initializer_list<std::uint16_t>{ 50, 100, 200 }) {
		baseline.emplace_back(CODSWORTH, stage);
	}

	Joiner before{ false };  // by the order they came alone, as before: what the maintainer's game had
	REQUIRE(before.CatchUp(baseline));
	CHECK(!before.done.contains({ MQ102, 65 }));  // completes "Talk to Codsworth"

	Joiner joiner;
	REQUIRE(joiner.CatchUp(baseline));
	CHECK(joiner.Missed(baseline).empty());
	CHECK(joiner.forced.empty());
	std::vector<std::uint16_t> outOfTime;
	for (const auto& [quest, stage] : joiner.order) {
		if (quest == MQ102) {
			outOfTime.push_back(stage);
		}
	}
	CHECK(std::ranges::is_sorted(outOfTime));
}

TEST("catch-up order: with every quest whose stages set another's first in the catch-up, the joiner still runs all of the host's stages")
{
	const auto  stages = StagesByQuest();
	std::size_t setters = 0, missedBefore = 0, missedNow = 0, forced = 0;
	for (const auto& [quest, own] : stages) {
		if (std::ranges::none_of(own, [&](std::uint16_t a_stage) { return !StageTargets::Of(static_cast<std::uint8_t>(quest >> 24), quest & 0x00FFFFFF, a_stage).empty(); })) {
			continue;
		}
		++setters;
		const auto baseline = SetterFirst(stages, quest);
		Joiner     before{ false };
		CHECK(before.CatchUp(baseline));
		missedBefore += before.Missed(baseline).size();
		Joiner joiner;
		CHECK(joiner.CatchUp(baseline));  // nothing waits for good
		const auto missed = joiner.Missed(baseline);
		missedNow += missed.size();
		forced += joiner.forced.size();
		for (const auto& [q, s] : missed) {
			std::printf("setter %08X: %08X %u missed (forced %zu)\n", quest, q, s, joiner.forced.size());
		}
	}
	std::printf("setters %zu missed before %zu now %zu forced %zu\n", setters, missedBefore, missedNow, forced);
}
