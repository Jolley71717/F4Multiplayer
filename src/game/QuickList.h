#pragma once

#include <cstdint>

// The quick list: what a container holds, drawn beside the crosshair as our player looks at it.
namespace QuickList
{
	// Main thread. The container it shows; 0: none, or a list of something else than what lies in a container (a companion, a
	// power armor frame, a workbench), or a locked one.
	[[nodiscard]] std::uint32_t Container();
}
