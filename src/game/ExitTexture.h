#pragma once

// Quitting the game after playing could crash in the game's own exit handlers. The player's 3D takes a handle on a
// texture (the Pip-Boy light's) that the game keeps in a static, let go only by the player's destructor, which never
// runs before the process ends. Main::Shutdown destroys the texture database first, and then the static's own exit
// handler hands the texture back to the database that is gone. A vanilla bug, seen with the plugin loaded: at the
// game's shutdown stage, while the database is still there, the handle is let go as the player's destructor does it,
// and the exit handler finds nothing to give back.
namespace ExitTexture
{
	// At game data ready: resolves the addresses, so nothing is looked up while the game shuts down.
	void Install();

	// At the shutdown stage (ExitMusic::AtShutdown), on the main thread, before Main::Shutdown goes on.
	void AtShutdown();
}
