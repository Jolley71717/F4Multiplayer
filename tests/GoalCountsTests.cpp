// Settlement goals read the same for every player (game/GoalCounts.h): Sanctuary's beds, food, water and defense, with the
// host's figures as the session tells them (WorkshopNumbers.h) or friends' pieces as their games report them
// (ResourceMirror.h), against a stand-in for what each game's own script does on a workshop event.

#include "Test.h"

#include "Protocol.h"
#include "game/GoalCounts.h"
#include "game/ResourceMirror.h"
#include "game/WorkshopNumbers.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>

namespace
{
	using namespace std::chrono_literals;
	using ResourceMirror::Kind;
	using ResourceMirror::Values;

	constexpr std::uint32_t SANCTUARY = 0x0002'50FE;
	constexpr std::uint32_t RED_ROCKET = 0x0005'4BAE;
	constexpr std::uint32_t BED_PERCENT = 0x000A'190D;
	constexpr float         BEDS_WANTED = 5.0f;  // Min01BedTotal

	// One player's game at Sanctuary's beds goal: its own workbench, the goal's globals, and its done stage.
	struct Game
	{
		float            own = 0.0f;  // its own workbench's beds
		float            count = 0.0f;
		float            percent = 0.0f;
		bool             done = false;
		unsigned         shown = 0;  // times the goal was shown again
		GoalCounts::Book book;

		// UpdateWorkshopObjectivesSpecific on a workshop event at the settlement: nothing unless its own rating moved.
		void WorkshopEvent()
		{
			const auto diff = std::floor(own - count);
			if (diff == 0.0f) {
				return;
			}
			percent = (std::min)(own / BEDS_WANTED * 100.0f, 100.0f);
			count += diff;
			++shown;
			if (count >= BEDS_WANTED) {
				done = true;
			}
		}

		void Look(std::optional<float> a_count)
		{
			const auto want = a_count && !done ? std::optional{ GoalCounts::Percent(*a_count, 0.0f, BEDS_WANTED) } : std::nullopt;
			const auto step = book.Look(BED_PERCENT, percent, want, done);
			if (step.write) {
				percent = *step.write;
			}
			shown += step.say;
		}

		std::size_t PutBack()
		{
			return book.PutBack([&](std::uint32_t) { return std::optional{ percent }; }, [&](std::uint32_t, float a_value) { percent = a_value; });
		}
	};

	Protocol::BenchFigures HostHas(std::uint32_t a_bench, int a_beds)
	{
		return WorkshopNumbers::Of(a_bench, { .food = 2, .water = 3, .defense = 1, .beds = a_beds });
	}

	struct Copies
	{
		std::uint32_t BenchOf(const ResourceMirror::Key&) { return SANCTUARY; }
	};
}

TEST("settlement goals: at the host's settlement three players read the same percent, whatever each one's own workbench counts")
{
	WorkshopNumbers::Reporter               reporter;
	std::array<WorkshopNumbers::Heard, 2>   heard;
	Game                                    host;
	std::array<Game, 2>                     friends;
	friends[1].own = 1.0f;  // a bed in their own save's Sanctuary, counted at their quest's start
	friends[1].WorkshopEvent();
	const auto look = [&] {
		const std::array owned{ HostHas(SANCTUARY, static_cast<int>(host.own)) };
		for (const auto& word : reporter.Update(owned)) {
			for (auto& each : heard) {
				(void)each.Take(word);
			}
		}
		host.Look(std::nullopt);  // no friend's piece is its own there: the host's count is the host's game's
		for (std::size_t i = 0; i < friends.size(); ++i) {
			friends[i].Look(GoalCounts::Count(ResourceMirror::kBeds, heard[i].Of(SANCTUARY), true, friends[i].own, Values{}));
		}
	};

	host.own = 3.0f;
	host.WorkshopEvent();
	CHECK(friends[0].percent == 0.0f);  // the fault: 0% and 20% where the host reads 60%
	CHECK(friends[1].percent == 20.0f);
	look();
	CHECK(host.percent == 60.0f);
	CHECK(friends[0].percent == 60.0f);
	CHECK(friends[1].percent == 60.0f);
	CHECK(friends[0].shown == 1u);

	// A workshop event in a friend's game changes nothing of ours: its count was never written, so its script finds no difference.
	friends[0].WorkshopEvent();
	CHECK(friends[0].percent == 60.0f);
	CHECK(friends[0].count == 0.0f);
	CHECK(friends[0].shown == 1u);

	// Their own rating did change: their script says its own percent, and the next look the session's again.
	friends[1].own = 2.0f;
	friends[1].WorkshopEvent();
	CHECK(friends[1].percent == 40.0f);
	look();
	CHECK(friends[1].percent == 60.0f);

	// The host's fifth bed: the stage reaches everyone, and each reads 100 (Sturges' next line waits for it).
	host.own = 5.0f;
	host.WorkshopEvent();
	CHECK(host.done);
	friends[0].done = friends[1].done = true;
	look();
	CHECK(host.percent == 100.0f);
	CHECK(friends[0].percent == 100.0f);
	CHECK(friends[1].percent == 100.0f);
	// Scrapped later in the host's game: a goal met stays met.
	host.own = 2.0f;
	host.WorkshopEvent();
	look();
	CHECK(host.percent == 100.0f);
	CHECK(friends[0].percent == 100.0f);
}

