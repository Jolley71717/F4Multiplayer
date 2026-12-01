#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace RE
{
	class Actor;
}

// Dev (`legsprobe`, off until started): for a few chosen actors (our own player and friends' stand-ins), every animation
// event sent to its graph and whether the graph took it, every event its graph sent back out to it, and every change of
// its locomotion and sync variables (GraphProbeRules::VARS), stamped and kept until stopped, then written to a CSV file.
// The rig compares the rows of our player's graph while it backpedals in third person with a stand-in's (GraphChannels.h:
// what sends a human graph's moveBackward is not read).
//
// The events are caught in the watched actors' classes' graph-holder and graph-event-sink vtables (slot 1 of each:
// IAnimationGraphManagerHolder::NotifyAnimationGraphImpl, through which every event sent to an actor's graph goes, and
// BSTEventSink<BSAnimationGraphEvent>::ProcessEvent), patched once a class is first watched and left in after. Those run
// on any thread (the main one, the animation jobs'): a hook reads only its own atomics to tell a watched actor from the
// rest, and keeps its row under the probe's own lock, which guards nothing but the rows and is never held while the
// engine runs.
namespace GraphProbe
{
	struct Who
	{
		RE::Actor*  actor = nullptr;
		std::string label;  // its name in the rows: "me", "p<friend id>", or its form id
	};

	// Starts watching a_who (up to MAX_WATCHED, the first ones), dropping the rows of a run before. Main thread. What it
	// watches, or why nothing.
	inline constexpr std::size_t MAX_WATCHED = 4;
	[[nodiscard]] std::string Start(const std::vector<Who>& a_who);

	// Stops, and writes the rows kept to a_path (ms,who,kind,name,value,taken,thread). Main thread.
	[[nodiscard]] std::string Stop(const std::filesystem::path& a_path);

	// A row of the rig's own (kind mark), to tell its takes apart in the rows. Main thread.
	[[nodiscard]] std::string Mark(std::string_view a_text);

	// Each frame, main thread: while it runs, the watched graphs' variables read, and a row for each that changed.
	void Frame();

	// Whether it runs, what it watches, its rows and the rows it had no room for.
	[[nodiscard]] std::string Status();

	// The watched graphs' variables (GraphProbeRules::VARS, and a_extra by name): which each has, and the ones one has and
	// another lacks. Main thread.
	[[nodiscard]] std::string Variables(const std::vector<std::string>& a_extra);
}
