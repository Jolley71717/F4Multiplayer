#pragma once

// The game's shutdown stage: the one moment it is surely quitting while the world, Steam and the network are all still
// there. The session's last save hangs on it, so it belongs to the mod's core, apart from what else is mended at that
// moment (ExitMusic.h, ExitTexture.h), which may be off in an experimental game version.
namespace ShutdownStage
{
	// Runs a_work on it, once per quit, on the main thread.
	void Install(void (*a_work)());
}
