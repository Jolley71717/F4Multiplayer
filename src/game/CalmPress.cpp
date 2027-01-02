#include "game/CalmPress.h"

#include "game/CalmPressRules.h"
#include "game/HookChain.h"
#include "game/Puppets.h"

#include <atomic>
#include <format>
#include <mutex>

namespace CalmPress
{
	namespace
	{
		// 1.11.240, by Address Library ID.
		// The pressed option of a perk's "add activate choice" entry (+82A760, ID 2214829, ActivateChoiceListener's slot 3)
		// posts the perk's script fragment at +0x12A (+52DC00, ID 2201677): (the perk's form ID, the fragment's number, the
		// target, our player). The options that are only shown don't come by here, and the script runs later.
		constexpr REL::ID     RUN_CHOICE{ 2214829 };
		constexpr std::size_t FRAGMENT_CALL = 0x12A;
		constexpr REL::ID     POST_FRAGMENT{ 2201677 };
		// Every word of an actor's combat state goes through one function (+CCF470, ID 2231071): it raises the NPC's
		// confidence and sends the event at +0x154 (+52BF90, ID 2201579): (the actor, its combat target, the state). It is
		// that sender's only caller.
		constexpr REL::ID     SAY_COMBAT_STATE{ 2231071 };
		constexpr std::size_t SEND_CALL = 0x154;
		constexpr REL::ID     SEND_COMBAT_EVENT{ 2201579 };
		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline
		constexpr std::uint32_t LOGGED = 20;

		using RefPtr = RE::NiPointer<RE::TESObjectREFR>;
		using PostFragmentFn = void (*)(std::uint32_t, std::uint16_t, RefPtr*, RefPtr*);
		using SendCombatEventFn = void (*)(RefPtr*, RefPtr*, std::uint32_t);
		PostFragmentFn    originalPost = nullptr;
		SendCombatEventFn originalSend = nullptr;

		std::atomic<bool>          installed{ false };
		std::atomic<std::uint32_t> presses{ 0 };
		std::atomic<std::uint32_t> kept{ 0 };
		std::mutex                 lock;  // the event is sent on job threads too
		CalmPressRules::Book       book;

		std::uintptr_t ControllerOf(const RE::Actor* a_actor) { return reinterpret_cast<std::uintptr_t>(a_actor->combatController); }

		void PostFragmentHook(std::uint32_t a_perk, std::uint16_t a_fragment, RefPtr* a_target, RefPtr* a_player)
		{
			const auto actor = a_target && *a_target ? (*a_target)->As<RE::Actor>() : nullptr;
			if (actor) {
				const auto                   controller = ControllerOf(actor);
				const CalmPressRules::Target target{
					.npc = !actor->IsPlayerRef(),
					.copy = Puppets::IsRegistered(actor) && !Puppets::IsPuppet(actor),
					.fighting = controller != 0,
				};
				if (CalmPressRules::Notes(target)) {
					{
						std::scoped_lock l{ lock };
						book.Pressed(actor->GetFormID(), controller, CalmPressRules::Clock::now());
					}
					if (const auto n = presses.fetch_add(1, std::memory_order_relaxed) + 1; n <= LOGGED) {
						REX::INFO("CalmPress: perk {:08X} used on {:08X}, our copy of an NPC in a fight: that it entered this fight is not said again", a_perk, actor->GetFormID());
					}
				}
			}
			originalPost(a_perk, a_fragment, a_target, a_player);
		}

		void SendCombatEventHook(RefPtr* a_actor, RefPtr* a_target, std::uint32_t a_state)
		{
			// Before any press there is nothing to look up.
			if (presses.load(std::memory_order_relaxed) != 0 && a_actor && *a_actor) {
				if (const auto actor = (*a_actor)->As<RE::Actor>()) {
					bool repeats = false;
					{
						std::scoped_lock l{ lock };
						repeats = book.Repeats(actor->GetFormID(), ControllerOf(actor), a_state, CalmPressRules::Clock::now());
					}
					if (repeats) {
						if (const auto n = kept.fetch_add(1, std::memory_order_relaxed) + 1; n <= LOGGED) {
							REX::INFO("CalmPress: {:08X} entered combat, said of the fight it was pressed in: kept from the scripts ({} so far)", actor->GetFormID(), n);
						}
						return;
					}
				}
			}
			originalSend(a_actor, a_target, a_state);
		}
	}

	bool Install()
	{
		if (installed) {
			return true;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < 2 * CALL_STUB) {
			REX::WARN("CalmPress: no room for the hooks ({} bytes free); a calming perk on an NPC a friend's game runs can end at once", trampoline.free_size());
			return false;
		}
		const auto press = HookChain::Site(RUN_CHOICE.id(), FRAGMENT_CALL, POST_FRAGMENT.address());
		const auto send = HookChain::Site(SAY_COMBAT_STATE.id(), SEND_CALL, SEND_COMBAT_EVENT.address());
		const bool pressFound = HookChain::Note(HookChain::AtCall(press, POST_FRAGMENT.address()), "CalmPress: a pressed perk option's script");
		const bool sendFound = HookChain::Note(HookChain::AtCall(send, SEND_COMBAT_EVENT.address()), "CalmPress: the combat event's send");
		if (!pressFound || !sendFound) {
			REX::WARN("CalmPress: the game's calls are not where 1.11.240 has them (another plugin's patch?); left as they are");
			return false;
		}
		originalPost = reinterpret_cast<PostFragmentFn>(trampoline.write_call<5>(press, &PostFragmentHook));
		originalSend = reinterpret_cast<SendCombatEventFn>(trampoline.write_call<5>(send, &SendCombatEventHook));
		installed = true;
		REX::INFO("CalmPress: a perk's option pressed (+{:X}+{:X}) and the combat event's send (+{:X}+{:X}) hooked", RUN_CHOICE.offset(), FRAGMENT_CALL,
			SAY_COMBAT_STATE.offset(), SEND_CALL);
		return true;
	}

	std::string Describe()
	{
		return std::format("calmGuard={} calmPresses={} combatRepeatsKept={}", installed ? "on" : "off", presses.load(std::memory_order_relaxed),
			kept.load(std::memory_order_relaxed));
	}
}
