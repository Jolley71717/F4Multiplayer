#pragma once

#include <string>
#include <string_view>

// The dev channel's `bodies` probes (docs/DEV-CHANNEL.md): reverse engineering for sharing a body moved by hand (GitHub
// #661), live while it is dragged and when blasts or bumps throw it. They read the grab, a corpse's bone bodies and its
// saved pose, and try the ways a whole ragdoll can be moved or a bone steered; each answer is also logged. Dev channel
// only: nothing here runs in play unless a dev command started it. Main thread only (the channel runs commands there).
// The game-free half is BodyProbe.h.
namespace BodyProbes
{
	// grab | probe <ref> [bone] | move <ref> <dx> <dy> <dz> [a|b|c] [yaw] | enable <ref> | letgo |
	// drive <ref> <bone|-> vel|to <x> <y> <z> [frames] | drive stop | watch [radius] [seconds] | watch stop
	[[nodiscard]] std::string Command(std::string_view a_args);

	// Every frame (DevCommands::Frame): a drive or a watch a command started, and a corpse `move ... c` left turned off past
	// 10 s turned on again; else nothing.
	void Frame();
}
