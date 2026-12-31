#pragma once

#include "Protocol.h"
#include "StoryWire.h"
#include "game/StoryRules.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

// The stories of quest mods, shared (docs/MOD-QUEST-SHARING.md; bShareModQuests, the host's, on by default). The host's
// game makes a plan of them (QuestClassifierGame::MakePlan) and sends it; every other game checks each of its quests
// against its own files (QuestClassifierGame::Fingerprints) and shares those that are the same. QuestSync asks here which
// quests are shared and what a stage of one needs. A quest of the four masters is never in a plan: those go by the hand
// rows (StageRules.h), and so does everything else shared without this. Main thread only.
namespace StoryShare
{
	// Shared in this session now, by the plan: a quest whose files are the same here.
	[[nodiscard]] bool Shares(std::uint32_t a_quest);

	// The plan's quest, if it is shared here now.
	[[nodiscard]] const Protocol::StoryQuest* Find(std::uint32_t a_quest);

	// What a mod's rules file lays over our own rows of a quest shared without a plan (Protocol::StoryQuest::kOverRows), or null.
	[[nodiscard]] const Protocol::StoryQuest* Over(std::uint32_t a_quest);

	// Whether one of the quests shared here now is of the plugin that made this form (by the form's ID).
	[[nodiscard]] bool SharesPluginOf(std::uint32_t a_form);

	// Another number each time what is shared may have changed: a plan came, was checked or was dropped.
	[[nodiscard]] std::uint32_t Revision();

	// Each frame, before QuestSync's packets are taken: the host's plan made and sent, a friend's checked, the moves.
	void Frame(bool a_inSession, bool a_hosting);

	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	void OnPlan(const Protocol::StoryQuest& a_quest);
	void OnAsk();  // a dedicated server's: our game makes the plan, as a host's does
	void OnMove(const Protocol::StoryMove& a_move);
	void OnChanged(std::uint16_t a_quests);  // the session's stages of so many quests were another version's, and are dropped
	void OnPicks(const Protocol::StoryPicks& a_picks);
	bool OtherHosts();  // another player's game hosts this session
	void OnWelcome(std::uint32_t a_ourId, std::uint32_t a_hostId);  // a_hostId: whose game hosts, 0 on a dedicated server
	void BeforeSave();
	void BeforeLoad();
	void OnPlayerLeft(std::uint32_t a_player);
	void OnPlayerJoined();

	// A friend's stage of a quest of the plan that isn't known to be the same here yet, or isn't: taken, and given to
	// QuestSync once it is. False: QuestSync's to judge.
	[[nodiscard]] bool Keeps(const Protocol::QuestStage& a_stage, bool a_live);

	// The same for a friend's run of a quest that runs again and again, and a stage of one: given to RadiantSync once it is.
	[[nodiscard]] bool Keeps(const Protocol::RadiantStart& a_start);
	[[nodiscard]] bool Keeps(const Protocol::RadiantStage& a_stage);

	// Our own stage goes to the others now: the word that goes ahead of it, if its script moves the players and hasn't moved us yet.
	[[nodiscard]] std::optional<std::vector<std::uint8_t>> AheadOf(std::uint32_t a_quest, std::uint16_t a_stage);

	// A friend's stage that moves the players, with those its start runs first (StageMoves::Friends). a_player: who did it.
	// LiveBy: who does it now, though it came with those of long ago (0: nobody).
	[[nodiscard]] std::uint32_t     LiveBy(std::uint32_t a_quest, std::span<const std::uint16_t> a_stages);
	[[nodiscard]] StoryRules::DoersMove DoersMoveOf(std::uint32_t a_quest, std::span<const std::uint16_t> a_stages, std::uint32_t a_player);
	void                            SayDoerWaits(std::uint32_t a_quest, std::uint16_t a_stage, std::uint32_t a_player);
	void                            OnStageSet(std::uint32_t a_quest, std::uint16_t a_stage);

	// What keeps our player from being moved now, for a mission's move of a_quest.
	[[nodiscard]] StoryRules::Hold HoldNow(std::uint32_t a_quest);

	// The scene that a move of a_quest takes our player out of, if they are in one of another quest that stands still. The controls
	// it took are given back as the move is made (LeaveScene): while they are only warned, or wait for something else, it runs on.
	struct LeftScene
	{
		std::uint32_t quest = 0, scene = 0;
	};
	[[nodiscard]] std::optional<LeftScene> HungSceneFor(std::uint32_t a_quest);
	void                                   LeaveScene(const LeftScene& a_left);

	// Whether this story's stages go past the scene our player is in now, which has stood still for too long (SceneHang.h).
	[[nodiscard]] bool GoesPastScene(std::uint32_t a_quest);

	// Told once for each stage and reason: a stage that moves our player waits for them.
	void SayWaits(std::uint32_t a_quest, std::uint16_t a_stage, StoryRules::Hold a_hold);

	void OnGameLoaded();
	void OnSessionEnded();   // or the link is down: what only the host's game may run is still left out, as we join again
	void OnServerChanged();  // the session is left: this player's own game runs all of it again

	// For net status and the lanes: "stories: plan=3 shared=8 pending=0 differs=0 lacks=0 kept=0 ..."
	[[nodiscard]] std::string Describe();

	// The host's setting for this run of the game only, whatever the ini says; none: the ini's again. Read as hosting starts.
	void SetForThisRun(std::optional<bool> a_on);
}
