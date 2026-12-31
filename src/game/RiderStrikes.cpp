#include "game/RiderStrikes.h"

#include "game/HookChain.h"
#include "game/RiderStrike.h"

#include <atomic>
#include <format>
#include <utility>

namespace RiderStrikes
{
	namespace
	{
		// 1.11.240, by Address Library ID (RiderStrike.h: how each was read).
		constexpr REL::ID     TASK_UNPACK{ 2229323 };  // the task queue's unpack (+C4D320): carries out a queued knock-down at +0x819
		constexpr REL::ID     KNOCK{ 2232584 };        // the knock-down (+D46AB0): (AIProcess*, Actor*, const float* place, float magnitude)
		constexpr std::size_t CALL_STUB = 14;          // what a write_call<5> takes of the trampoline

		using KnockFn = void (*)(RE::AIProcess*, RE::Actor*, const float*, float);
		KnockFn originalKnock = nullptr;

		std::atomic<bool>          installed{ false };
		std::atomic<std::uint32_t> knocks{ 0 };
		std::atomic<std::uint32_t> hits{ 0 };
		RiderStrike::Riders        riders;

		// On whichever thread runs the task queue.
		void KnockHook(RE::AIProcess* a_process, RE::Actor* a_actor, const float* a_place, float a_magnitude)
		{
			if (!a_actor || !riders.Has(a_actor->GetFormID())) {
				originalKnock(a_process, a_actor, a_place, a_magnitude);
				return;
			}
			const auto count = knocks.fetch_add(1, std::memory_order_relaxed) + 1;
			if (count <= RiderStrike::LOGGED) {
				REX::INFO("RiderStrikes: {:08X} rides on our own vehicle and isn't knocked down (magnitude {:.1f}){}", a_actor->GetFormID(), a_magnitude,
					count == RiderStrike::LOGGED ? " (the last one logged; vehicles counts them)" : "");
			}
		}
	}

	bool Install()
	{
		if (installed) {
			return true;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("RiderStrikes: no room for the hook ({} bytes free); our own vehicle can knock down a friend who rides on it", trampoline.free_size());
			return false;
		}
		const auto site = HookChain::Site(TASK_UNPACK.id(), RiderStrike::TASK_CALL, KNOCK.address());
		if (!HookChain::Note(HookChain::AtCall(site, KNOCK.address()), "RiderStrikes: the task queue's knock-down")) {
			REX::WARN("RiderStrikes: the task queue doesn't call the knock-down where 1.11.240 does (another plugin's patch?); our own vehicle can knock down a friend who rides on it");
			return false;
		}
		originalKnock = reinterpret_cast<KnockFn>(trampoline.write_call<5>(site, &KnockHook));
		installed = true;
		REX::INFO("RiderStrikes: the task queue's knock-downs (+{:X}+{:X}) leave out a friend who rides on our own vehicle", TASK_UNPACK.offset(), RiderStrike::TASK_CALL);
		return true;
	}

	void Now(std::vector<std::uint32_t> a_figures) { riders.Now(std::move(a_figures)); }

	bool Struck(std::uint32_t a_figure, bool a_byPlayer, std::uint32_t a_weapon, std::uint32_t a_projectile, float a_damage)
	{
		if (!RiderStrike::ByVehicle({ .rider = riders.Has(a_figure), .byPlayer = a_byPlayer, .weapon = a_weapon, .projectile = a_projectile })) {
			return false;
		}
		const auto count = hits.fetch_add(1, std::memory_order_relaxed) + 1;
		if (count <= RiderStrike::LOGGED) {
			REX::INFO("RiderStrikes: our own vehicle's hit on its rider {:08X} (damage {:.1f}) isn't passed on{}", a_figure, a_damage,
				count == RiderStrike::LOGGED ? " (the last one logged; vehicles counts them)" : "");
		}
		return true;
	}

	std::string Describe()
	{
		return std::format("strikes={} knocksLeftOut={} hitsLeftOut={}", installed ? "on" : "off", knocks.load(std::memory_order_relaxed), hits.load(std::memory_order_relaxed));
	}
}
