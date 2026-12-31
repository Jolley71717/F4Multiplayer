#pragma once

#include "StageRules.h"
#include "StoryRules.h"
#include "StoryWire.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// A quest mod's rules file laid over our own rows (StageRules.h) of a quest of the base game or an official add-on
// (docs/MOD-QUEST-SHARING.md). The host's plan names only the stages the file has a rule for (StoryQuest::kOverRows); each
// of the others, and whatever the rule doesn't speak of, goes by our rows. Pure: the tests build it.
namespace OverRows
{
	using Protocol::StoryStage;

	// Why a rule can't be laid over our row of a stage, for the host's log; empty: it can. a_lifted: the file says "share" on
	// that very stage, which lifts what keeps it from the friends' games but nothing the quest would break without.
	inline std::string_view Refuses(StageRules::File a_file, std::uint32_t a_quest, std::uint16_t a_stage, bool a_lifted)
	{
		using namespace StageRules;
		const auto* row = Find(a_file, a_quest, a_stage);
		if (row && (row->flags & kDebug)) {
			return "it is a developer's quickstart, which only the console sets";
		}
		if (FindSolo(a_file, a_quest, a_stage)) {
			return "it is the way into a memory or out of one, which only the player in it can take";
		}
		if (FindLock(a_file, a_quest, a_stage)) {
			return "it takes the player's controls until another stage gives them back";
		}
		if (IsEach(a_file, a_quest, a_stage)) {
			return "it is a companion's, whose script is their owner's";
		}
		if (row && (row->flags & kPays) && !a_lifted) {
			return "it takes caps or items from the player who does it, or is theirs alone (a \"share\" on the stage lifts that)";
		}
		if (row && (row->flags & kStory) && !a_lifted) {
			return "it moves the main story on from a side quest (a \"share\" on the stage lifts that)";
		}
		return {};
	}

	// Why a stage, or with none given the whole quest, can't be left to each player: a friend whose controls another stage took,
	// set in their game from someone else's, gets them back by it. Empty: it can.
	inline std::string_view NoOwn(StageRules::File a_file, std::uint32_t a_quest, std::optional<std::uint16_t> a_stage)
	{
		const auto file = static_cast<std::uint8_t>(a_file);
		const bool gives = std::ranges::any_of(StageRules::LOCKS, [&](const StageRules::Lock& l) { return l.file == file && l.releaseQuest == a_quest && (a_stage ? l.releaseStage == *a_stage : l.quest != a_quest); }) ||
		                   (a_stage && StageRules::HoldGiving(a_file, a_quest, *a_stage));
		return gives ? "it gives the player back the controls another stage took" : std::string_view{};
	}

	// What a friend's game goes by for a stage: our rows with the file's over them.
	struct Here
	{
		std::optional<StageRules::Rule>       rule;
		std::vector<StageRules::Hostile>      hostile;
		std::vector<StageRules::HostileActor> actors;
		std::optional<StoryStage>             care;  // what the file itself asks for: judged first (StoryRules::Judge)
	};

	// The stage's, and when it starts its quest here, the start-up stages' with it: each with its own part of the file laid over.
	inline Here For(StageRules::File a_file, std::uint32_t a_quest, std::uint16_t a_stage, std::span<const std::uint16_t> a_startUps, const Protocol::StoryQuest& a_over)
	{
		using namespace StageRules;
		Here       here;
		const auto add = [&](std::uint16_t a_of, bool a_own) {
			const auto  it = std::ranges::find(a_over.stages, a_of, &StoryStage::stage);
			const auto  flags = it == a_over.stages.end() ? std::optional<std::uint8_t>{} : it->flags;
			const auto* row = a_own ? Find(a_file, a_quest, a_of) : StartRule(a_file, a_quest, a_of);
			if (row) {
				auto rule = *row;
				if (flags) {
					rule.flags &= static_cast<std::uint8_t>(~(kPays | kStory));  // lifted, or the plan wouldn't name the stage
					if (!(*flags & StoryStage::kRowMoves)) {
						rule.flags &= static_cast<std::uint8_t>(~(kMoves | kBridge));
					}
				}
				if (here.rule) {
					here.rule->flags |= rule.flags;
					here.rule->wait = (std::max)(here.rule->wait, rule.wait);
				} else {
					here.rule = rule;
				}
			}
			if (flags && (*flags & StoryStage::kCalm)) {
				return;
			}
			for (const auto& r : HostileRows(a_file, a_quest, a_of, {})) {
				here.hostile.push_back(r);
			}
			for (const auto& r : HostileActorRows(a_file, a_quest, a_of, {})) {
				if (std::ranges::none_of(here.actors, [&](const HostileActor& h) { return h.holderFile == r.holderFile && h.holder == r.holder && h.alias == r.alias; })) {
					here.actors.push_back(r);
				}
			}
		};
		add(a_stage, true);
		for (const auto s : a_startUps) {
			if (s != a_stage) {
				add(s, false);
			}
		}
		here.care = StoryRules::CareOf(a_over, a_stage, a_startUps);
		return here;
	}
}
