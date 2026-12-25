// How long the scene our player is in keeps its NPCs claimed for us (SceneClaim.h): CLAIM_FOR past the later of entering it
// and the dialogue menu last being up.

#include "Test.h"

#include "game/SceneClaim.h"

using namespace std::chrono_literals;

namespace
{
	constexpr std::uint32_t ARTURO_SCENE = 0x000F1A21;  // a vendor's dialogue scene (any id: the watch keeps ids only)
	constexpr std::uint32_t OTHER_SCENE = 0x00090C1F;
}

TEST("scene claim: a scene keeps its claim while the dialogue menu is up, and CLAIM_FOR after")
{
	SceneClaim::Watch watch;
	const auto        t0 = SceneClaim::Clock::now();
	CHECK(!watch.KeepsClaim(t0));  // no scene
	watch.Frame(ARTURO_SCENE, true, t0);
	CHECK(watch.KeepsClaim(t0));
	watch.Frame(ARTURO_SCENE, true, t0 + 5min);  // a long talk: the menu up all along
	CHECK(watch.KeepsClaim(t0 + 5min));
	// The talk ended by a bare reset: the player left in the scene with no menu (rig, 2026-12-08: 18 minutes).
	watch.Frame(ARTURO_SCENE, false, t0 + 5min + 1s);
	CHECK(watch.KeepsClaim(t0 + 5min + SceneClaim::CLAIM_FOR - 1s));
	watch.Frame(ARTURO_SCENE, false, t0 + 5min + SceneClaim::CLAIM_FOR);
	CHECK(!watch.KeepsClaim(t0 + 5min + SceneClaim::CLAIM_FOR));
	CHECK(watch.FirstCapped(t0 + 5min + SceneClaim::CLAIM_FOR));
	CHECK(!watch.FirstCapped(t0 + 18min));  // said once
	// The menu up again: claimed again, and a later run-out said again.
	watch.Frame(ARTURO_SCENE, true, t0 + 20min);
	CHECK(watch.KeepsClaim(t0 + 20min));
	CHECK(!watch.FirstCapped(t0 + 20min));
	CHECK(watch.FirstCapped(t0 + 20min + SceneClaim::CLAIM_FOR));
}

TEST("scene claim: a new scene starts its own time; leaving the scene ends the claim")
{
	SceneClaim::Watch watch;
	const auto        t0 = SceneClaim::Clock::now();
	watch.Frame(ARTURO_SCENE, false, t0);  // a quest's scene with no menu yet: claimed from its start
	CHECK(watch.KeepsClaim(t0 + 30s));
	watch.Frame(OTHER_SCENE, false, t0 + 2min);
	CHECK(watch.KeepsClaim(t0 + 2min + 30s));
	CHECK(watch.Scene() == OTHER_SCENE);
	watch.Frame(0, false, t0 + 3min);
	CHECK(!watch.KeepsClaim(t0 + 3min));
	CHECK(!watch.FirstCapped(t0 + 10min));  // no scene: nothing capped
}
