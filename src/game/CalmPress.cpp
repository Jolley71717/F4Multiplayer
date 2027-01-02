#include "game/CalmPress.h"

#include "game/CalmPressRules.h"
#include "game/EffectWatch.h"
#include "game/HookChain.h"
#include "game/Puppets.h"
#include "game/SaveGuard.h"

#include <atomic>
#include <format>
#include <mutex>

// Who said a combat state, for the log. Declared by hand: Windows.h stays out of the plugin's sources.
extern "C" __declspec(dllimport) unsigned short __stdcall RtlCaptureStackBackTrace(unsigned long a_skip, unsigned long a_count, void** a_frames, unsigned long* a_hash);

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
		// that sender's only caller. On the main thread and on job threads.
		constexpr REL::ID       SAY_COMBAT_STATE{ 2231071 };
		constexpr std::size_t   SEND_CALL = 0x154;
		constexpr REL::ID       SEND_COMBAT_EVENT{ 2201579 };
		constexpr std::size_t   CALL_STUB = 14;  // what a write_call<5> takes of the trampoline
		constexpr std::uint32_t LOGGED = 20;

		using RefPtr = RE::NiPointer<RE::TESObjectREFR>;
		using PostFragmentFn = void (*)(std::uint32_t, std::uint16_t, RefPtr*, RefPtr*);
		using SendCombatEventFn = void (*)(RefPtr*, RefPtr*, std::uint32_t);
		PostFragmentFn    originalPost = nullptr;
		SendCombatEventFn originalSend = nullptr;

		std::atomic<bool>          installed{ false };
		std::atomic<bool>          noted{ false };  // an NPC is in the book: all a combat event costs while none is
		std::atomic<std::uint32_t> presses{ 0 };
		std::atomic<std::uint32_t> kept{ 0 };
		std::atomic<std::uint32_t> saidLater{ 0 };
		std::mutex                 lock;
		CalmPressRules::Book       book;

		std::uintptr_t ControllerOf(const RE::Actor* a_actor) { return a_actor ? reinterpret_cast<std::uintptr_t>(a_actor->combatController) : 0; }

		// The game's code that said the state: the return address in the caller of +CCF470, as +RVA. Only for a logged line.
		std::uintptr_t SaidFrom()
		{
			void* frames[8]{};  // ours first, then +CCF470 itself, then who called it
			const auto seen = RtlCaptureStackBackTrace(0, 8, frames, nullptr);
			const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
			const auto function = SAY_COMBAT_STATE.address();
			for (std::size_t i = 0; i + 1 < seen; ++i) {
				if (reinterpret_cast<std::uintptr_t>(frames[i]) == function + SEND_CALL + 5) {
					return reinterpret_cast<std::uintptr_t>(frames[i + 1]) - base;
				}
			}
			return 0;
		}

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
						book.Press(actor->GetFormID(), controller, CalmPressRules::Clock::now());
						noted = true;
					}
					if (const auto n = presses.fetch_add(1, std::memory_order_relaxed) + 1; n <= LOGGED) {
						REX::INFO("CalmPress: perk {:08X} used on {:08X}, our copy of an NPC in a fight", a_perk, actor->GetFormID());
					}
				}
			}
			originalPost(a_perk, a_fragment, a_target, a_player);
		}

		void SendCombatEventHook(RefPtr* a_actor, RefPtr* a_target, std::uint32_t a_state)
		{
			if (noted.load(std::memory_order_relaxed) && a_actor && *a_actor) {
				if (const auto actor = (*a_actor)->As<RE::Actor>()) {
					bool keeps = false;
					{
						std::scoped_lock l{ lock };
						keeps = book.Keeps(actor->GetFormID(), ControllerOf(actor), a_state, CalmPressRules::Clock::now());
					}
					if (keeps) {
						if (const auto n = kept.fetch_add(1, std::memory_order_relaxed) + 1; n <= LOGGED) {
							REX::INFO("CalmPress: that {:08X} entered combat, said from +{:X} of the fight it was pressed in, is kept from the scripts while our player's effect is on it ({} so far)",
								actor->GetFormID(), SaidFrom(), n);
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

	void EffectBegan(std::uint32_t a_npc, std::uint32_t a_effect)
	{
		if (!noted.load(std::memory_order_relaxed)) {
			return;
		}
		std::scoped_lock l{ lock };
		book.EffectBegan(a_npc, a_effect, CalmPressRules::Clock::now());
	}

	void Frame()
	{
		if (!noted.load(std::memory_order_relaxed)) {
			return;
		}
		std::vector<CalmPressRules::Pressed> pressed;
		{
			std::scoped_lock l{ lock };
			pressed = book.All();
		}
		for (const auto& one : pressed) {
			const auto actor = SaveGuard::LookUp<RE::Actor>(one.npc);
			const bool here = actor && !actor->IsDeleted() && !actor->IsDead(false);
			bool       say = false;
			{
				const CalmPressRules::Facts facts{ .controller = here ? ControllerOf(actor) : 0, .effectOn = here && EffectWatch::AnyOn(actor, one.effects) };
				std::scoped_lock            l{ lock };
				say = book.Settle(one.npc, facts, CalmPressRules::Clock::now());
			}
			if (say) {
				RefPtr self{ actor };
				RefPtr target{ actor->currentCombatTarget.get().get() };
				originalSend(&self, &target, CalmPressRules::ENTERED);
				if (const auto n = saidLater.fetch_add(1, std::memory_order_relaxed) + 1; n <= LOGGED) {
					REX::INFO("CalmPress: that {:08X} entered combat is said now: our player's effect on it is over and its fight is not ({} so far)", one.npc, n);
				}
			}
		}
		std::scoped_lock l{ lock };
		noted = !book.Empty();
	}

	void Reset()
	{
		std::scoped_lock l{ lock };
		book = {};
		noted = false;
	}

	std::string Describe()
	{
		return std::format("calmGuard={} calmPresses={} combatWordsKept={} saidLater={}", installed ? "on" : "off", presses.load(std::memory_order_relaxed),
			kept.load(std::memory_order_relaxed), saidLater.load(std::memory_order_relaxed));
	}
}
