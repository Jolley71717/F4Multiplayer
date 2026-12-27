#pragma once

#include <string>
#include <string_view>

// A TEST, dev channel only, on a branch of its own that is never merged or released: can a bare model with a collision body of
// its own, and no reference behind it, stand in the world, move, be stood on, be hit, and be taken off again?
//
// One model at a time: a private copy with its collision left on, hung in the cell's 3D as PlacingPreview hangs a held piece, its
// body added to the cell's physics and made keyframed. Each frame only the node is placed; the engine gives the body the speed
// that takes it there. It moves on a set path (SolidPath), and each frame's facts go to the log. Main thread only, except DropAll.
namespace SolidModel
{
	// put <form|plugin:form> [ahead]: parked ahead of our player, turned as they look. line <km/h> <length>, circle <km/h>
	// <radius>: from where it stands. stop: where it is now. off. watch on|off: a log line each frame. (nothing): how it is.
	std::string Command(std::string_view a_args);

	void Frame();
	void DropAll();  // before a load: out of the physics and off the cell's 3D. A save leaves it where it is, with whoever stands on it
	void Release();  // after a load, or at a session's end: gone
	void AtExit();
}
