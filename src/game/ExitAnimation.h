#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Two crashes of the game's own as it closes, both in an actor's animation (a player's logs, 0.32.1; the save was made
// first). Read in 1.11.240:
//
// 1. Main::Shutdown (+C31700, ID 2228909) switches the task queue off, so a task runs at once where it is queued. It then
//    deletes VATS and sets its singleton to null, and only later takes the world down. A piece of furniture that goes with
//    somebody in it sends them out (+55F7B0, ID 2202575, by the task +C4CC60, ID 2229314): Actor::StopInteractingQuick
//    starts their animation, and its first movement asks VATS how fast they move (+E5BB10, ID 2237204, by +CABDB0),
//    through null. So the send-out is left out once VATS is gone: the actor goes with the world a moment later, and
//    nobody sees them stand up.
// 2. The game keeps a list of the animation graphs whose ragdolls the next physics step works on (+1320920, ID 2256858,
//    fills it; +131ABB0, ID 2256823, empties it as the step ends). It is a static. A graph listed after the world's last
//    step (the way back to the main menu) is held until the process's exit handlers, which let it go when Havok's memory
//    is freed already, and its destructor (+131B260, ID 2256828) reads its character there. So the list is emptied at the
//    shutdown stage, as a step would have done, with everything the destructor needs still there.
namespace ExitAnimation
{
	// The list (GraphPhysicsStepListener, vtable +262E9F0). F4MPTypes.h has the same layout.
	struct StepList
	{
		void*                 vtable;       // 000
		std::byte             pad008[8];    // 008
		std::uint32_t         count;        // 010: how many of `first` are in use
		std::uint32_t         pad014;       // 014
		std::array<void*, 30> first;        // 018: the first thirty graphs, each held once
		void**                more;         // 108: the rest, a BSTArray
		std::uint32_t         moreRoom;     // 110
		std::uint32_t         pad114;       // 114
		std::uint32_t         moreCount;    // 118
		std::uint32_t         pad11C;       // 11C
		std::uint32_t         lockThread;   // 120: a BSSpinLock
		std::uint32_t         lockCount;    // 124
		std::byte             results[24];  // 128: what a step works out for them, a BSTArray
	};
	static_assert(offsetof(StepList, count) == 0x10);
	static_assert(offsetof(StepList, first) == 0x18);
	static_assert(offsetof(StepList, more) == 0x108);
	static_assert(offsetof(StepList, moreCount) == 0x118);
	static_assert(offsetof(StepList, lockThread) == 0x120);
	static_assert(sizeof(StepList) == 0x140);

	// Takes every graph out of the list, each to be let go of once. All thirty places are looked at, whatever `count` says,
	// as the static's own destructor does (+132EA70, ID 2257008). The rest's array stays allocated for that destructor.
	[[nodiscard]] inline std::vector<void*> TakeAll(StepList& a_list)
	{
		std::vector<void*> graphs;
		for (auto& place : a_list.first) {
			if (const auto graph = std::exchange(place, nullptr)) {
				graphs.push_back(graph);
			}
		}
		a_list.count = 0;
		if (a_list.more) {
			for (auto& place : std::span{ a_list.more, a_list.moreCount }) {
				if (const auto graph = std::exchange(place, nullptr)) {
					graphs.push_back(graph);
				}
			}
			a_list.moreCount = 0;
		}
		return graphs;
	}

	// At plugin load: the send-out's hook, and the list's address. Whether the hook is in.
	bool Install();

	// At the shutdown stage (ShutdownStage.h), on the main thread, once the session has ended: empties the list.
	void AtShutdown();
}
