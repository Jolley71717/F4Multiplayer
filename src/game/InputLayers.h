#pragma once

#include "game/InputLayersLayout.h"

#include <cstdint>
#include <functional>

// The one place that reads the game's input enable manager and takes its locks: CommonLibF4's class has its masks and locks
// at the wrong offsets (InputLayersLayout.h).
namespace InputLayers
{
	// Whether the game lets a user event through, by its own check: a forced event is on, else every layer in use must have it
	// on. True when there is no manager yet.
	[[nodiscard]] bool Lets(RE::UserEvents::USER_EVENT_FLAG a_event);

	// The cached and forced masks, read under their lock.
	[[nodiscard]] Masks Read();

	struct Layer
	{
		std::uint32_t index = 0;
		const char*   name = "";     // its debug name; empty: a free slot
		bool          held = false;  // something besides the manager holds it (SneakKey::LayerCounts): only then does it count
		std::uint32_t user = 0;      // the user events it leaves on
		std::uint32_t other = 0;     // the other events it leaves on
	};

	// Every layer, under the lock the game grows and changes them with (a script makes one on the VM's thread). a_look must
	// call nothing of the game's and wait for no other thread. Returns how many there are.
	std::uint32_t Each(const std::function<void(const Layer&)>& a_look);

	// Called at each quest poll: every few seconds, whether what is read here is what the game goes by. One error line if not.
	void CheckDrift();
}
