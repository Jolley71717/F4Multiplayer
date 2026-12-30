#pragma once

#include <span>
#include <string>
#include <string_view>

// A TEST BUILD'S ALONE, NEVER RELEASED (branch test/solid-model): one model, hung in the cell's 3D as PlacingPreview hangs one,
// with its own collision left on and put in the cell's physics world, moved along a set path (SolidPath). It shows whether a model
// with no reference can be stood on, walked into, shot, hit, saved over and unloaded. The dev command `solidtest` runs it; without
// that command nothing here does anything. All on the main thread but DropAll.
namespace SolidTest
{
	// solidtest: what stands and where.
	// solidtest show <baseHex | Plugin.esp:hex> [ahead] [up]: that object's model, `ahead` units before our player (600), standing.
	// solidtest line <km/h> <metres> [rise]: there and back; `rise` units higher at the far end.
	// solidtest circle <km/h> <radius in metres>: to the right.
	// solidtest turn <degrees>: the model turned clockwise from the way it goes, for one whose nose isn't along +Y.
	// solidtest park: it stops where it is. solidtest solid on|off: its body in or out of the physics world.
	// solidtest trace <seconds>: a line a frame in the log. solidtest off: it goes.
	std::string Command(std::span<const std::string_view> a_args);

	void Frame();

	// Before a save or a load, which may run on the load's thread: the body out of the world and the model off, nothing freed there.
	void DropAll();

	// After a load, on the main thread.
	void Release();

	void AtExit();
}
