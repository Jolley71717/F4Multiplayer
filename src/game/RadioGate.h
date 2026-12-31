#pragma once

#include <chrono>
#include <mutex>

// What we know of the radio is used from two sides: our own frame's work on the main thread, and the game's update of a scene's
// radio actions (RadioHold's wrapped StartAction and UpdateAction), which the game runs as one of its frame's jobs, on whichever
// thread takes it, and on the main thread itself only while a menu is open. One lock for all of it, so both see the same.
namespace RadioGate
{
	using Lock = std::unique_lock<std::recursive_timed_mutex>;

	// How long the game's side waits for ours: never for good, whatever the game itself waits for meanwhile.
	constexpr auto LONGEST_WAIT = std::chrono::milliseconds(50);

	inline std::recursive_timed_mutex& Mutex()
	{
		static std::recursive_timed_mutex mutex;
		return mutex;
	}

	// Our own work.
	[[nodiscard]] inline Lock Enter()
	{
		return Lock{ Mutex() };
	}

	// The game's side. Not owned: it took too long.
	[[nodiscard]] inline Lock TryEnter()
	{
		return Lock{ Mutex(), LONGEST_WAIT };
	}
}
