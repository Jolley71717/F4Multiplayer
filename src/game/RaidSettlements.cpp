#include "game/RaidSettlements.h"

#include "MainThread.h"
#include "game/Papyrus.h"
#include "game/QuestScripts.h"
#include "game/QuestStageLayout.h"
#include "game/RaidHold.h"
#include "game/StageLog.h"

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace RaidSettlements
{
	namespace
	{
		RaidHold::Reading                 reading;
		std::mutex                        heldLock;
		std::unordered_set<std::uint32_t> held;    // the workbenches last found held, for the log (under heldLock)
		std::unordered_set<std::uint32_t> unread;  // raids whose script or workbench couldn't be read, said once

		bool HasStage(const RE::TESQuest& a_quest, std::uint16_t a_stage)
		{
			return std::ranges::any_of(a_quest.stages, [&](const RE::TESQuestStage* a_entry) { return a_entry && QuestStageLayout::Of(a_entry)->data.index == a_stage; });
		}

		// The quests with a raid's two stages: a quest's stages are its plugin's, so this is looked up once.
		const std::vector<RE::TESQuest*>& Candidates()
		{
			static std::vector<RE::TESQuest*> quests;
			if (quests.empty()) {
				if (const auto handler = RE::TESDataHandler::GetSingleton()) {
					for (const auto quest : handler->GetFormArray<RE::TESQuest>()) {
						if (quest && HasStage(*quest, RaidHold::BEGUN) && HasStage(*quest, RaidHold::OVER)) {
							quests.push_back(quest);
						}
					}
				}
			}
			return quests;
		}

		// The raids whose quest runs and isn't over, those not begun yet too. The scripts are asked of a raid's quest alone, and only
		// while it runs, so whatever else runs costs a look at its flags.
		std::vector<RaidHold::Raid> Read()
		{
			std::vector<RaidHold::Raid> out;
			for (const auto quest : Candidates()) {
				RaidHold::Raid raid;
				raid.running = (quest->data.flags & StageLog::QUEST_RUNNING) != 0;
				if (!raid.running || QuestStageLayout::IsStageDone(quest, RaidHold::OVER)) {
					continue;
				}
				raid.begun = QuestStageLayout::IsStageDone(quest, RaidHold::BEGUN);
				const auto script = QuestScripts::ScriptOf(quest, RaidHold::SCRIPT);
				if (!script) {
					continue;  // no raid
				}
				const auto bench = QuestScripts::AliasRefOf(quest, *script, RaidHold::WORKSHOP);
				const auto owned = Papyrus::Variable(*script, RaidHold::WAS_OWNED);
				if (!bench || !owned || !owned->is<bool>()) {
					if (raid.begun && unread.insert(quest->GetFormID()).second) {
						REX::WARN("RaidSettlements: raid {:08X} is underway, but its {} can't be read: the settlement counts as lost", quest->GetFormID(),
							!bench ? "workbench" : "word on who owned it");
					}
					continue;
				}
				raid.bench = bench->GetFormID();
				raid.wasOwned = RE::BSScript::get<bool>(*owned);
				raid.ownedNow = OwnerIsPlayer(bench.get());
				out.push_back(raid);
			}
			return out;
		}
	}

	bool OwnerIsPlayer(RE::TESObjectREFR* a_bench)
	{
		const auto owner = a_bench ? a_bench->GetOwner() : nullptr;
		return owner && (owner->GetFormID() == 0x00000007 || owner->GetFormID() == 0x0001C21C);  // the player's NPC, PlayerFaction
	}

	bool Owns(RE::TESObjectREFR* a_bench)
	{
		const bool owner = OwnerIsPlayer(a_bench);
		if (!a_bench) {
			return owner;
		}
		const auto id = a_bench->GetFormID();
		auto       answer = reading.Owns(owner, id);
		if (!answer && MainThread::IsMain()) {
			Frame();
			answer = reading.Owns(owner, id);
		}
		const bool             owns = answer.value_or(owner);
		const std::scoped_lock l{ heldLock };
		if (owns && !owner) {
			if (held.insert(id).second) {
				REX::INFO("RaidSettlements: our player raids the settlement of workbench {:08X}: it goes on as theirs in the session until the raid is over", id);
			}
		} else if (held.erase(id) > 0) {
			REX::INFO("RaidSettlements: the raid on the settlement of workbench {:08X} is over, or the world is another: it is {}our player's", id, owner ? "" : "no longer ");
		}
		return owns;
	}

	void Frame()
	{
		const auto now = RaidHold::Reading::Clock::now();
		if (reading.Due(now)) {
			reading.Take(Read(), now);
		}
	}

	void OnGameLoaded()
	{
		reading.Clear();
	}
}
