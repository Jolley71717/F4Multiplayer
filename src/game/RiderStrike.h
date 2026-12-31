#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

// A friend who rides on our own vehicle is run over by it: the mod that moves it looks for whoever is in the vehicle's way, and at
// speed it finds the friend's stand-in on its roof ("struck ... at 7.2 m/s", two games, 2026-12-31). It knocks the stand-in down, and
// from then on the ragdoll says where that is, not we: for 5 to 6 seconds it was up to 2,000 units from its place.
//
// Read in 1.11.240: the mod asks for the knock-down by AIProcess::KnockExplosion (+D35990, ID 2232384), which only queues a task
// (+C467E0, type 10). The task queue's unpack (+C4D320, ID 2229323) carries it out, by its call of +D46AB0 (ID 2232584) at TASK_CALL,
// that function's only caller, on whichever thread runs the queue. So every knock-down of this kind goes through that call, whoever
// asked. RiderStrikes hooks it, and leaves out a rider's. Anybody else is knocked down as before, a friend on foot in our way too.
//
// Kept free of the game so it can be tested; RiderStrikes.cpp puts it to the engine.
namespace RiderStrike
{
	inline constexpr std::size_t   TASK_CALL = 0x819;  // in the unpack: +C4DB39
	inline constexpr std::uint32_t LOGGED = 20;        // of each kind

	// The stand-ins that ride on our own vehicle now, by form. Told each frame on the main thread, asked on any.
	class Riders
	{
	public:
		void Now(std::vector<std::uint32_t> a_figures)
		{
			std::scoped_lock l{ lock };
			figures = std::move(a_figures);
		}

		[[nodiscard]] bool Has(std::uint32_t a_figure) const
		{
			std::scoped_lock l{ lock };
			return a_figure != 0 && std::ranges::find(figures, a_figure) != figures.end();
		}

	private:
		mutable std::mutex         lock;
		std::vector<std::uint32_t> figures;
	};

	// A hit on a stand-in, as the engine tells of it.
	struct Hit
	{
		bool          rider = false;     // it rides on our own vehicle
		bool          byPlayer = false;  // by our own player: the mod strikes in its driver's name
		std::uint32_t weapon = 0;
		std::uint32_t projectile = 0;
	};

	// Whether that is our vehicle's strike, which costs its rider nothing. A shot at them has a weapon, and a projectile.
	// A punch has a weapon too: the engine's weapon hit (+E36AD0, ID 2236845) fills in DefaultUnarmedWeapon (000001F4) for none.
	[[nodiscard]] constexpr bool ByVehicle(const Hit& a_hit) { return a_hit.rider && a_hit.byPlayer && a_hit.weapon == 0 && a_hit.projectile == 0; }
}
