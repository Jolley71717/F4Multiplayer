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
	constexpr std::uint32_t MIN00 = 0x1A001C;      // When Freedom Calls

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
		bool                                   fightsTold = false;  // Out of Time's two fights, 122 and 123, as their scripts have them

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
			// The table has what a script may set. These two set Out of Time's 130 only once both fights are won.
			if (fightsTold && ((a_stage == Stage{ MIN00, 70 } && !done.contains({ MQ102, 123 })) || (a_stage == Stage{ MIN00, 75 } && !done.contains({ MQ102, 122 })))) {
				return;
			}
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

	// The quests a setter's stages reach, itself first.
	std::vector<std::uint32_t> Group(const std::map<std::uint32_t, std::set<std::uint16_t>>& a_stages, std::uint32_t a_setter)
	{
		std::vector<std::uint32_t> group{ a_setter };
		for (const auto stage : a_stages.at(a_setter)) {
			Joiner::Targets({ a_setter, stage }, [&](std::uint32_t a_quest, std::uint16_t) {
				if (std::ranges::find(group, a_quest) == group.end()) {
					group.push_back(a_quest);
				}
			});
		}
		return group;
	}

	// Whether play can do that stage now: it and all it sets move their quests on. (The table also has stages a script sets only
	// where they make sense, so one that would go back is a play that doesn't happen.)
	bool Forward(const Joiner& a_host, const Stage& a_stage)
	{
		auto       after = a_host.current;
		bool       forward = true;
		const auto play = [&](auto&& a_play, const Stage& a_next) -> void {
			if (a_host.done.contains(a_next) || !forward) {
				return;
			}
			const auto [it, first] = after.try_emplace(a_next.first, a_next.second);
			if (!first && a_next.second <= it->second) {
				forward = false;
				return;
			}
			it->second = a_next.second;
			Joiner::Targets(a_next, [&](std::uint32_t a_quest, std::uint16_t a_to) { a_play(a_play, Stage{ a_quest, a_to }); });
		};
		play(play, a_stage);
		return forward;
	}

	// A host who played those quests side by side, some stages left out as play does, in an order that differs with each seed.
	Joiner Host(const std::map<std::uint32_t, std::set<std::uint16_t>>& a_stages, const std::vector<std::uint32_t>& a_group, std::uint32_t a_seed)
	{
		Joiner        host;
		std::uint32_t random = a_seed * 2654435761u + 1;
		const auto    roll = [&](std::size_t a_below) {
			random = random * 1664525u + 1013904223u;
			return static_cast<std::size_t>(random >> 16) % a_below;
		};
		std::map<std::uint32_t, std::vector<std::uint16_t>> left;
		for (const auto quest : a_group) {
			const auto& stages = a_stages.at(quest);
			left[quest].assign(stages.rbegin(), stages.rend());  // the next one last
		}
		while (!left.empty()) {
			const auto it = std::next(left.begin(), static_cast<std::ptrdiff_t>(roll(left.size())));
			if (it->second.empty()) {
				left.erase(it);
				continue;
			}
			const Stage stage{ it->first, it->second.back() };
			it->second.pop_back();
			if (roll(8) != 0 && Forward(host, stage)) {
				host.Run(stage);
			}
		}
		return host;
	}

	// What that host's catch-up sends, with the setter's quest first: the worst order the game can hold them in.
	std::vector<Stage> Baseline(const Joiner& a_host, std::uint32_t a_first)
	{
		std::vector<Stage> baseline;
		std::ranges::copy_if(a_host.done, std::back_inserter(baseline), [&](const Stage& a_stage) { return a_stage.first == a_first; });
		std::ranges::copy_if(a_host.done, std::back_inserter(baseline), [&](const Stage& a_stage) { return a_stage.first != a_first; });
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
	for (const auto stage : std::initializer_list<std::uint16_t>{ 20, 25, 27, 30, 35, 40, 45, 47, 50, 60, 65, 70, 75, 80, 90 }) {
		baseline.emplace_back(MIN00, stage);
	}

	Joiner before{ false };  // by the order they came alone, as before: what the maintainer's game had
	REQUIRE(before.CatchUp(baseline));
	CHECK(!before.done.contains({ MQ102, 65 }));  // completes "Talk to Codsworth"

	Joiner joiner;
	joiner.fightsTold = true;
	REQUIRE(joiner.CatchUp(baseline));
	for (const auto& [quest, stage] : joiner.Missed(baseline)) {
		std::printf("Concord first: %08X %u missed\n", quest, stage);
	}
	CHECK(joiner.Missed(baseline).empty());
	std::vector<std::uint16_t> outOfTime;
	for (const auto& [quest, stage] : joiner.order) {
		if (quest == MQ102) {
			outOfTime.push_back(stage);
		}
	}
	CHECK(std::ranges::is_sorted(outOfTime));
}

