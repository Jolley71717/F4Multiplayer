#include "server/ServerRun.h"

// Story choices that shut each other out (common/StoryChoices.h): the first game to ask has its player's choice made for the
// session, and a game that asks for the other side is told whose stands.

namespace ServerParts
{
	void ServerRun::handleAskChoice(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto ask = Protocol::DecodeChoiceAsk(a_data);
		if (!ask) {
			return;
		}
		if (ask->side == StoryChoices::NO_SIDE) {
			if (const auto freed = storyChoices.GiveBack(a_player.id, ask->choice)) {
				tellChoiceOpen(*freed);
			}
			return;
		}
		const auto answer = storyChoices.Ask(a_player.id, ask->choice, ask->side, Clock::now(), sessionHasStage());
		log(std::format("server: player {} asks for side {} of story choice {}: {}", a_player.id, ask->side, ask->choice,
			answer.side == ask->side ? "yes" : answer.playerId != 0 ? std::format("no, player {} chose first", answer.playerId) : "no, the session has the other one"));
		send(a_player.key, Protocol::Encode(Protocol::ChoiceAnswer{ ask->number, ask->choice, answer.side, answer.playerId }), true);
	}

	// The list's quests in the session's numbering.
	StoryChoices::Numbers ServerRun::choiceNumbers()
	{
		return StoryChoices::Numbers::Of([&plugins = pluginTable()](std::string_view a_name) {
			const auto place = plugins.Find(a_name);
			const auto form = place ? FormIds::Compose(*place, 0) : std::nullopt;
			return form && *form >> 24 < 0xFE ? std::optional{ static_cast<std::uint8_t>(*form >> 24) } : std::nullopt;
		});
	}

	// Whether the session has a stage of the list.
	std::function<bool(std::uint32_t, std::uint16_t)> ServerRun::sessionHasStage()
	{
		return [this, numbers = choiceNumbers()](std::uint32_t a_quest, std::uint16_t a_stage) {
			const auto quest = numbers.Form(a_quest);
			return quest && questStageKeys.contains(questKey({ .quest = *quest, .stage = a_stage }));
		};
	}

	// Nobody holds the choice any more, and no stage has settled it: who was refused may have it after all.
	void ServerRun::tellChoiceOpen(const StoryChoices::Freed& a_freed)
	{
		log(std::format("server: story choice {} is open again", a_freed.choice));
		for (const auto& [key, player] : players) {
			if (player.welcomed && std::ranges::contains(a_freed.players, player.id)) {
				send(key, Protocol::Encode(Protocol::ChoiceAnswer{ 0, a_freed.choice, StoryChoices::NO_SIDE, 0 }), true);
			}
		}
	}

	// The player left, or their game loaded a save: the world their yes was given to is gone. A game whose loaded world still
	// stands by its choice asks again.
	void ServerRun::freeChoicesOf(std::uint32_t a_player)
	{
		for (const auto& freed : storyChoices.Left(a_player)) {
			tellChoiceOpen(freed);
		}
	}

	// A stage new to the session, which may settle a choice.
	void ServerRun::settleChoice(const Player& a_player, const Protocol::QuestStage& a_stage)
	{
		const auto quest = choiceNumbers().Listed(a_stage.quest);
		if (const auto against = quest ? storyChoices.Done(a_player.id, *quest, a_stage.stage) : std::nullopt) {
			log(std::format("server: player {} did {:08X} stage {} though player {} has the other side of that choice: both stand", a_player.id, a_stage.quest, a_stage.stage, *against));
		}
	}
}
