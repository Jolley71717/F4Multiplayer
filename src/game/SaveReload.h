#pragma once

#include <string_view>

// Loads a save of our character once more, as the load menu does: for a host who goes back to the save they just loaded
// (SessionBack::LoadAgain), and a friend who takes their own from before a failed mission (WentBack::Offer).
namespace SaveReload
{
	// The game loads it at its own next look at its save tasks. a_name: the file's, with or without ".fos". False: no such
	// save. Main thread.
	[[nodiscard]] bool Queue(std::string_view a_name);
}
