#include "game/RaidSettlements.h"

#include "MainThread.h"
#include "game/NpcSync.h"
#include "game/Papyrus.h"
#include "game/QuestActors.h"
#include "game/QuestScripts.h"
#include "game/QuestStageLayout.h"
#include "game/RaidDeaths.h"
#include "game/RaidHold.h"
#include "game/SaveGuard.h"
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

		std::mutex                 recordLock;  // the save's callbacks may come on another thread
		RaidDeaths::Record         record;
		std::vector<std::uint32_t> fallen;  // NoteDeath's, not looked at yet
		constexpr std::size_t      MAX_FALLEN = 1024;
		constexpr std::uint32_t    WORKSHOP_ITEM_KEYWORD = 0x00054BA6;  // links all that is a workshop's to its workbench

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

		// The settlers a raid is about: the actors linked to the workbench as its workshop's, and those in the quest's aliases who
		// are at the settlement. A plugin's references alone (RaidDeaths): the raid's own gang and hired hands are made as it runs.
		std::vector<std::uint32_t> SettlersOf(RE::TESQuest& a_quest, RE::TESObjectREFR& a_bench)
		{
			std::vector<std::uint32_t> out;
			const auto                 add = [&](RE::TESObjectREFR* a_ref) {
				if (a_ref && !a_ref->IsPlayerRef() && !a_ref->IsDeleted() && a_ref->As<RE::Actor>() && Protocol::IsShareableRef(a_ref->GetFormID())) {
					out.push_back(a_ref->GetFormID());
				}
			};
			if (const auto children = a_bench.extraList ? a_bench.extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr) {
				for (const auto& child : children->linkedChildren) {
					if (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD) {
						add(child.REFR.get().get());
					}
				}
			}
			const auto place = a_bench.GetCurrentLocation();
			for (const auto alias : a_quest.aliases) {
				const char* type = alias && alias->fillType != QuestActors::FILL_CREATED ? alias->QType().c_str() : nullptr;
				if (!type || std::string_view{ type } != RE::BGSRefAlias::TYPE) {
					continue;
				}
				const auto ref = a_quest.GetAliasedRef(alias->aliasID).get();
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (actor && place && actor->GetCurrentLocation() == place && !NpcSync::IsOurCompanion(actor)) {
					add(actor);
				}
			}
			return out;
		}

		// The raids whose quest runs and isn't over, those not begun yet too. The scripts are asked of a raid's quest alone, and only
		// while it runs, so whatever else runs costs a look at its flags.
		// a_seen: the settlers of each raid begun, and of one agreed whose workbench is loaded here: the shot that begins it may kill.
		std::vector<RaidHold::Raid> Read(std::vector<RaidDeaths::Seen>& a_seen)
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
				if (bench && (raid.begun || bench->Get3D())) {
					a_seen.push_back({ bench->GetFormID(), SettlersOf(*quest, *bench) });
				}
				if (!bench || !owned || !owned->is<bool>()) {
					if (raid.begun && unread.insert(quest->GetFormID()).second) {
						REX::WARN("RaidSettlements: raid {:08X} is underway, but its {} can't be read: the settlement counts as lost", quest->GetFormID(),
							!bench ? "workbench" : "word on who owned it");
					}
					continue;
				}
				raid.quest = quest->GetFormID();
				raid.bench = bench->GetFormID();
				raid.wasOwned = RE::BSScript::get<bool>(*owned);
				raid.ownedNow = OwnerIsPlayer(bench.get());
				out.push_back(raid);
			}
			return out;
		}

		bool AnyFallen()
		{
			const std::scoped_lock l{ recordLock };
			return !fallen.empty();
		}

		// One of our raids' dead that stands here again: raised, or its place was reset.
		bool Stands(std::uint32_t a_id)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_id);
			return actor && !actor->IsDeleted() && actor->Get3D() && !actor->IsDead(false);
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

	bool Underway(std::uint32_t a_quest)
	{
		return reading.Underway(a_quest, RaidHold::Reading::Clock::now());
	}

	std::optional<std::vector<RaidHold::Raid>> Raids()
	{
		return reading.All();
	}

	void Frame()
	{
		const auto now = RaidHold::Reading::Clock::now();
		if (!reading.Due(now) && !AnyFallen()) {
			return;
		}
		std::vector<RaidDeaths::Seen> seen;
		reading.Take(Read(seen), now);
		std::vector<std::uint32_t> standing;  // (looked up without the lock: a death event may wait for it)
		{
			const std::scoped_lock l{ recordLock };
			standing = record.Dead();
		}
		std::erase_if(standing, [](std::uint32_t a_id) { return !Stands(a_id); });
		const std::scoped_lock l{ recordLock };
		record.Look(seen, now);
		for (const auto id : standing) {
			if (record.Has(id)) {
				record.Alive(id);
				REX::INFO("RaidSettlements: {:08X}, dead in a raid of our player's, is alive here again", id);
			}
		}
		for (const auto id : std::exchange(fallen, {})) {
			if (const bool known = record.Has(id); record.Died(id) && !known) {
				REX::INFO("RaidSettlements: {:08X} died in a raid of our player's: told so, and it lives on in everybody else's world ({} such dead)", id, record.Size());
			}
		}
	}

	std::vector<Protocol::SettlementRaid> Told()
	{
		const std::scoped_lock l{ recordLock };
		return record.Told();
	}

	void NoteDeath(std::uint32_t a_refId)
	{
		const std::scoped_lock l{ recordLock };
		if (fallen.size() < MAX_FALLEN) {
			fallen.push_back(a_refId);
		}
	}

	bool DiedInOurs(std::uint32_t a_refId)
	{
		MainThread::Assert("RaidSettlements::DiedInOurs");
		if (AnyFallen()) {
			Frame();
		}
		const std::scoped_lock l{ recordLock };
		return record.Has(a_refId);
	}

	std::vector<std::uint8_t> SaveRecord()
	{
		const std::scoped_lock l{ recordLock };
		return record.Save();
	}

	void LoadRecord(std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs)
	{
		const std::scoped_lock l{ recordLock };
		if (!record.Load(a_bytes, a_toOurs)) {
			REX::WARN("RaidSettlements: the save's record of our raids' dead can't be read ({} bytes): they count as ordinary dead", a_bytes.size());
		} else if (record.Size() > 0) {
			REX::INFO("RaidSettlements: {} settlers died in raids of our player's, by this save", record.Size());
		}
	}

	void RevertRecord()
	{
		const std::scoped_lock l{ recordLock };
		record.Clear();
		fallen.clear();
	}

	void OnGameLoaded()
	{
		reading.Clear();
	}
}
