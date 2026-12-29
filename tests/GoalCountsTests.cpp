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
#include <future>
#include <initializer_list>
#include <map>
#include <optional>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using ResourceMirror::Kind;
	using ResourceMirror::Values;

	constexpr std::uint32_t SANCTUARY = 0x0002'50FE;
	constexpr std::uint32_t RED_ROCKET = 0x0005'4BAE;
	constexpr std::uint32_t BED_PERCENT = 0x000A'190D;
	constexpr std::uint32_t BED_COUNT = 0x0005'FD8D;
	constexpr float         BEDS_WANTED = 5.0f;  // Min01BedTotal

	constexpr GoalCounts::Script BEDS{ BED_COUNT, 0.0f, BEDS_WANTED };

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

		auto Reads()
		{
			return [this](std::uint32_t a_global) { return std::optional{ a_global == BED_COUNT ? count : percent }; };
		}

		auto Writes()
		{
			return [this](std::uint32_t, float a_value) { percent = a_value; };
		}

		void Look(std::optional<float> a_count)
		{
			const auto want = a_count && !done ? std::optional{ GoalCounts::Percent(*a_count, 0.0f, BEDS_WANTED) } : std::nullopt;
			shown += book.Look(BED_PERCENT, BEDS, want, done, Reads(), Writes()).say;
		}

		std::size_t PutBack()
		{
			return book.PutBack(Reads(), Writes());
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
	CHECK(std::abs(host.percent - 60.0f) < 0.001f);  // the script's own, not rounded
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

namespace
{
	// The pieces one player built, as their game reads them, and what it reports of them (WorkshopSync's TrackOwnResources
	// and ResourceReporterEngine: a piece that may count is tracked, and told by its worth).
	struct Builder
	{
		std::uint32_t                                  id = 0;
		std::map<std::uint32_t, ResourceMirror::Piece> pieces;
		ResourceMirror::Reporter                       reporter;

		ResourceMirror::Look Look(std::uint32_t a_ref)
		{
			const auto it = pieces.find(a_ref);
			return it != pieces.end() ? ResourceMirror::Look{ ResourceMirror::Look::State::kHere, ResourceMirror::Worth(it->second) } : ResourceMirror::Look{};
		}

		void Build(std::uint32_t a_ref, const ResourceMirror::Piece& a_piece) { pieces[a_ref] = a_piece; }

		// One poll, sent to those games.
		void Tell(GoalCounts::Clock::time_point a_now, std::initializer_list<ResourceMirror::Tally*> a_to)
		{
			for (const auto& [ref, piece] : pieces) {
				if (!reporter.Tracks(ref) && ResourceMirror::MayCount(piece)) {
					CHECK(reporter.Track(ref));
				}
			}
			for (const auto& entry : reporter.Poll(*this, a_now)) {
				for (const auto to : a_to) {
					CHECK(to->Set(id, entry));
				}
			}
		}

		// The workbench's base value: every linked bed, whoever sleeps in it.
		[[nodiscard]] float Beds() const
		{
			float beds = 0.0f;
			for (const auto& [ref, piece] : pieces) {
				beds += piece.base[ResourceMirror::kBeds];
			}
			return beds;
		}
	};

	// A bed, and whether a settler is assigned to it: the engine says one with nobody can't produce.
	ResourceMirror::Piece Bed(bool a_assigned)
	{
		const Values one{ 0, 0, 0, 1.0f, 0, 0 };
		return { one, one, a_assigned };
	}

	Values FriendsAt(const ResourceMirror::Tally& a_tally)
	{
		Copies     copies;
		const auto totals = a_tally.Totals(copies);
		const auto it = totals.find(SANCTUARY);
		return it != totals.end() ? it->second : Values{};
	}

	std::optional<float> BedsIn(const Builder& a_player, const ResourceMirror::Tally& a_tally)
	{
		return GoalCounts::Count(ResourceMirror::kBeds, std::nullopt, true, a_player.Beds(), FriendsAt(a_tally));
	}
}

TEST("settlement goals: with the shared workshop off, a friend's beds count with nobody assigned to them, for three players of whom one joins late")
{
	std::array<Builder, 3>               players;
	std::array<ResourceMirror::Tally, 3> tallies;  // what each game was told
	std::array<Game, 3>                  games;
	for (std::uint32_t i = 0; i < players.size(); ++i) {
		players[i].id = i + 1;
	}
	auto now = GoalCounts::Clock::time_point{} + 1h;

	// The first player builds four beds one by one, nobody to sleep in any: the second reads the same percent after each.
	for (std::uint32_t bed = 1; bed <= 4; ++bed) {
		players[0].Build(0xFF00'0100u + bed, Bed(false));
		games[0].own = players[0].Beds();
		games[0].WorkshopEvent();
		now += ResourceMirror::POLL;
		players[0].Tell(now, { &tallies[1] });
		const auto count = BedsIn(players[1], tallies[1]);
		CHECK(count == static_cast<float>(bed));  // the fault: no count, and 0% to the fourth
		games[1].Look(count);
		CHECK(std::abs(games[1].percent - games[0].percent) < 0.001f);
	}
	CHECK(games[1].percent == 80.0f);
	CHECK(games[1].count == 0.0f);  // never its own count

	// The second builds the fifth. No game counts five of its own, and both read the goal as met.
	players[1].Build(0xFF00'0101u, Bed(false));
	now += ResourceMirror::POLL;
	players[1].Tell(now, { &tallies[0] });
	CHECK(BedsIn(players[0], tallies[0]) == 5.0f);
	CHECK(BedsIn(players[1], tallies[1]) == 5.0f);

	// The third joins now: everyone tells everything again.
	CHECK(!BedsIn(players[2], tallies[2]));
	players[0].reporter.SendAll();
	players[1].reporter.SendAll();
	now += ResourceMirror::POLL;
	players[0].Tell(now, { &tallies[1], &tallies[2] });
	players[1].Tell(now, { &tallies[0], &tallies[2] });
	for (std::size_t i = 0; i < players.size(); ++i) {
		CHECK(BedsIn(players[i], tallies[i]) == 5.0f);
		games[i].Look(BedsIn(players[i], tallies[i]));
		CHECK(games[i].percent == 100.0f);
	}
}

TEST("settlement goals: a friend's bed counts the same assigned and not, and no more once it is scrapped")
{
	constexpr std::uint32_t BED = 0xFF00'0101u;
	Builder                 builder;
	Builder                 other;
	ResourceMirror::Tally   told;
	builder.id = 1;
	auto       now = GoalCounts::Clock::time_point{} + 1h;
	const auto after = [&] {
		now += ResourceMirror::POLL;
		builder.Tell(now, { &told });
		return BedsIn(other, told);
	};
	builder.Build(BED, Bed(false));
	CHECK(after() == 1.0f);
	builder.Build(BED, Bed(true));
	CHECK(after() == 1.0f);
	builder.Build(BED, Bed(false));
	CHECK(after() == 1.0f);
	builder.pieces.erase(BED);
	CHECK(!after());
	CHECK(told.Size() == 0u);
}

TEST("settlement goals: a friend's crop with nobody to work it still counts for nothing, and counts once it has somebody")
{
	constexpr std::uint32_t CROP = 0xFF00'0201u;
	const Values            half{ 0.5f, 0, 0, 0, 0, 0 };
	Builder                 builder;
	ResourceMirror::Tally   told;
	builder.id = 1;
	auto now = GoalCounts::Clock::time_point{} + 1h;
	builder.Build(CROP, { half, half, false });
	builder.Tell(now, { &told });
	CHECK(builder.reporter.Tracks(CROP));  // watched, for when it does
	CHECK(!ResourceMirror::Any(FriendsAt(told)));
	builder.Build(CROP, { half, half, true });
	now += ResourceMirror::POLL;
	builder.Tell(now, { &told });
	CHECK(FriendsAt(told) == half);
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

TEST("settlement goals: a job whose target each game worked out reads the host's own percent in every game")
{
	constexpr std::uint32_t FOOD_PERCENT = 0x0016'1D51;
	constexpr std::uint32_t FOOD_COUNT = 0x0016'1D50;
	WorkshopNumbers::Reporter reporter;
	WorkshopNumbers::Heard    heard;
	const auto                now = [&](std::optional<float> a_shown) {
		auto figures = HostHas(SANCTUARY, 0);
		GoalCounts::Jobs jobs;
		if (a_shown) {
			jobs.Set(ResourceMirror::kFood, GoalCounts::JobWord(*a_shown));
		}
		jobs.PutOn(figures);
		for (const auto& word : reporter.Update(std::array{ figures })) {
			const auto back = Protocol::DecodeBenchNumbers(Protocol::Encode(word, Protocol::MessageType::kBenchNumbers));
			REQUIRE(back);
			(void)heard.Take(*back);
		}
		return GoalCounts::JobPercent(heard.Of(SANCTUARY), ResourceMirror::kFood);
	};
	// The friend's own settlement is short of nothing: a target of 4 with 4 there, where the host's asks for 15 and has 12.
	const GoalCounts::Script friends{ FOOD_COUNT, 0.0f, 4.0f };
	GoalCounts::Book         book;
	float                    percent = 0.0f;
	const auto               read = [&](std::uint32_t a_global) { return std::optional{ a_global == FOOD_COUNT ? 4.0f : percent }; };
	const auto               write = [&](std::uint32_t, float a_value) { percent = a_value; };
	const auto               look = [&](std::optional<float> a_want) { (void)book.Look(FOOD_PERCENT, friends, a_want, false, read, write); };

	// Just taken: the host's script shows 0, though 12 of 15 would be 80.
	look(now(0.0f));
	CHECK(percent == 0.0f);
	look(now(86.67f));  // a crop planted: 13 of 15
	CHECK(percent == 86.0f);
	(void)book.PutBack(read, write);  // a save holds the friend's own
	CHECK(percent == 0.0f);
	look(now(86.67f));
	CHECK(percent == 86.0f);
	// The host's job is over: nothing to go by, the friend's own again.
	CHECK(!now(std::nullopt));
	look(std::nullopt);
	CHECK(percent == 0.0f);
}

TEST("settlement goals: a job is told for its own kind alone, and 0 percent is not no job")
{
	CHECK(GoalCounts::JobWord(0.0f) == 1);
	CHECK(GoalCounts::JobWord(-3.0f) == 1);
	CHECK(GoalCounts::JobWord(99.9f) == 100);
	CHECK(GoalCounts::JobWord(100.0f) == Protocol::BenchFigures::MAX_JOB);
	CHECK(GoalCounts::JobWord(250.0f) == Protocol::BenchFigures::MAX_JOB);
	CHECK(GoalCounts::JobWord(std::nanf("")) == 0);

	CHECK(!GoalCounts::JobPercent(std::nullopt, ResourceMirror::kFood));
	for (const auto kind : { ResourceMirror::kFood, ResourceMirror::kWater, ResourceMirror::kPower }) {
		CHECK(GoalCounts::IsJobKind(kind));
		GoalCounts::Jobs jobs;
		jobs.Set(kind, GoalCounts::JobWord(40.0f));
		auto figures = std::optional{ HostHas(SANCTUARY, 3) };
		CHECK(!GoalCounts::JobPercent(figures, kind));
		jobs.PutOn(*figures);
		for (const auto other : { ResourceMirror::kFood, ResourceMirror::kWater, ResourceMirror::kSafety, ResourceMirror::kBeds, ResourceMirror::kPower, ResourceMirror::kPowerNeeded }) {
			CHECK(GoalCounts::JobPercent(figures, other) == (other == kind ? std::optional{ 40.0f } : std::nullopt));
		}
	}
	CHECK(!GoalCounts::IsJobKind(ResourceMirror::kBeds));
	CHECK(!GoalCounts::IsJobKind(ResourceMirror::kSafety));

	// A job's target can come out as the plugin's value by chance; an attack's defense goal keeps the plugin's.
	CHECK(!GoalCounts::FixedTarget(true, true, ResourceMirror::kFood));
	CHECK(GoalCounts::FixedTarget(true, true, ResourceMirror::kSafety));
	CHECK(GoalCounts::FixedTarget(true, false, ResourceMirror::kFood));  // Sanctuary's own food goal
	CHECK(!GoalCounts::FixedTarget(false, false, ResourceMirror::kFood));

	// The water job behind the food job's row: the one started, and of two started the one the host tells.
	CHECK(GoalCounts::Rank(true, false) > GoalCounts::Rank(false, false));
	CHECK(GoalCounts::Rank(true, true) > GoalCounts::Rank(true, false));
	CHECK(GoalCounts::Rank(false, true) == GoalCounts::Rank(false, false));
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

TEST("settlement goals: a player's own beds that come up to the session's count are in their save, though the percent never changed")
{
	// The host has four beds. One friend builds up to four of their own, the other stays at one.
	const auto          figures = std::optional{ HostHas(SANCTUARY, 4) };
	std::array<Game, 2> friends;
	const auto          look = [&] {
		for (auto& game : friends) {
			game.Look(GoalCounts::Count(ResourceMirror::kBeds, figures, true, game.own, Values{}));
		}
	};
	for (auto& game : friends) {
		game.own = 1.0f;
		game.WorkshopEvent();
	}
	look();
	CHECK(friends[0].percent == 80.0f);
	CHECK(friends[1].percent == 80.0f);
	friends[0].own = 4.0f;
	friends[0].WorkshopEvent();
	CHECK(friends[0].percent == 80.0f);  // the script set the very percent on loan
	look();
	CHECK(friends[0].PutBack() == 1u);
	CHECK(friends[1].PutBack() == 1u);
	CHECK(friends[0].percent == 80.0f);  // the fault: 20, which the script never puts right, its count having moved already
	CHECK(friends[1].percent == 20.0f);

	// The same with no look between the script and the save.
	Game game;
	game.own = 1.0f;
	game.WorkshopEvent();
	game.Look(4.0f);
	game.own = 4.0f;
	game.WorkshopEvent();
	CHECK(game.PutBack() == 1u);
	CHECK(game.percent == 80.0f);

	// And when the settlement's figures go.
	game.Look(2.0f);
	CHECK(game.percent == 40.0f);
	game.own = 2.0f;
	game.WorkshopEvent();
	game.Look(std::nullopt);
	CHECK(game.percent == 40.0f);
}

TEST("settlement goals: a percent the script set itself is kept as it was, not worked out again")
{
	// A look falls between the script's percent and its count, and the rating holds a half (a crop's food).
	Game game;
	game.Look(4.0f);
	CHECK(game.percent == 80.0f);
	game.percent = 50.0f;  // 2.5 of 5
	game.Look(4.0f);
	game.count = 2.0f;
	game.Look(4.0f);
	CHECK(game.percent == 80.0f);
	CHECK(game.PutBack() == 1u);
	CHECK(game.percent == 50.0f);

	// A quest that starts at 0% with a count already (the Minutemen's own jobs): no count of its own moved, so 0 it stays.
	Game begun;
	begun.count = 2.0f;
	begun.Look(4.0f);
	CHECK(begun.percent == 80.0f);
	CHECK(begun.PutBack() == 1u);
	CHECK(begun.percent == 0.0f);
}

TEST("settlement goals: a load's own thread puts the percents back before or after a look, never in the middle of one")
{
	Game              game;
	std::future<void> load;
	bool              cameBetween = false;
	const auto        write = [&](std::uint32_t, float a_value) {
		game.percent = a_value;
		load = std::async(std::launch::async, [&] {
			game.PutBack();
			(void)game.book.Lent();
		});
		cameBetween = load.wait_for(200ms) == std::future_status::ready;
	};
	const auto step = game.book.Look(BED_PERCENT, BEDS, 60.0f, false, game.Reads(), write);
	load.get();
	CHECK(step.wrote == 60.0f);
	CHECK(!cameBetween);
	CHECK(game.percent == 0.0f);  // the look first, then the game's own back
	CHECK(game.book.Lent() == 0u);

	// A look that comes once the load has begun reads nothing, and so puts nothing on again.
	const auto none = game.book.Look(BED_PERCENT, BEDS, 60.0f, false, [](std::uint32_t) { return std::optional<float>{}; }, game.Writes());
	CHECK(!none.wrote);
	CHECK(game.percent == 0.0f);
	CHECK(game.book.Lent() == 0u);
}

TEST("settlement goals: a goal whose script names no done stage is left alone")
{
	CHECK(GoalCounts::HasDoneStage(1010));  // Min01's beds
	CHECK(!GoalCounts::HasDoneStage(0));    // what a struct reads for a stage left out
	CHECK(!GoalCounts::HasDoneStage(-1));
	CHECK(!GoalCounts::HasDoneStage(0x1'0000));
}

TEST("settlement goals: running quests without a script never keep a later one from being read")
{
	// As in the game: 76 running quests without a script, and some with one, come before the settlement jobs in its list.
	std::vector<bool> bound(300, true);
	for (std::size_t i = 0; i < 76; ++i) {
		bound[i * 3] = false;
	}
	std::vector<bool> read(bound.size(), false);
	int               looks = 0;
	for (; looks < 10 && !read.back(); ++looks) {
		GoalCounts::NewQuests fresh{ 64 };
		int                   readNow = 0;
		for (std::size_t i = 0; i < bound.size(); ++i) {
			if (read[i] || !fresh.Room()) {
				continue;
			}
			fresh.Read(bound[i]);
			read[i] = bound[i];  // one without a script is asked again at the next look
			readNow += bound[i] ? 1 : 0;
		}
		CHECK(readNow <= 64);
	}
	CHECK(read.back());
	CHECK(looks == 4);  // 224 with a script, 64 a look
}