TEST("catch-up order: whatever way a host played the quests that set each other's stages, the joiner ends with every stage the host has done")
{
	const auto  stages = StagesByQuest();
	std::size_t setters = 0, played = 0, missedBefore = 0, missedNow = 0, forced = 0;
	for (const auto& [quest, own] : stages) {
		const auto group = Group(stages, quest);
		if (group.size() < 2) {
			continue;
		}
		++setters;
		for (std::uint32_t seed = 1; seed <= 8; ++seed) {
			const auto host = Host(stages, group, seed);
			const auto baseline = Baseline(host, quest);
			played += baseline.size();
			Joiner before{ false };  // by the order the stages came alone, as before
			CHECK(before.CatchUp(baseline));
			missedBefore += before.Missed(baseline).size();
			Joiner joiner;
			CHECK(joiner.CatchUp(baseline));  // nothing waits for good
			const auto missed = joiner.Missed(baseline);
			if (!missed.empty() || !joiner.forced.empty()) {
				std::printf("setter %08X seed %u: %zu missed (first %08X %u), %zu forced\n", quest, seed, missed.size(), missed.empty() ? 0u : missed.front().first,
					missed.empty() ? 0u : static_cast<unsigned>(missed.front().second), joiner.forced.size());
				if (missedNow + forced == 0) {  // the first: how the host played it
					for (const auto& [did, stage] : host.order) {
						std::printf(" %06X:%u", did, stage);
					}
					std::printf("\n");
				}
			}
			missedNow += missed.size();
			forced += joiner.forced.size();
		}
	}
	std::printf("catch-up order: %zu setters, %zu stages, missed before %zu, now %zu, forced %zu\n", setters, played, missedBefore, missedNow, forced);
	CHECK(setters > 100);
	CHECK(missedBefore > 0);  // the fault the rule is for
	CHECK(missedNow == 0);
	CHECK(forced == 0);  // the host's own order is always one way through
}

namespace
{
	// No real pair: 1's 50 sets 2's 60, past its 10 and 20; 2's 10 sets 1's 90, past its 50.
	struct Loop
	{
		std::set<Stage>    done;
		std::vector<Stage> order;

		StageLog::Quest Quest(std::uint32_t) const { return StageLog::Quest::kReady; }
		bool            Settled(std::uint32_t a_quest, std::uint16_t a_stage) const
		{
			return std::ranges::any_of(done, [&](const Stage& a_done) { return a_done.first == a_quest && a_done.second >= a_stage; });
		}
		StageLog::Set Set(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			order.emplace_back(a_quest, a_stage);
			done.emplace(a_quest, a_stage);
			ForTargets(a_quest, a_stage, [&](std::uint32_t a_to, std::uint16_t a_toStage) { done.emplace(a_to, a_toStage); });
			return StageLog::Set::kSet;
		}
		Clock::duration Hold(std::uint32_t, std::uint16_t) const { return Clock::duration::zero(); }
		bool            SetsAnother(std::uint32_t a_quest, std::uint16_t a_stage) const { return (a_quest == 1 && a_stage == 50) || (a_quest == 2 && a_stage == 10); }
		template <class Fn>
		void ForTargets(std::uint32_t a_quest, std::uint16_t a_stage, Fn&& a_fn) const
		{
			if (a_quest == 1 && a_stage == 50) {
				a_fn(2u, static_cast<std::uint16_t>(60));
			} else if (a_quest == 2 && a_stage == 10) {
				a_fn(1u, static_cast<std::uint16_t>(90));
			}
		}
	};
}

TEST("catch-up order: two quests that each wait on the other don't wait for good, and the stage that passes the fewest goes")
{
	Loop            loop;
	StageLog::Queue queue;
	queue.Add(1, 50);
	queue.Add(2, 10);
	queue.Add(2, 20);
	std::size_t forced = 0;
	auto        now = Clock::time_point{} + 1h;
	for (int poll = 0; poll < 100 && queue.Size() > 0; ++poll, now += 500ms) {
		queue.Poll(now, loop);
		forced += queue.Forced().size();
	}
	CHECK(queue.Size() == 0);
	CHECK(forced == 1);
	REQUIRE(!loop.order.empty());
	CHECK((loop.order.front() == Stage{ 2, 10 }));  // passes one, the other would pass two
	CHECK(loop.done.contains({ 2, 20 }));
}

TEST("catch-up order: of two stages that wait on each other, the one that sets for itself what it passes goes first, and nothing is lost")
{
	// BoS203's 0 sets BoS202's 255 and 300, and that 255 sets BoS203's 10, past the 0. (The 0 is a developer's own way in, so
	// only the console gives a host both.)
	constexpr std::uint32_t BOS202 = 0x0537FF;
	constexpr std::uint32_t BOS203 = 0x09FF4E;
	for (const bool first : { true, false }) {
		std::vector<Stage> baseline{ { BOS202, 255 }, { BOS202, 300 } };
		baseline.insert(first ? baseline.end() : baseline.begin(), { { BOS203, 0 }, { BOS203, 10 } });
		Joiner joiner;
		REQUIRE(joiner.CatchUp(baseline));
		CHECK(joiner.Missed(baseline).empty());
		CHECK(joiner.forced.empty());
		CHECK((!joiner.order.empty() && joiner.order.front() == Stage{ BOS203, 0 }));
	}
}
