#include "game/QuestHeld.h"

#include "game/DropBook.h"
#include "game/RadiantRules.h"

#include <algorithm>
#include <cstdint>

namespace QuestHeld
{
	namespace
	{
		constexpr std::uint16_t QUEST_RUNNING = 0x0001;  // TESQuest::data.flags

		// An objective of the quest that is shown and not done points at the alias.
		bool Wanted(const RE::TESQuest& a_quest, std::uint32_t a_alias)
		{
			return std::ranges::any_of(a_quest.objectives, [&](const RE::BGSQuestObjective* a_objective) {
				if (!a_objective || !a_objective->targets || !RadiantRules::ObjectiveOpen(a_objective->state)) {
					return false;
				}
				for (std::uint32_t i = 0; i < a_objective->numTargets; ++i) {
					if (const auto target = a_objective->targets[i]; target && target->targetAlias == a_alias) {
						return true;
					}
				}
				return false;
			});
		}

		bool AliasHolds(const RE::ExtraDataList* a_extra)
		{
			const auto aliases = a_extra ? a_extra->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
			if (!aliases) {
				return false;
			}
			const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
			return std::ranges::any_of(aliases->aliasArray, [](const RE::BGSRefAliasInstanceData& a_entry) {
				DropBook::QuestLink link{ .known = a_entry.quest && a_entry.alias };
				if (link.known) {
					link.questObject = a_entry.alias->IsQuestObject();
					link.running = (a_entry.quest->data.flags & QUEST_RUNNING) != 0;
					link.wanted = Wanted(*a_entry.quest, a_entry.alias->aliasID);
				}
				return DropBook::QuestHolds(link);
			});
		}

		// An item picked up from where it lay as a reference keeps that reference, which has the aliases (+28F390 looks there).
		RE::NiPointer<RE::TESObjectREFR> OriginalOf(const RE::ExtraDataList* a_extra)
		{
			const auto handles = a_extra->GetByType<RE::ExtraReferenceHandles>();
			return handles ? handles->originalRef.get() : nullptr;
		}
	}

	bool Holds(const RE::ExtraDataList* a_extra)
	{
		if (!a_extra) {
			return false;
		}
		if (AliasHolds(a_extra)) {
			return true;
		}
		const auto original = OriginalOf(a_extra);
		return original && AliasHolds(original->extraList.get());
	}

	std::string_view Describe(const RE::ExtraDataList* a_extra)
	{
		if (!a_extra) {
			return "none";
		}
		const auto original = OriginalOf(a_extra);
		const bool aliased = a_extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray) ||
		                     (original && original->extraList && original->extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray));
		return Holds(a_extra) ? "held" : aliased ? "watched" : "none";
	}
}
