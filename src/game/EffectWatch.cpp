#include "game/EffectWatch.h"

#include "game/LinkedTargets.h"
#include "game/Puppets.h"
#include "game/SaveGuard.h"

#include <mutex>

namespace EffectWatch
{
	namespace
	{
		constexpr std::size_t MAX_INBOX = 256;  // a frame's worth: a shotgun's enchanted pellets on a crowd
		constexpr std::size_t MAX_CHAIN = 32;   // actors followed down one terminal link chain (a wall of turrets)

		// What a terminal's link keywords lead to that its menu and holotapes command (shut down, turn on, turn to the
		// player's side, frenzy, sabotage): LinkTerminalTurret, LinkTerminalProtectron, LinkTerminalAssaultron, in
		// Fallout4.esm. Each is a chain: the terminal links the first, it the next.
		constexpr std::uint32_t TERMINAL_ACTOR_LINKS[] = { 0x000F9E1A, 0x000F9E1B, 0x0014EEEE };

		std::mutex                 inboxLock;
		std::vector<std::uint32_t> activatedInbox;
		std::vector<Began>         beganInbox;
		std::vector<std::uint32_t> terminalInbox;  // terminals our player used
		std::uint32_t              activations = 0;
		std::uint32_t              effects = 0;
		std::uint32_t              overflow = 0;
		std::uint32_t              terminalActors = 0;  // turrets and robots touched through a terminal our player used

		// An NPC: an actor that is not our player and not a friend's stand-in (whose effects are their game's).
		RE::Actor* NpcOf(RE::TESObjectREFR* a_ref)
		{
			const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
			return actor && !actor->IsPlayerRef() && !Puppets::IsPuppet(actor) ? actor : nullptr;
		}

		class ActivateWatcher :
			public RE::BSTEventSink<RE::TESActivateEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent& a_event, RE::BSTEventSource<RE::TESActivateEvent>*) override
			{
				const auto by = a_event.actionRef.get();
				if (!by || !by->IsPlayerRef()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto target = a_event.objectActivated.get();
				if (const auto base = target ? target->GetObjectReference() : nullptr; base && base->Is(RE::ENUM_FORM_ID::kTERM)) {
					std::scoped_lock l{ inboxLock };
					if (terminalInbox.size() < MAX_INBOX) {
						terminalInbox.push_back(target->GetFormID());
					}
					return RE::BSEventNotifyControl::kContinue;
				}
				if (const auto npc = NpcOf(target); npc && !npc->IsDead(false)) {
					std::scoped_lock l{ inboxLock };
					if (activatedInbox.size() < MAX_INBOX) {
						activatedInbox.push_back(npc->GetFormID());
					} else {
						++overflow;
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class EffectApplyWatcher :
			public RE::BSTEventSink<RE::TESMagicEffectApplyEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent& a_event, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
			{
				const auto npc = NpcOf(a_event.target.get());
				if (!npc || a_event.magicEffectFormID == 0) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto caster = a_event.caster.get();
				const auto who = !caster || caster == npc ? EffectHold::Caster::kItself :
				                 caster->IsPlayerRef()          ? EffectHold::Caster::kOurPlayer :
				                                                  EffectHold::Caster::kOther;
				if (who == EffectHold::Caster::kOther) {
					return RE::BSEventNotifyControl::kContinue;
				}
				std::scoped_lock l{ inboxLock };
				if (beganInbox.size() < MAX_INBOX) {
					beganInbox.push_back({ npc->GetFormID(), a_event.magicEffectFormID, who });
				} else {
					++overflow;
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		ActivateWatcher    activateWatcher;
		EffectApplyWatcher effectWatcher;
	}

	void Install()
	{
		if (const auto source = RE::TESActivateEvent::GetEventSource()) {
			source->RegisterSink(&activateWatcher);
		}
		if (const auto source = RE::TESMagicEffectApplyEvent::GetEventSource()) {
			source->RegisterSink(&effectWatcher);
			REX::INFO("EffectWatch: watching effects begun on NPCs");
		} else {
			REX::ERROR("EffectWatch: magic effect event source unavailable; an effect our player puts on an NPC holds only while the touch does");
		}
	}

	void Take(std::vector<std::uint32_t>& a_activated, std::vector<Began>& a_began)
	{
		std::vector<std::uint32_t> terminals;
		{
			std::scoped_lock l{ inboxLock };
			activations += static_cast<std::uint32_t>(activatedInbox.size());
			effects += static_cast<std::uint32_t>(beganInbox.size());
			a_activated.swap(activatedInbox);
			a_began.swap(beganInbox);
			terminals.swap(terminalInbox);
			activatedInbox.clear();
			beganInbox.clear();
		}
		// A terminal's turrets and robots: touched by our player's use of it (main thread: the links are read here).
		for (const auto id : terminals) {
			const auto terminal = SaveGuard::LookUp<RE::TESObjectREFR>(id);
			if (!terminal) {
				continue;
			}
			for (const auto keyword : TERMINAL_ACTOR_LINKS) {
				const RE::TESObjectREFR* at = terminal;
				for (std::size_t i = 0; i < MAX_CHAIN && at; ++i) {
					const auto next = LinkedTargets::Under(*at, keyword);
					if (!next || next == terminal || next == at) {
						break;
					}
					if (const auto npc = NpcOf(next); npc && !npc->IsDead(false) && !std::ranges::contains(a_activated, npc->GetFormID())) {
						a_activated.push_back(npc->GetFormID());
						++terminalActors;
					}
					at = next;
				}
			}
		}
	}

	bool AnyOn(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_effects)
	{
		if (!a_actor || a_effects.empty()) {
			return false;
		}
		const auto list = a_actor->GetActiveEffectList();
		if (!list) {
			return false;
		}
		using Flags = RE::ActiveEffect::Flags;
		for (const auto& entry : list->data) {
			const auto effect = entry.get();
			if (!effect || !effect->effect || !effect->effect->effectSetting) {
				continue;
			}
			if (effect->flags.any(Flags::kInactive, Flags::kDispelled, Flags::kWornOff)) {
				continue;
			}
			if (std::ranges::contains(a_effects, effect->effect->effectSetting->GetFormID())) {
				return true;
			}
		}
		return false;
	}

	std::uint32_t Activations()
	{
		std::scoped_lock l{ inboxLock };
		return activations;
	}

	std::uint32_t Effects()
	{
		std::scoped_lock l{ inboxLock };
		return effects;
	}

	std::uint32_t Overflow()
	{
		std::scoped_lock l{ inboxLock };
		return overflow;
	}

	std::uint32_t TerminalActors()
	{
		return terminalActors;  // main thread only (Take)
	}
}
