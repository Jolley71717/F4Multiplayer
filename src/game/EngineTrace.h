#pragma once

#include <string>
#include <string_view>

// The plugin's side of the engine trace (src/trace, docs/ENGINE-TRACE.md): its host (stub memory near the game's code,
// the plugin's log and the CSV beside it), the rig's sEngineTrace key, the dev channel's `enginetrace` and the players
// filter's list. Nothing of the trace itself is here, so the trace can leave as a plugin of its own and this file go.
namespace EngineTrace
{
	// At plugin load, on the main thread: the trace gets its host. sEngineTrace (honoured only with bDevChannel) puts its
	// probes in at the first frame.
	void Install();

	// Each frame, on the main thread.
	void Frame();

	// The dev channel's `enginetrace ...`: the trace's own control language (Trace::Command).
	std::string Command(std::string_view a_args);
}
