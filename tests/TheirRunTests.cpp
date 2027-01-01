// A friend's stage whose script starts a job shared by its run waits for that run (src/game/TheirRun.h): Sanctuary's 220
// started The First Step in each game by itself, with its own settlement and raiders.
#include "Test.h"

#include "game/RadiantRules.h"
#include "game/StageTargets.h"
#include "game/TheirRun.h"

#include <algorithm>
#include <array>

namespace
{
	using namespace std::chrono_literals;
	using TheirRun::Clock;
	using TheirRun::Job;
	using TheirRun::Waits;

	const Clock::time_point T0 = Clock::time_point{} + 1h;
	constexpr std::uint32_t FIRST_STEP = 0x0011B36E;
	constexpr std::uint32_t OTHER = 0x000B1F1D;
}

TEST("their run: a stage that starts a shared job waits until the other player's run of it stands here")
{
	Waits waits;
	CHECK(waits.Look(std::array{ Job{ FIRST_STEP } }, T0));
	CHECK(waits.Look(std::array{ Job{ FIRST_STEP, false, true } }, T0 + 1s));   // heard of
	CHECK(waits.Look(std::array{ Job{ FIRST_STEP, false, true } }, T0 + 20s));  // and slow to start
	CHECK(!waits.Look(std::array{ Job{ FIRST_STEP, true, false } }, T0 + 21s));
	// It ended since, and another stage starts it again: waited for anew.
	CHECK(waits.Look(std::array{ Job{ FIRST_STEP } }, T0 + 60s));
}

TEST("their run: one that doesn't come holds a stage for a moment, once")
{
	Waits waits;
	CHECK(waits.Look(std::array{ Job{ FIRST_STEP } }, T0));
	CHECK(waits.Look(std::array{ Job{ FIRST_STEP } }, T0 + TheirRun::COMES_WITHIN - 1s));
	CHECK(!waits.Look(std::array{ Job{ FIRST_STEP } }, T0 + TheirRun::COMES_WITHIN));
	CHECK(!waits.Look(std::array{ Job{ FIRST_STEP } }, T0 + TheirRun::COMES_WITHIN + 1s));
	CHECK(waits.Look(std::array{ Job{ FIRST_STEP }, Job{ OTHER } }, T0 + 30s));  // another job is waited for
	waits.Clear();
	CHECK(waits.Look(std::array{ Job{ FIRST_STEP } }, T0 + 40s));
}

TEST("their run: one heard of that never starts here doesn't hold the stage for good, and a stage that starts none never waits")
{
	Waits waits;
	CHECK(waits.Look(std::array{ Job{ FIRST_STEP, false, true } }, T0));
	CHECK(!waits.Look(std::array{ Job{ FIRST_STEP, false, true } }, T0 + TheirRun::STARTS_WITHIN));
	CHECK(!Waits{}.Look({}, T0));
}

TEST("their run: a run this game only started, as Preston's first scene does, isn't what the stage waits for, and gives way to theirs")
{
	using TheirRun::Stands;
	CHECK(!Stands(false, false, false, false));
	CHECK(!Stands(true, false, false, false));  // started by the scene, no objective shown
	CHECK(!Stands(true, false, false, true));   // theirs has come, ours is being stopped for it
	CHECK(Stands(true, true, false, false));    // theirs, shared, before its 50
	CHECK(Stands(true, true, true, true));      // shared and sent again
	CHECK(Stands(true, false, true, false));    // our player's own job
	CHECK(!Stands(true, false, true, true));    // its stop marks an objective too, while theirs is on its way in
	CHECK(RadiantRules::Replaces(FIRST_STEP, false, false, false));
	CHECK(!RadiantRules::Replaces(FIRST_STEP, false, true, false));
	CHECK(!RadiantRules::Replaces(FIRST_STEP, true, false, false));
}

TEST("their run: Sanctuary's 220 is known to start The First Step, which is shared by its run")
{
	const auto rows = StageTargets::Of(0, 0x05DEE4, 220);
	CHECK(std::ranges::any_of(rows, [](const StageTargets::Row& a_row) { return a_row.toQuest == FIRST_STEP; }));
	CHECK(RadiantRules::ShareOf(0, FIRST_STEP) == RadiantRules::Share::kShared);
}
