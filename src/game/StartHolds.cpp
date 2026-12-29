#include "game/StartHolds.h"

#include "MainThread.h"
#include "game/ConsoleQueue.h"
#include "game/NpcSync.h"
#include "game/SaveGuard.h"
#include "game/StartHold.h"

#include <algorithm>
#include <format>
#include <unordered_map>
#include <utility>
#include <vector>

namespace StartHolds
{
	namespace
	{
		std::unordered_map<std::uint32_t, StartHold::Stillness> still;

		// Actor flags at +2D0 (niFlags), bit 1: its AI runs (Actor::EnableAI sets and clears it).
		constexpr std::uint32_t AI_ON = 1u << 1;

		// Actor::EnableAI (+C76AB0, ID 2229931), what the script's Actor.EnableAI calls: the flag, and its body's speed to none. The
		// second: whether its voice is paused with it.
		void EnableAI(RE::Actor* a_actor, bool a_on)
		{
			static REL::Relocation<void (*)(RE::Actor*, bool, bool)> enable{ REL::ID(2229931) };
			enable(a_actor, a_on, true);
		}

		// Actor::SetGhost (+C5D360, ID 2229669).
		void SetGhost(RE::Actor* a_actor, bool a_on)
		{
			static REL::Relocation<void (*)(RE::Actor*, bool)> setGhost{ REL::ID(2229669) };
			setGhost(a_actor, a_on);
		}

		const RE::ActorValueInfo* Aggression()
		{
			const auto values = RE::ActorValue::GetSingleton();
			return values ? values->aggression : nullptr;
		}

		void Undo(std::uint32_t a_ref, const StartHold::Stillness& a_still)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_ref);
			if (!actor || actor->IsDeleted()) {
				return;
			}
			if (const auto info = Aggression(); info && a_still.aggression != 0.0f) {
				static_cast<RE::ActorValueOwner&>(*actor).ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *info, a_still.aggression);
			}
			if (a_still.ghost) {
				SetGhost(actor, false);
			}
			if (a_still.aiOff) {
				EnableAI(actor, true);
			}
		}

		// The places each quest's story manager nodes name in their own conditions. Gathered once, as first asked.
		std::unordered_map<std::uint32_t, std::vector<const RE::BGSLocation*>> places;
		bool                                                                   gathered = false;

		void Gather()
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (gathered || !handler) {
				return;
			}
			for (const auto node : handler->GetFormArray<RE::BGSStoryManagerQuestNode>()) {
				if (!node) {
					continue;
				}
				for (auto item = node->conditions.head; item; item = item->next) {
					// condition 0: equal to. The place is the first parameter of GetInCurrentLocation, the second of GetEventData (the
					// first says which of the event's things: +5A6830, ID 2204021).
					const auto& data = item->data;
					if (data.valueIsGlobal || data.condition != 0 || data.value != 1.0f || data.aliasParams) {
						continue;
					}
					const auto function = data.functionData.function.get();
					const auto param = function == RE::SCRIPT_OUTPUT::kScript_GetInCurrentLocation ? data.functionData.param[0] :
					                   function == RE::SCRIPT_OUTPUT::kScript_GetEventData         ? data.functionData.param[1] :
					                                                                                 nullptr;
					if (!param) {
						continue;
					}
					// GetEventData's can be a keyword or another form, so it is one of the game's locations or nothing.
					const auto& locations = handler->GetFormArray<RE::BGSLocation>();
					const auto  place = std::ranges::find_if(locations, [&](const RE::BGSLocation* a_location) { return a_location == param; });
					if (place == locations.end()) {
						continue;
					}
					for (const auto quest : node->children) {
						if (quest) {
							places[quest->GetFormID()].push_back(*place);
						}
					}
				}
			}
			gathered = !places.empty();
			REX::INFO("StartHolds: {} quests start at a place their story manager node names", places.size());
		}
	}

	void Still(RE::Actor* a_actor)
	{
		MainThread::Assert("StartHolds::Still");
		if (!a_actor || still.contains(a_actor->GetFormID())) {
			return;
		}
		auto&       owner = static_cast<RE::ActorValueOwner&>(*a_actor);
		const auto  info = Aggression();
		const float aggression = info ? owner.GetActorValue(*info) : StartHold::NOT_HOSTILE;
		const auto  how = StartHold::ToStill((a_actor->niFlags.flags & AI_ON) != 0, a_actor->GetGhost(), aggression);
		still.emplace(a_actor->GetFormID(), how);
		if (how.aggression != 0.0f) {
			owner.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *info, -how.aggression);
		}
		if (a_actor->IsInCombat()) {
			a_actor->StopCombat();
			ConsoleQueue::Run(std::format("{:08X}.stopcombatalarm", a_actor->GetFormID()));
			NpcSync::CountCommands(1);
		}
		if (how.ghost) {
			SetGhost(a_actor, true);
		}
		if (how.aiOff) {
			EnableAI(a_actor, false);
		}
	}

	bool PutBack(std::uint32_t a_ref)
	{
		MainThread::Assert("StartHolds::PutBack");
		const auto it = still.find(a_ref);
		if (it == still.end()) {
			return false;
		}
		const auto how = it->second;
		still.erase(it);
		Undo(a_ref, how);
		return true;
	}

	void PutBackAll()
	{
		MainThread::Assert("StartHolds::PutBackAll");
		for (const auto& [ref, how] : std::exchange(still, {})) {
			Undo(ref, how);
		}
	}

	void        Forget() { still.clear(); }
	bool        IsStill(std::uint32_t a_ref) { return still.contains(a_ref); }
	std::size_t Count() { return still.size(); }

	bool StartsAt(std::uint32_t a_quest, const RE::BGSLocation* a_location)
	{
		Gather();
		const auto it = places.find(a_quest);
		if (it == places.end()) {
			return false;
		}
		int depth = 0;
		for (auto place = a_location; place && depth < 16; place = place->parentLoc, ++depth) {
			if (std::ranges::find(it->second, place) != it->second.end()) {
				return true;
			}
		}
		return false;
	}
}
