// A copy taken over mid-fight (TakeoverFight.h): its fight started against the foe picked, its regen held until the
// engine has it in combat (or HOLD_MAX).

#include "Test.h"

#include "game/TakeoverFight.h"

using namespace std::chrono_literals;

TEST("takeover fight: a copy taken over mid-fight is one mirrored, alive, its weapon out there or hit by us")
{
	// The raider the joiner took over with its first hit (rig, 2026-12-09).
	CHECK(TakeoverFight::MidFight({ .mirrored = true, .dead = false, .weaponDrawn = false, .foughtByUs = true }));
	CHECK(TakeoverFight::MidFight({ .mirrored = true, .dead = false, .weaponDrawn = true, .foughtByUs = false }));
	// Calm: a talk's takeover, or one walking about.
	CHECK(!TakeoverFight::MidFight({ .mirrored = true, .dead = false, .weaponDrawn = false, .foughtByUs = false }));
	// Never mirrored here (its AI ran all along), or dead.
	CHECK(!TakeoverFight::MidFight({ .mirrored = false, .dead = false, .weaponDrawn = true, .foughtByUs = true }));
	CHECK(!TakeoverFight::MidFight({ .mirrored = true, .dead = true, .weaponDrawn = true, .foughtByUs = true }));
}

TEST("takeover fight: a fight against our player only if we fought it, else against its old runner if near and hostile")
{
	using TakeoverFight::Foe;
	CHECK(TakeoverFight::PickFoe(true, true, true, true) == Foe::kOurPlayer);   // our hit took it over
	CHECK(TakeoverFight::PickFoe(false, true, false, true) == Foe::kNone);      // weapon out only (alert, a standoff): no fight forced on us
	CHECK(TakeoverFight::PickFoe(false, true, false, false) == Foe::kNone);     // a sneak past it stays a sneak
	CHECK(TakeoverFight::PickFoe(false, true, true, true) == Foe::kOldRunner);  // a friend paused mid-fight and handed it over
	CHECK(TakeoverFight::PickFoe(false, false, true, false) == Foe::kNone);     // its old runner far off: not what it fought
	CHECK(TakeoverFight::PickFoe(true, false, true, true) == Foe::kOldRunner);  // our hit, but not hostile to us
	CHECK(TakeoverFight::PickFoe(true, false, false, true) == Foe::kNone);      // a friendly one we hit: its regen held only
	CHECK(TakeoverFight::PickFoe(false, false, false, false) == Foe::kNone);
}

TEST("takeover fight: its regen is held until the engine has it in combat, HOLD_MAX at most")
{
	using TakeoverFight::Hold;
	CHECK(TakeoverFight::Judge(false, 0s) == Hold::kKeep);
	CHECK(TakeoverFight::Judge(false, 7s) == Hold::kKeep);  // the 7 s it regenerated in the rig
	CHECK(TakeoverFight::Judge(true, 1s) == Hold::kJoined);
	CHECK(TakeoverFight::Judge(true, 30s) == Hold::kJoined);
	CHECK(TakeoverFight::Judge(false, TakeoverFight::HOLD_MAX) == Hold::kRanOut);
	CHECK(TakeoverFight::Judge(false, TakeoverFight::HOLD_MAX - 1ms) == Hold::kKeep);
	static_assert(TakeoverFight::PAUSE > 0.0f);  // a pause of 0 clears it (+D0D2B0)
}
