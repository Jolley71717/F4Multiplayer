#pragma once

#include <string_view>

// Puts the call guard (common/CallGuard.h) on the mod's calls into Windows' network and timer functions, and logs the
// hooks it finds on them.
namespace CallGuardSetup
{
	// At plugin load, after the ini is read (bCallGuard) and before any network thread starts: the mod's imports of
	// ws2_32 (all), winmm's timer functions and kernel32's clock and Sleep go through the guard. The log says how many,
	// and which of them another module hooks.
	void Install();

	// Logs the hooks on the guarded functions that are new since the last look (a plugin or an overlay may hook them
	// after the mod loaded): at the game's data ready and before each connection. a_when is for the log ("hosting").
	void LookForHooks(std::string_view a_when);
}
