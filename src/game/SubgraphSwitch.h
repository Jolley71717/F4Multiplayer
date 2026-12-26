#pragma once

#include <cstdint>

// What the engine's weapon subgraph step (+CB37A0, ID 2230558) made of an actor's switch to a new weapon's animations. Two
// things are open while one is on its way: the request for the subgraph (+CFE630, ID 2231760), and the "not ready" flag (+CFE6D0,
// ID 2231763). Once the subgraph has loaded the step takes the request, then asks the actor whether it can handle an equip now
// (vtable 0xD5, +CD5C10, ID 2231162: its graph's bEquipOk). If not, it sets the flag and returns, and Actor::Update calls it
// again every update until the graph says yes. Only then is the weapon shown and its drawn action played. So a request
// taken with the flag left is a wait of the engine's own, for as long as a rider sits, and no fault.
// Game-free, tested.
namespace SubgraphSwitch
{
	struct Open
	{
		bool requested = false;  // the subgraph is asked for and not taken
		bool retry = false;      // taken, and the graph was not ready for the weapon

		constexpr bool Any() const { return requested || retry; }
	};

	enum class Then
	{
		kNothing,   // none open, or its subgraph still loads
		kFinished,
		kWaits,     // taken, the rest waits for the graph
		kLeftOpen,  // loaded, and the step did not take it
	};

	constexpr Then Judge(const Open& a_before, bool a_loaded, const Open& a_after)
	{
		// The step's own test: loaded, or nothing asked for and the flag set.
		const bool ran = a_loaded || (a_before.retry && !a_before.requested);
		if (!a_before.Any() || !ran) {
			return Then::kNothing;
		}
		return a_after.requested ? Then::kLeftOpen : a_after.retry ? Then::kWaits : Then::kFinished;
	}

	// One actor's wait.
	struct Wait
	{
		std::uint32_t calls = 0;  // the updates it lasts so far
	};

	enum class Say
	{
		kNothing,
		kWaits,  // it began
		kOver,
	};

	// Whether Note has anything to do.
	constexpr bool Concerns(const Wait& a_wait, Then a_then)
	{
		return a_wait.calls != 0 || a_then == Then::kWaits;
	}

	// Once an update. Over also when something else finished it, the next equip's own call of the step say.
	constexpr Say Note(Wait& a_wait, Then a_then, const Open& a_after)
	{
		if (a_then == Then::kWaits) {
			return a_wait.calls++ == 0 ? Say::kWaits : Say::kNothing;
		}
		if (a_wait.calls == 0 || a_after.Any()) {
			return Say::kNothing;
		}
		a_wait = {};
		return Say::kOver;
	}
}
