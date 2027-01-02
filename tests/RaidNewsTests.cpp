// What a friend is told of another player's raid, its goals and its end (src/game/RaidNews.h): what the raider's game tells, and what
// the friend's shows of it. The server's part is RaidGoalsTests.cpp.

#include "Test.h"

#include "game/RaidNews.h"

#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	using Protocol::RaidGoal;
	using Protocol::RaidGoals;
	using RaidNews::End;
	using RaidNews::Listener;
	using RaidNews::Now;
	using RaidNews::Stages;

	constexpr std::uint32_t TENPINES = 0x0009B1AC;
	constexpr std::uint32_t WIPE_OUT = 0x0600DB37;
	constexpr std::uint32_t RAIDER = 2;

	const auto T0 = RaidNews::Clock::time_point{} + 1h;

	std::vector<RaidGoal> Goals(std::initializer_list<std::uint16_t> a_indices)
	{
		std::vector<RaidGoal> out;
		for (const auto index : a_indices) {
			out.push_back({ .index = index, .text = "goal " + std::to_string(index) });
		}
		return out;
	}

	Now Raid(std::initializer_list<std::uint16_t> a_goals, Stages a_stages = {}) { return { .bench = TENPINES, .quest = WIPE_OUT, .stages = a_stages, .goals = Goals(a_goals) }; }

	RaidGoals Open(std::initializer_list<std::uint16_t> a_goals) { return { .raider = RAIDER, .bench = TENPINES, .quest = WIPE_OUT, .goals = Goals(a_goals) }; }
	RaidGoals Over(End a_end) { return { .raider = RAIDER, .bench = TENPINES, .quest = WIPE_OUT, .end = a_end }; }

	constexpr auto NOTHING_DONE = [](std::uint32_t) { return Stages{}; };

	// The goals shown, one look a second for a minute ("end" for an end).
	std::vector<std::string> Shown(Listener& a_listener, RaidNews::Clock::time_point a_from)
	{
		std::vector<std::string> out;
		for (int i = 0; i < 60; ++i) {
			if (const auto notice = a_listener.Next(true, a_from + std::chrono::seconds(i))) {
				out.push_back(notice->end == End::kUnderway ? std::to_string(notice->goal.index) : std::string{ RaidNews::Name(notice->end) });
			}
		}
		return out;
	}

	using Texts = std::vector<std::string>;
}

TEST("raid news: won, failed or called off, and won counts first")
{
	CHECK(RaidNews::EndOf({ .won = true }) == End::kWon);
	CHECK(RaidNews::EndOf({ .failed = true }) == End::kFailed);
	CHECK(RaidNews::EndOf({}) == End::kCalledOff);
	CHECK(RaidNews::EndOf({ .won = true, .failed = true }) == End::kWon);  // thrown out after the settlement was taken

	// The stage may be marked and the quest stopped between two looks, or seen by the last look and gone with the quest.
	for (const bool atLast : { false, true }) {
		RaidNews::Teller teller;
		(void)teller.Look({ Raid({ 20 }, { .failed = !atLast }) }, NOTHING_DONE);
		const auto told = teller.Look({}, [&](std::uint32_t a_quest) { return Stages{ .failed = atLast && a_quest == WIPE_OUT }; });
		REQUIRE(told.size() == 1);
		CHECK(told[0].end == End::kFailed);
		CHECK(told[0].bench == TENPINES);
		CHECK(told[0].goals.empty());
		CHECK(teller.Look({}, NOTHING_DONE).empty());  // once
	}
}

TEST("raid news: the raider's game tells what is new, and a load is no end")
{
	RaidNews::Teller teller;
	auto             told = teller.Look({ Raid({ 50, 20 }) }, NOTHING_DONE);
	REQUIRE(told.size() == 1);
	CHECK(told[0].end == End::kUnderway);
	CHECK(told[0].goals == Goals({ 20, 50 }));
	CHECK(teller.Look({ Raid({ 20, 50 }) }, NOTHING_DONE).empty());
	CHECK(teller.Look({ Raid({ 50 }) }, NOTHING_DONE).size() == 1);

	// Another save with the raid in it: told again. One without it: the raid isn't over, it is gone.
	teller.OnGameLoaded();
	CHECK(teller.Look({ Raid({ 50 }) }, NOTHING_DONE).size() == 1);
	teller.OnGameLoaded();
	told = teller.Look({}, [](std::uint32_t) { return Stages{ .won = true }; });
	REQUIRE(told.size() == 1);
	CHECK(told[0].end == End::kForgotten);
}

TEST("raid news: a goal is shown once, and afresh in the next raid")
{
	Listener listener;
	listener.Take(Open({ 20 }), false);
	CHECK((Shown(listener, T0) == Texts{ "20" }));
	listener.Take(Open({ 20, 50 }), false);  // 20 again, as after the raider loads
	CHECK((Shown(listener, T0 + 2min) == Texts{ "50" }));

	// Over, and the same raid at the same settlement again: afresh.
	listener.Take(Over(End::kWon), false);
	listener.Take(Open({ 20 }), false);
	CHECK((Shown(listener, T0 + 4min) == Texts{ "won", "20" }));
}

TEST("raid news: a joiner is shown three goals at most, one after another")
{
	Listener listener;
	listener.Take(Open({ 20, 21, 22, 50, 55 }), true);  // while the world still loads
	CHECK(!listener.Next(false, T0));
	REQUIRE(listener.Next(true, T0).has_value());
	CHECK(!listener.Next(true, T0 + 1s));
	CHECK((Shown(listener, T0 + Listener::APART) == Texts{ "50", "55" }));  // after 22

	// One done while it waits isn't shown any more.
	Listener other;
	other.Take(Open({ 20, 50 }), true);
	other.Take(Open({ 50 }), true);
	CHECK((Shown(other, T0) == Texts{ "50" }));
}

TEST("raid news: no end is told late")
{
	Listener listener;
	listener.Take(Open({ 20 }), false);
	(void)Shown(listener, T0);
	listener.Take(Over(End::kWon), true);  // as our player loads
	CHECK(Shown(listener, T0 + 2min).empty());

	listener.Take(Open({ 20 }), false);
	(void)Shown(listener, T0 + 4min);
	listener.Take(Over(End::kFailed), false);
	listener.OnAway();  // heard, and our player loads before it could be shown
	CHECK(Shown(listener, T0 + 6min).empty());

	listener.Take(Over(End::kWon), false);  // of a raid never heard of
	listener.Take(Open({ 20 }), false);
	listener.Take(Over(End::kForgotten), false);  // the raider left
	CHECK(Shown(listener, T0 + 8min).empty());
}

TEST("raid news: a goal's text is ours, or the raider's cleaned")
{
	CHECK(RaidNews::TextOf("Die Siedler töten", "Kill the settlers") == "Die Siedler töten");
	CHECK(RaidNews::TextOf("<Alias=Workshop> angreifen", "Attack Tenpines Bluff") == "Attack Tenpines Bluff");
	CHECK(RaidNews::TextOf("", "Attack Tenpines Bluff") == "Attack Tenpines Bluff");
	CHECK(RaidNews::TextOf("", "") == "");

	// The raider's text is another game's: no markup, key, format or line break is left of it.
	CHECK(RaidNews::Clean("<font size='90'>A</font>\n&lt;b&gt; $KEY %s\x01") == "font size='90'A/fontlt;bgt; KEY s");
	CHECK(RaidNews::Clean(std::string(300, 'a')).size() == 120u);
}
