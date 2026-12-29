// Stages that start a long script of the quest's own (src/game/LongScripts.h): the U.S.S. Constitution's launch. A friend's
// stage that stops the quest under it left the ship at the bank for good.
#include "Test.h"

#include "game/LongScripts.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace
{
	using namespace std::chrono_literals;
	using LongScripts::Waits;
	using File = StageRules::File;
	using Clock = LongScripts::Clock;

	constexpr std::uint32_t CONSTITUTION = 0x022A02;
	constexpr std::uint64_t KEY = 0x022A02'03CFull;
	const Clock::time_point T0 = Clock::time_point{} + 1h;
}

TEST("long scripts: the Constitution's 975 waits for the launch its 950 started, and no other stage does")
{
	const auto row = LongScripts::FindEnd(File::kFallout4, CONSTITUTION, 975);
	REQUIRE(row != nullptr);
	CHECK(row->starts == 950);
	CHECK(row->runs > 48500ms);  // the script's timer and its waits, up to its own 975
	CHECK(LongScripts::FindEnd(File::kFallout4, CONSTITUTION, 960) == nullptr);  // completes the quest, which runs on
	CHECK(LongScripts::FindEnd(File::kCoast, CONSTITUTION, 975) == nullptr);
	CHECK(LongScripts::FindEnd(File::kFallout4, 0x022A00, 975) == nullptr);
}

TEST("long scripts: the wait counts play alone, ends by itself, and is none where the script never started")
{
	const auto& row = *LongScripts::FindEnd(File::kFallout4, CONSTITUTION, 975);
	Waits       waits;
	CHECK(!waits.Look(KEY, row, false, T0));  // the launch never began here: nothing to spoil

	auto at = T0;
	CHECK(waits.Look(KEY, row, true, at));
	for (int i = 0; i < 100; ++i) {  // 50 s of looks
		at += 500ms;
		CHECK(waits.Look(KEY, row, true, at));
	}
	at += 10min;  // a loading screen: a second of it counts, which is all that was left
	CHECK(!waits.Look(KEY, row, true, at));
	CHECK(!waits.Look(KEY, row, true, at + 5s));  // held by a fight just then and asked again: it waited already
	waits.Clear();
	CHECK(waits.Look(KEY, row, true, at + 6s));  // another load's catch-up: it waits anew

	Waits paused;
	at = T0;
	CHECK(paused.Look(KEY, row, true, at));
	CHECK(paused.Look(KEY, row, true, at + 10min));
	paused.Clear();
	CHECK(paused.Look(KEY, row, true, at + 11min));
}

TEST("long scripts: a player caught up to the launch while standing at the landing place isn't killed by it, one who sees it live takes it as the friend does")
{
	const auto row = LongScripts::FindDanger(File::kFallout4, CONSTITUTION, 950);
	REQUIRE(row != nullptr);
	CHECK(row->radius > 3000.0f);  // the script's own reach
	CHECK(LongScripts::InDanger(*row, false, 0x3C, row->x + 2900.0f, row->y, row->z));
	CHECK(!LongScripts::InDanger(*row, true, 0x3C, row->x + 2900.0f, row->y, row->z));
	CHECK(!LongScripts::InDanger(*row, false, 0x3C, 27666.0f, 13259.0f, 1240.0f));  // beside the ship at the bank
	CHECK(!LongScripts::InDanger(*row, false, 0, row->x, row->y, row->z));          // indoors, whatever the numbers
	CHECK(LongScripts::FindDanger(File::kFallout4, CONSTITUTION, 930) == nullptr);
}

namespace
{
	using LongScripts::Landing;
	using LongScripts::LandingFacts;
	using Act = Landing::Act;

	// As the launch script leaves the place for a player it killed.
	constexpr LandingFacts KILLED{ .known = true, .started = true, .broken = true, .fastened = true };

	// Looks every half second for a_for from a_at on; the first that is not nothing, and when.
	std::pair<Act, std::chrono::milliseconds> Watch(Landing& a_landing, const LandingFacts& a_facts, bool a_clear, std::chrono::milliseconds a_for, Clock::time_point& a_at, bool a_paused = false)
	{
		for (auto passed = 0ms; passed < a_for; passed += 500ms) {
			a_at += 500ms;
			if (const auto act = a_landing.Look(a_facts, a_clear, a_paused, a_at); act != Act::kNone) {
				return { act, passed + 500ms };
			}
		}
		return { Act::kNone, a_for };
	}
}

