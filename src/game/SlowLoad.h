#pragma once

#include <chrono>
#include <string_view>

#include "game/FastLoadCap.h"

// A log line for each loading screen up for more than 10 s (SlowLoadRules.h says what it holds and why), and a short
// follow-up on the first frame of game work after it. Logging only. Fed by fast loading's menu events and vsync changes
// (FastLoad.cpp), the save's messages (AutoSave.cpp) and the frame (main.cpp).
namespace SlowLoad
{
	// The loading screen's open and close events (FastLoad's sink, the UI's thread). a_fastLoading: bFastLoading as it opened.
	void Opened(bool a_fastLoading);
	void Closed();

	// Fast loading turned vsync off for the screen (a_ours), or found it off already; or put back what it had turned off
	// (a_why: the restoring change). Under fast loading's lock: any thread.
	void VsyncOff(bool a_ours);
	void VsyncBack(FastLoadCap::Change a_why);

	// A save was written (its "Save: ... written" line). a_label: AutoSaveRules::Label's.
	void SaveWritten(std::string_view a_label, long long a_ms);

	// Main thread, each frame of game work: whether we host or are joined (read as the next screen opens).
	void NoteRole(bool a_hosting, bool a_joined);

	// Main thread: a frame of game work ran from a_began to now.
	void FrameWorked(std::chrono::steady_clock::time_point a_began);
}
