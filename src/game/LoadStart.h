#pragma once

// Our player's queued moves (a load door, a fast travel, a coc), told to the others before the engine makes them: the
// rules and the engine's code they come from are in LoadingNotice.h. A save's load is told from Session::OnBeforeLoad.
namespace LoadStart
{
	// At the plugin's start: the hook on the door's Activate that notes a move it queues (LoadingNotice.h). False when
	// its slot holds something else, left alone then.
	bool Install();

	// On the main thread, in Main::OnIdle right before its call to PositionPlayerJob::Run (TextureWait's hook), every
	// frame: the move the engine makes in that call, if any, is told to the others once (Session::OnLoadStarting), and
	// our player gets off a vertibird first where they are to (Rides::BeforeTravel).
	void BeforeMove();
}
