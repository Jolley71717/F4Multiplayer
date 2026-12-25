// Stages that start a long script of the quest's own (src/game/LongScripts.h): the U.S.S. Constitution's launch. A friend's
// stage that stops the quest under it left the ship at the bank for good.
#include "Test.h"

#include "game/LongScripts.h"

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
