#pragma once

#include <functional>
#include <string>

// Every console command the plugin runs goes through here, never straight to RE::Console::ExecuteCommand: one asked for
// while the engine runs its console queue (a console save or load, or an event sink a queued command raised) is held
// until the walk returns, and one asked for off the main thread is handed to it (ConsoleHold.h says why: either crashed
// the game or was lost). This patches the engine (1.11.240, by Address Library ID).
namespace ConsoleQueue
{
	// At plugin load: Main::OnIdle's call of the console queue's walk goes through a hook of ours, once the call is checked
	// to be 1.11.240's. Where it isn't (another version, another plugin's patch), nothing is hooked, logged, and commands go
	// to the engine at once as before. Whether the hook is in.
	bool Install();

	// Queues a_command on the game's console, as typed there: at once, or held until the walk returns, or handed to the
	// main thread. The order of the commands one thread asks for is kept.
	void Run(std::string a_command);

	// Runs a_work on the main thread once every command this thread asked for before it has run: the engine runs a queued
	// command in Main::OnIdle's walk of its console queue (+C34794), after the rest of the frame's work and the frame's game
	// update, never before the code after Run (ConsoleHold.h). For what must stay as it is until a command lands and change
	// right after (a protection lifted for a kill). Dropped, as the held commands are, when a load ends first. Without the
	// hook it runs in the next frame's work, which comes after the walk.
	void AfterLanding(std::function<void()> a_work);

	// F4SE's post-load or new-game message, on any thread, before the after-load work: what a walk still holds from before
	// is dropped when it ends, as it names the world the load replaced.
	void OnLoadEnded();

	// For `net status`: whether the hook is in; how many commands were held in a walk, the walks that held any and the most
	// one walk held; how many were dropped at a load; how many times walks held commands STREAK times in a row; and how
	// many were handed to the main thread.
	[[nodiscard]] std::string Describe();
}
