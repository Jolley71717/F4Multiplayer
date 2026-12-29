#include "game/PatrolSleep.h"

#include "game/HookChain.h"

#include <atomic>

namespace PatrolSleep
{
	namespace
	{
		constexpr REL::ID     PATROL{ 2211148 };    // +7376E0, the patrol package's update
		constexpr std::size_t ELAPSED_CALL = 0x8A;  // +73776A, in it
		constexpr REL::ID     ELAPSED{ 2231540 };   // +CEFF90, (AIProcess*): seconds since the NPC's last update
		constexpr std::size_t CALL_STUB = 14;       // what a write_call<5> takes of the trampoline

		using ElapsedFn = float (*)(void*);
		ElapsedFn         originalElapsed = nullptr;
		std::atomic<bool> told{ false };

		// On whichever thread updates the NPC. Asleep as the patrol itself asks it (+D54B90, ID 2232886).
		float ElapsedHook(void* a_process)
		{
			const auto seconds = originalElapsed(a_process);
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto walked = Seconds(player && player->sleepSeconds != 0, seconds);
			if (walked != seconds && !told.exchange(true)) {
				REX::INFO("PatrolSleep: the clock is slow, so patrols walk {:.0f} s of {:.0f} in a step of this sleep (said once)", walked, seconds);
			}
			return walked;
		}
	}

	bool Install()
	{
		if (originalElapsed) {
			return true;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("PatrolSleep: no room for the hook ({} bytes free); sleeping with a slowed clock can crash the game, as without the mod", trampoline.free_size());
			return false;
		}
		const auto site = HookChain::Site(PATROL.id(), ELAPSED_CALL, ELAPSED.address());
		const auto found = HookChain::AtCall(site, ELAPSED.address());
		if (!found.Chains()) {
			REX::WARN("PatrolSleep: the patrol's question of the time gone by is not where 1.11.240 has it (another plugin's patch?); sleeping with a slowed clock can crash the game, as without the mod");
			return false;
		}
		HookChain::Note(found, "PatrolSleep: the patrol's question of the time gone by");
		originalElapsed = reinterpret_cast<ElapsedFn>(found.function);  // set before the patch: another thread may be in it
		trampoline.write_call<5>(site, &ElapsedHook);
		REX::INFO("PatrolSleep: a patrol walks at most {:.0f} s in one step of a sleep", MOST_SECONDS);
		return true;
	}
}