TEST("settlement goals: where each game builds its own, three players' beds add up in every game")
{
	constexpr std::array         ids{ 1u, 2u, 3u };
	constexpr std::array         beds{ 2, 1, 2 };
	std::array<Game, 3>          games;
	std::array<ResourceMirror::Tally, 3> tallies;
	for (std::size_t i = 0; i < games.size(); ++i) {
		games[i].own = static_cast<float>(beds[i]);
		games[i].WorkshopEvent();
		for (std::size_t other = 0; other < games.size(); ++other) {
			for (int bed = 0; other != i && bed < beds[other]; ++bed) {
				CHECK(tallies[i].Set(ids[other], { 0xFF00'0100u + static_cast<std::uint32_t>(bed), { 0, 0, 0, 1.0f, 0, 0 } }));
			}
		}
	}
	const auto countIn = [&](std::size_t a_game) {
		Copies copies;
		return GoalCounts::Count(ResourceMirror::kBeds, std::nullopt, true, games[a_game].own, tallies[a_game].Totals(copies).at(SANCTUARY));
	};
	for (std::size_t i = 0; i < games.size(); ++i) {
		CHECK(!games[i].done);  // the fault: five beds stand there and no game counts five
		CHECK(countIn(i) == 5.0f);
		games[i].Look(countIn(i));
		CHECK(games[i].percent == 100.0f);
		CHECK(games[i].count == static_cast<float>(beds[i]));
	}
	// The third player leaves with their two.
	tallies[0].Forget(ids[2]);
	CHECK(countIn(0) == 3.0f);
	games[0].Look(countIn(0));
	CHECK(games[0].percent == 60.0f);
}

TEST("settlement goals: only the settlement the host's figures name is theirs, and a target worked out in play is each game's own")
{
	const std::optional<Protocol::BenchFigures> none;
	const auto figures = std::optional{ HostHas(SANCTUARY, 3) };
	CHECK(GoalCounts::Count(ResourceMirror::kBeds, figures, true, 0.0f, Values{}) == 3.0f);
	CHECK(GoalCounts::Count(ResourceMirror::kFood, figures, true, 0.0f, Values{}) == 2.0f);
	CHECK(GoalCounts::Count(ResourceMirror::kWater, figures, true, 0.0f, Values{}) == 3.0f);
	CHECK(GoalCounts::Count(ResourceMirror::kSafety, figures, true, 0.0f, Values{}) == 1.0f);

	// Another settlement, not the host's: its own count, untouched, unless friends' pieces stand there.
	WorkshopNumbers::Heard heard;
	(void)heard.Take(Protocol::BenchNumbers{ { *figures } });
	CHECK(!heard.Of(RED_ROCKET));
	CHECK(!GoalCounts::Count(ResourceMirror::kBeds, heard.Of(RED_ROCKET), true, 4.0f, Values{}));
	CHECK(GoalCounts::Count(ResourceMirror::kWater, none, true, 2.0f, Values{ 0, 3.0f, 0, 0, 0, 0 }) == 5.0f);
	CHECK(!GoalCounts::Count(ResourceMirror::kFood, none, true, 2.0f, Values{ 0, 3.0f, 0, 0, 0, 0 }));
	CHECK(!GoalCounts::Count(ResourceMirror::kBeds, none, true, std::nullopt, Values{ 0, 0, 0, 1.0f, 0, 0 }));  // no workbench here

	// The Minutemen's food job: its target came from this game's own settlement.
	CHECK(!GoalCounts::Count(ResourceMirror::kFood, figures, false, 1.0f, Values{}));

	// The script's rating indices.
	CHECK(GoalCounts::KindOf(0) == ResourceMirror::kFood);
	CHECK(GoalCounts::KindOf(3) == ResourceMirror::kSafety);
	CHECK(GoalCounts::KindOf(4) == ResourceMirror::kWater);
	CHECK(GoalCounts::KindOf(5) == ResourceMirror::kPower);
	CHECK(GoalCounts::KindOf(6) == ResourceMirror::kBeds);
	CHECK(!GoalCounts::KindOf(20));  // Nuka-World's outposts: the happiness target
}

TEST("settlement goals: the percent is whole, within 0 to 100, and 100 only at the target")
{
	CHECK(GoalCounts::Percent(0, 0, 5) == 0.0f);
	CHECK(GoalCounts::Percent(3, 0, 5) == 60.0f);
	CHECK(GoalCounts::Percent(2, 0, 3) == 66.0f);
	CHECK(GoalCounts::Percent(999, 0, 1000) == 99.0f);
	CHECK(GoalCounts::Percent(5, 0, 5) == 100.0f);
	CHECK(GoalCounts::Percent(9, 0, 5) == 100.0f);
	CHECK(GoalCounts::Percent(6, 4, 8) == 50.0f);
	CHECK(GoalCounts::Percent(2, 4, 8) == 0.0f);  // below where it began
	CHECK(GoalCounts::Percent(3, 5, 5) == 0.0f);
}

TEST("settlement goals: no save and no session's end leaves the session's percent in a player's own game, but a goal met stays met")
{
	Game game;
	game.own = 1.0f;
	game.WorkshopEvent();
	CHECK(game.percent == 20.0f);
	game.Look(3.0f);
	CHECK(game.percent == 60.0f);
	const auto shown = game.shown;

	// The save holds the game's own; the next look has the session's again, without a word on screen.
	CHECK(game.PutBack() == 1u);
	CHECK(game.percent == 20.0f);
	CHECK(game.count == 1.0f);
	CHECK(game.PutBack() == 0u);
	game.Look(3.0f);
	CHECK(game.percent == 60.0f);
	CHECK(game.shown == shown);

	// Its script counted just before the save: what it set stays.
	game.own = 2.0f;
	game.WorkshopEvent();
	CHECK(game.PutBack() == 0u);
	CHECK(game.percent == 40.0f);

	// Nothing to go by any more (the host left, or gave the settlement up): the game's own again.
	game.Look(3.0f);
	CHECK(game.percent == 60.0f);
	game.Look(std::nullopt);
	CHECK(game.percent == 40.0f);

	// Met: 100, and not taken back.
	game.Look(4.0f);
	game.done = true;
	game.Look(std::nullopt);
	CHECK(game.percent == 100.0f);
	CHECK(game.PutBack() == 0u);
	CHECK(game.percent == 100.0f);
}

TEST("settlement goals: a goal the session's count met with no game setting its stage is asked for after a while, three times at most")
{
	GoalCounts::Reached                 reached;
	const GoalCounts::Clock::time_point t0{ 1h };
	CHECK(!reached.Ask(BED_PERCENT, true, t0));  // the counting game's own stage comes first
	CHECK(!reached.Ask(BED_PERCENT, true, t0 + GoalCounts::GRACE - 1ms));
	CHECK(!reached.Ask(BED_PERCENT, false, t0 + GoalCounts::GRACE));  // it did, or a bed was scrapped: from the start again
	const auto t1 = t0 + 1min;
	CHECK(!reached.Ask(BED_PERCENT, true, t1));
	CHECK(reached.Ask(BED_PERCENT, true, t1 + GoalCounts::GRACE));
	CHECK(!reached.Ask(BED_PERCENT, true, t1 + GoalCounts::GRACE + 1s));
	CHECK(reached.Ask(BED_PERCENT, true, t1 + GoalCounts::GRACE + GoalCounts::RETRY));
	CHECK(reached.Ask(BED_PERCENT, true, t1 + GoalCounts::GRACE + 2 * GoalCounts::RETRY));
	CHECK(!reached.Ask(BED_PERCENT, true, t1 + 1h));
}
