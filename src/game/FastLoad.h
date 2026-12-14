#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

// Loading screens in Fallout 4 load in lockstep with frame presentation, so vsync makes
// them much slower. This turns vsync off while the loading menu is open and restores it after.
// Whether it does is bFastLoading, read as each loading screen opens (the menu can change it).
// Vsync stays off for iFastLoadingSeconds of a screen at most, and comes back sooner when the
// game is stuck under one: the decision is FastLoadCap.h, this is its hands on the renderer.
// Only what it turned off is put back (FastLoadCap::Keeper): vsync found off is left so, and is
// said once in the log when it stays off outside loading screens (an uncapped frame rate makes
// Fallout 4 run fast).
namespace FastLoad
{
	void Install();

	// Once a second, from the frame watch's thread (main.cpp): puts vsync back when a loading screen has
	// been up for its limit, or at once when a_stalled (the frame watch finds no game work running while
	// the game draws). That thread runs whatever the main thread is doing, which a stuck load holds.
	// a_loading: a loading screen is up (Hud::LoadingScreenUp). Then the keeper's watch (FastLoadCap::Keeper).
	void Tick(bool a_stalled, bool a_loading);

	// How long vsync has been off for the loading screen up now (zero: it is on). Any thread.
	[[nodiscard]] std::chrono::steady_clock::duration VsyncOffFor();

	// The renderer's present interval now (0: no vsync) and the screen's refresh rate in Hz (0: unknown). Any thread.
	[[nodiscard]] std::uint32_t PresentInterval();
	[[nodiscard]] std::uint32_t RefreshRate();

	// For the logs and `timescale`: vsync now, and what fast loading found and did.
	[[nodiscard]] std::string Describe();

	// Dev (vsync [0-4]): vsync now and what fast loading did; with a number, sets the renderer's present interval as
	// another mod would (0: no vsync), for the rig's check that fast loading never leaves it off (vsync_other_mod).
	[[nodiscard]] std::string Command(std::string_view a_args);
}