TEST("long scripts: a launch is cut short only as the way that kills leaves it")
{
	const auto but = [](auto a_change) {
		auto facts = KILLED;
		a_change(facts);
		return LongScripts::CutShort(facts);
	};
	CHECK(LongScripts::CutShort(KILLED));
	CHECK(!but([](auto& a) { a.known = false; }));
	CHECK(!but([](auto& a) { a.started = false; }));   // another end of the quest
	CHECK(!but([](auto& a) { a.broken = false; }));    // still in the air, or never flown (975 on the heels of 950)
	CHECK(!but([](auto& a) { a.fastened = false; }));  // the far way, in the 4 s before its ship is in
	CHECK(!but([](auto& a) { a.landed = true; }));     // done already
}

TEST("long scripts: the landed ship comes in once, for a player the launch killed, when they are up and clear")
{
	Landing landing;
	auto    at = T0;
	const auto [act, after] = Watch(landing, KILLED, true, 60s, at);
	CHECK(act == Act::kFinish);
	CHECK(after >= 20s);
	CHECK(after <= 21s);
	auto done = KILLED;
	done.landed = true;
	done.fastened = false;
	CHECK(Watch(landing, done, true, 60s, at).first == Act::kNone);

	// done, and yet it stands so again at the next look: not at once a second time
	Landing again;
	at = T0;
	CHECK(Watch(again, KILLED, true, 60s, at).first == Act::kFinish);
	CHECK(Watch(again, KILLED, true, 19s, at).first == Act::kNone);

	// dead, down or on the deck still: it waits, says so once, and is done as soon as they are away
	Landing waits;
	at = T0;
	CHECK(Watch(waits, KILLED, false, 60s, at).first == Act::kWaits);
	CHECK(Watch(waits, KILLED, false, 60s, at).first == Act::kNone);
	CHECK((Watch(waits, KILLED, true, 60s, at) == std::pair{ Act::kFinish, std::chrono::milliseconds(500) }));
}

TEST("long scripts: a player who left the place in the launch's last seconds has the script's own far way, untouched")
{
	Landing landing;
	auto    at = T0;
	CHECK(Watch(landing, KILLED, true, 9s, at).first == Act::kNone);  // the tower broke, and the script looks again 9 s later
	CHECK(Watch(landing, KILLED, true, 6s, at).first == Act::kNone);  // a game that runs slowly
	auto far = KILLED;
	far.fastened = false;
	CHECK(Watch(landing, far, true, 4s, at).first == Act::kNone);
	far.landed = true;
	CHECK(Watch(landing, far, true, 60s, at).first == Act::kNone);

	// what stood so before counts for nothing the next time
	CHECK(Watch(landing, KILLED, true, 19s, at).first == Act::kNone);
}

TEST("long scripts: the wait for the landed ship counts play alone")
{
	Landing landing;
	auto    at = T0;
	CHECK(Watch(landing, KILLED, true, 10s, at).first == Act::kNone);
	CHECK(Watch(landing, KILLED, true, 60s, at, true).first == Act::kNone);  // a menu
	at += 10min;                                                            // a loading screen
	CHECK(landing.Look(KILLED, true, false, at) == Act::kNone);
	CHECK(Watch(landing, KILLED, true, 8s, at).first == Act::kNone);
	CHECK(Watch(landing, KILLED, true, 3s, at).first == Act::kFinish);
}

TEST("long scripts: what is done for a cut launch is the far way's, and clear of the place is what 950 waits for")
{
	constexpr auto& row = LongScripts::LANDING;
	CHECK(std::ranges::find(row.off, row.fastened) != row.off.end());
	CHECK(std::ranges::find(row.off, row.landed) == row.off.end());
	CHECK(std::ranges::find(row.off, row.broken) == row.off.end());
	const auto end = LongScripts::FindEnd(row.file, row.quest, row.ends);
	REQUIRE(end != nullptr);
	CHECK(end->starts == row.starts);
	const auto danger = LongScripts::FindDanger(row.file, row.quest, row.starts);
	REQUIRE(danger != nullptr);
	CHECK(!LongScripts::ClearOf(*danger, 0x3C, 28500.0f, -1800.0f, 5360.0f));  // up on the tower
	CHECK(LongScripts::ClearOf(*danger, 0x3C, danger->x + 4100.0f, danger->y, danger->z));
	CHECK(LongScripts::ClearOf(*danger, 0, danger->x, danger->y, danger->z));  // indoors
}
