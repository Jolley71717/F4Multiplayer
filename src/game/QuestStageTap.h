#pragma once

#include "game/QuestStageWatch.h"

#include <cstdint>

// Attaches QuestStageWatch to the game's TESQuestEvent source (1.11.240):
// TESQuest::SetStage (+66B550, ID 2207743) -> TESQuestEvent::Event { 2, quest } -> BSTEventSource<TESQuestEvent::Event>::Notify
// (+6802E0, ID 2208001). The source itself is returned by TESQuestEvent::QEventSource (+6807B0, ID 2208010).
namespace QuestStageTap
{
	// The event-driven scheduler, shared with QuestSync. OnEvent may be called from Notify; TakeDue/Settle on the main thread.
	QuestStageWatch::Watch& Watch();

	// Registers our sink once. Safe to call every frame; checks the game's bytes before registering.
	void Listen();

	// The number of notifications the sink has received, for the log/dev channel.
	std::uint64_t Received();
}
