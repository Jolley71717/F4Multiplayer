#include "game/EffectWatch.h"

#include "game/Puppets.h"

#include <mutex>

namespace EffectWatch
{
	namespace
	{
		constexpr std::size_t MAX_INBOX = 256;  // a frame's worth: a shotgun's enchanted pellets on a crowd

		std::mutex                 inboxLock;
		std::vector<std::uint32_t> activatedInbox;
		std::vector<Began>         beganInbox;
		std::uint32_t              activations = 0;
		std::uint32_t              effects = 0;
		std::uint32_t              overflow = 0;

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
				if (const auto npc = NpcOf(a_event.objectActivated.get()); npc && !npc->IsDead(false)) {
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
		std::scoped_lock l{ inboxLock };
		activations += static_cast<std::uint32_t>(activatedInbox.size());
		effects += static_cast<std::uint32_t>(beganInbox.size());
		a_activated.swap(activatedInbox);
		a_began.swap(beganInbox);
		activatedInbox.clear();
		beganInbox.clear();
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
}
