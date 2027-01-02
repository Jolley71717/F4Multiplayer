#include "game/RaidGoalNotices.h"

#include "MainThread.h"
#include "Text.h"
#include "game/Hud.h"
#include "game/NpcSync.h"
#include "game/QuestStageLayout.h"
#include "game/RaidNews.h"
#include "game/RaidSettlements.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace RaidGoalNotices
{
	namespace
	{
		using RaidNews::Clock;

		constexpr auto LOOK_EVERY = std::chrono::milliseconds(250);  // as often as the raids are read

		RaidNews::Teller   teller;
		RaidNews::Listener listener;
		Clock::time_point  nextLook{};
		std::uint32_t      goalsShown = 0;
		std::uint32_t      endsShown = 0;

		RaidNews::Stages StagesOf(std::uint32_t a_quest)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			if (!quest) {
				return {};
			}
			return { .won = QuestStageLayout::IsStageDone(quest, RaidNews::WON),
				.failed = QuestStageLayout::IsStageDone(quest, RaidNews::THROWN_OUT) || QuestStageLayout::IsStageDone(quest, RaidNews::SPOKESMAN_LOST) };
		}

		// The goals our player's Pip-Boy shows of the quest and that aren't done, by the player's own list of them: an objective and the
		// instance of the quest it was shown in. The game makes the text of one from these two the same way (+61E060, ID 2206400, for its
		// console's list +5D2830, ID 2204828, and the Pip-Boy +B627E0, ID 2225743): the objective's text, then ParseString (+628140, ID
		// 2206630) with the quest and that instance, which puts the names in.
		std::vector<Protocol::RaidGoal> GoalsOf(std::uint32_t a_quest)
		{
			std::vector<Protocol::RaidGoal> out;
			const auto                      quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			const auto                      player = RE::PlayerCharacter::GetSingleton();
			if (!quest || !player) {
				return out;
			}
			for (auto& shown : player->objectives) {
				const auto objective = shown.objective;
				if (!objective || objective->ownerQuest != quest || shown.instanceID != quest->currentInstanceID || shown.enstanceState.get() != RE::QUEST_OBJECTIVE_STATE::kDisplayed) {
					continue;
				}
				RE::BSString text;
				if (const char* raw = objective->displayText.QString(); raw && *raw) {
					text.Set(raw, 0);  // (0: all of it)
					RE::BGSQuestInstanceText::ParseString(&text, quest, shown.instanceID);
				}
				out.push_back({ .index = objective->index, .text = RaidNews::Clean(text.c_str() ? text.c_str() : "") });
			}
			return out;
		}

		// Our own game's text of the goal, if it has the quest.
		std::string OurTextOf(std::uint32_t a_quest, std::uint16_t a_index)
		{
			if (const auto quest = a_quest != 0 ? RE::TESForm::GetFormByID<RE::TESQuest>(a_quest) : nullptr) {
				for (const auto objective : quest->objectives) {
					if (objective && objective->index == a_index) {
						const char* text = objective->displayText.QString();
						return text ? text : "";
					}
				}
			}
			return {};
		}

		std::string PlaceOf(std::uint32_t a_bench)
		{
			const auto  bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
			const auto  place = bench ? bench->GetCurrentLocation() : nullptr;
			const char* name = place ? place->GetFullName() : nullptr;
			return name && *name ? std::string{ name } : Text::Get("raid.a_settlement");
		}

		void Tell(Clock::time_point a_now)
		{
			if (a_now < nextLook) {
				return;
			}
			nextLook = a_now + LOOK_EVERY;
			const auto raids = RaidSettlements::Raids();
			if (!raids) {
				return;  // not read since a load
			}
			std::vector<RaidNews::Now> now;
			for (const auto& raid : *raids) {
				if (!RaidHold::Underway(raid)) {
					continue;
				}
				if (!WorldSync::RaidTold(raid.bench)) {
					return;  // the server takes the goals of a raid it knows, and hears of this one in a moment
				}
				now.push_back({ .bench = raid.bench, .quest = raid.quest, .stages = StagesOf(raid.quest), .goals = GoalsOf(raid.quest) });
			}
			for (const auto& news : teller.Look(std::move(now), StagesOf)) {
				std::string goals;
				for (const auto& goal : news.goals) {
					goals += std::format(" {}", goal.index);
				}
				REX::INFO("RaidGoalNotices: our raid {:08X} at workbench {:08X}: {}{}", news.quest, news.bench, RaidNews::Name(news.end), goals.empty() ? "" : ", goals" + goals);
				WorldSync::Say(Protocol::Encode(news));
			}
		}

		void Show(Clock::time_point a_now)
		{
			const auto notice = listener.Next(WorldSync::InWorld() && Hud::IsSettled(), a_now);
			if (!notice) {
				return;
			}
			auto name = RemotePlayers::NameOf(notice->raider);
			if (name.empty()) {
				name = Text::Get("quest.a_friend");
			}
			if (notice->end != RaidNews::End::kUnderway) {
				REX::INFO("RaidGoalNotices: player {}'s raid {:08X} at workbench {:08X}: {}", notice->raider, notice->quest, notice->bench, RaidNews::Name(notice->end));
				Hud::Notify(Text::Format(RaidNews::KeyOf(notice->end), { { "player", name }, { "place", PlaceOf(notice->bench) } }));
				++endsShown;
				return;
			}
			const auto text = RaidNews::TextOf(OurTextOf(notice->quest, notice->goal.index), notice->goal.text);
			REX::INFO("RaidGoalNotices: player {}'s raid {:08X} at workbench {:08X}: goal {}{}", notice->raider, notice->quest, notice->bench, notice->goal.index,
				text.empty() ? " has no text to show" : "");
			if (!text.empty()) {
				Hud::Notify(Text::Format("raid.goal", { { "player", name }, { "place", PlaceOf(notice->bench) }, { "goal", text } }));
				++goalsShown;
			}
		}
	}

	void OnNews(const Protocol::RaidGoals& a_news)
	{
		MainThread::Assert("RaidGoalNotices::OnNews");
		if (a_news.raider == 0 || a_news.raider == NpcSync::LocalPlayer()) {
			return;
		}
		listener.Take(a_news, !WorldSync::InWorld() || Hud::LoadingScreenUp());
	}

	void Frame()
	{
		const auto now = Clock::now();
		Tell(now);
		Show(now);
	}

	void OnGameLoaded()
	{
		teller.OnGameLoaded();
		listener.OnAway();
	}

	void Reset()
	{
		teller.Clear();
		listener.Clear();
	}

	std::string Describe()
	{
		return std::format("raidGoalsTold={} raidGoalsHeard={} raidGoalNotices={} raidEndNotices={}", teller.Size(), listener.Size(), goalsShown, endsShown);
	}
}
