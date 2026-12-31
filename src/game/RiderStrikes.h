#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Our own vehicle doesn't run over the friend who rides on it (RiderStrike.h says why and how it was read). This patches the engine
// (1.11.240, by Address Library ID).
namespace RiderStrikes
{
	// At plugin load: the task queue's knock-down goes through a hook of ours, once the call is checked to be 1.11.240's. Where it isn't
	// (another version, another plugin's patch), nothing is hooked, logged. Whether the hook is in.
	bool Install();

	// The stand-ins on our own vehicle now, by form: each frame, and none as the session or the world ends. Main thread.
	void Now(std::vector<std::uint32_t> a_figures);

	// Whether a hit on a stand-in is our vehicle's strike at its rider, which is kept from their game. Counted. Any thread.
	[[nodiscard]] bool Struck(std::uint32_t a_figure, bool a_byPlayer, std::uint32_t a_weapon, std::uint32_t a_projectile, float a_damage);

	// Dev (vehicles): whether the hook is in, and what was left out.
	[[nodiscard]] std::string Describe();
}
