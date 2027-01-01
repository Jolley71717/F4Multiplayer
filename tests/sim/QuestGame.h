#pragma once

// One player's quests, for the sim (tests/sim/Sim.h): what QuestSync does in that player's game, run on a
// model of the game's quests instead of TESQuest. The rules are the plugin's own, free of the game:
// StageLog::Queue sets friends' stages in the order they came, one per quest at a time, the next once the
// last reads done, with the holds, timeouts and the lock's timer (paused time not counted);
// StageRules::Judge decides each stage (one that moves the player, a payment, a side quest moving the
// story on, a lock whose release isn't coming); StageRules::Hold, Find and FindLock read the table
// generated from the game's quest fragments; StageLog::Settable says which quests still take stages after
// leaving; StageLog::WaitsFor says whether a quest takes them now; StageLog::NewlyDone finds what this
// game reports, StageLog::Unstarted keeps what was reached just before the quest was started; and
// StageLog::Outbox keeps or drops those reports while not connected (the story's sent only if the
// welcome shares it), at a pace the server takes.
// The glue between them is a copy of QuestSync.cpp's and only as good as that copy: when a stage counts
// as live, the friend nearby, the follow offer, the combat hold, the warning and its cover, the lock and its release (looked
// at before the queue's poll), what is dropped when the session ends (with Session's
// Story::SetShared(false)) or the server changes, the 5 s settle before reporting, and the opening's own
// stages (StageRules::IsOpening: never reported, in the host's baseline or set), and the scene the player is in
// (SceneHold: a conversation or the player's own scene holds stages back, a scene a friend's stage started here
// doesn't), and a memory's way out (StageRules::SOLO: set where the player is in it, else the quest closed without its
// script, as QuestSync's CloseMemoryHere does). Of a completion only the report is here (QuestSync's "completed" line: sent for a quest completed in this
// game, not by a friend's stage and not by a console quickstart). Left out: the MQ104/MQ105 repair, what a game shows
// for a friend's completion and the type checks (a test says which quests are the story).
//
// The model of a quest: the stages it has, which are done, the current one, whether it is running and
// started here (an objective shown, by any stage but a quiet one, or a moment later), and what its stages'
// scripts do (start another quest, complete this one, award an achievement, start or stop a scene with the
// player in it). What a stage does to the player comes from StageRules' table by its form ID
// (Fallout4.esm's, load order index 00): moved, made to pay, controls taken and given back.

#include "Protocol.h"

#include "game/ForeignScene.h"
#include "game/LongScripts.h"
#include "game/SceneHold.h"
#include "game/StageLog.h"
#include "game/RadiantRules.h"
#include "game/StageNeedsRef.h"
#include "game/TheirRun.h"
#include "game/StageRules.h"
#include "game/StageTargets.h"
#include "game/StoryRules.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <string>
#include <utility>
#include <vector>

namespace Sim
{
	// A quest as one player's game has it.
	struct Quest
	{
		bool                    story = false;    // the main story or a faction's: shared only with sStory = shared
		bool                    safe = false;     // one QuestFilter::SAFE holds: shared only with the story and sQuests = safe
		std::set<std::uint16_t> stages;           // the stages it has
		bool                    running = false;
		bool                    started = false;  // an objective has been shown (QuestSync::PlayerStarted)
		// One of the game's dialogue quests (QuestFilter::IsDialogue, shared with the story), or an objective-less
		// one the host's sQuests = safe shares (QuestFilter::SILENT; QuestSync's Unordered): it has no
		// objectives, so it counts as started once it is running or has stages done (QuestSync's
		// SessionStarted); only a stage done here is past it, and once it ran and stopped it is over.
		bool                    dialogue = false;
		// Stages whose scripts show none of its objectives (a stage set starts the quest, but shows the
		// first objective only if its script does), and those whose scripts show it a moment after the
		// stage reads done (the game runs a stage's script a moment after setting it).
		std::set<std::uint16_t> quiet;
		std::set<std::uint16_t> showsLater;
		bool                    completed = false;
		std::uint16_t           current = 0;
		std::set<std::uint16_t> done;
		// What its stages' scripts do: start another quest at one of its stages, complete and stop this
		// one, stop it without completing it, award an achievement, start a scene with the player in it
		// (the scene's form ID and the quest it belongs to) or stop one.
		std::map<std::uint16_t, std::pair<std::uint32_t, std::uint16_t>> starts;
		std::set<std::uint16_t>                                          finishes;
		std::set<std::uint16_t>                                          stops;
		std::set<std::uint16_t>                                          hostile;  // stages that turn a faction on the player (StageRules::HOSTILE)
		std::map<std::uint16_t, std::string>                             awards;
		std::map<std::uint16_t, std::pair<std::uint32_t, std::uint32_t>> startsScene;
		std::map<std::uint16_t, std::uint32_t>                           stopsScene;
		// Its objectives, where a test looks at them: which each stage's script shows and closes, and which are open. A
		// stage which counts sets another of the quest once every stage of the count is done (FFDiamondCity06's 50).
		std::map<std::uint16_t, std::set<std::uint16_t>> shows;
		std::map<std::uint16_t, std::set<std::uint16_t>> closes;
		std::set<std::uint16_t>                          open;
		std::set<std::uint16_t>                          closed;
		std::set<std::uint16_t>                          counted;
		std::uint16_t                                    afterCount = 0;
		// A quest mod's story: the plan's goals of it (StoryRules::JudgeLower), and a count its goals' scripts add to, one each
		// time one runs, which sets afterCount at countTo.
		std::optional<Protocol::StoryQuest> plan;
		std::set<std::uint16_t>             adds;
		// A stage's script that takes its time: what it closes, shows, sets and counts comes that long after the stage reads done.
		std::map<std::uint16_t, std::chrono::steady_clock::duration> takes;
		int                                 count = 0;
		int                                 countTo = 0;
		// Stages with a Complete Quest entry after which it runs on (MQ102's 65), and what its record says. `active`: marked on
		// the map and the compass. `xp`: how often its own XP was given.
		std::set<std::uint16_t> completes;
		std::uint16_t           shutDown = 0;  // the stage the game sets as it stops, 0 for none
		bool                    runOnce = false;
		std::int8_t             type = 0;
		bool                    active = false;
		bool                    startingUp = false;  // bit 7 of its flags
		int                     xp = 0;
	};

	// What a save keeps of the quests: the quests, the achievements and whether the player can move.
	struct QuestSave
	{
		std::map<std::uint32_t, Quest> quests;
		std::set<std::string>          achievements;
		bool                           controls = true;
		std::vector<std::tuple<std::uint32_t, std::uint16_t, std::chrono::steady_clock::duration>> scripts{};  // that still run, and how long
	};

	struct Position
	{
		float x = 0.0f, y = 0.0f, z = 0.0f;
	};

	class QuestGame
	{
	public:
		using Clock = StageLog::Clock;
		using Packet = std::vector<std::uint8_t>;
		using FriendAt = std::function<std::optional<Position>(std::uint32_t)>;

		static constexpr auto POLL_INTERVAL = std::chrono::milliseconds(500);  // QuestSync::Frame polls twice a second

		// ---- the game ----

		// This game has the quest (every game has the same ones; their state is each game's own).
		void Give(std::uint32_t a_id, Quest a_quest) { quests[a_id] = std::move(a_quest); }
		[[nodiscard]] bool Modelled(std::uint32_t a_id) const { return quests.contains(a_id); }
		[[nodiscard]] const Quest& Of(std::uint32_t a_id) const { return quests.at(a_id); }
		[[nodiscard]] bool Has(std::uint32_t a_id, std::uint16_t a_stage) const { return Modelled(a_id) && quests.at(a_id).done.contains(a_stage); }

		// The run of a shared job that came from another game starts here (RadiantSync, which this model doesn't have).
		void StartRun(std::uint32_t a_id) { Start(a_id); }

		// The game sets a stage (the player got there, a script set it, or the console did): TESQuest::SetStage.
		void Do(std::uint32_t a_id, std::uint16_t a_stage)
		{
			const auto it = quests.find(a_id);
			if (it == quests.end() || !it->second.stages.contains(a_stage) || it->second.done.contains(a_stage)) {
				return;
			}
			auto& quest = it->second;
			// SetStage starts a quest that isn't running, and starting it runs its start-up stage (its 0).
			if (!quest.running && a_stage != 0 && quest.stages.contains(0) && !quest.done.contains(0)) {
				quest.running = true;
				Do(a_id, 0);
			}
			quest.running = true;
			if (quest.showsLater.contains(a_stage)) {
				showing.emplace_back(a_id, now + POLL_INTERVAL);
			} else if (!quest.quiet.contains(a_stage)) {
				quest.started = true;  // ... and the stage shows its objective
			}
			quest.done.insert(a_stage);
			quest.current = (std::max)(quest.current, a_stage);
			const auto rule = StageRules::Find(StageRules::File::kFallout4, a_id & 0x00FFFFFF, a_stage);
			if (rule && (rule->flags & StageRules::kMoves)) {
				++moved;
			}
			if (rule && (rule->flags & StageRules::kPays)) {
				++paid;
			}
			if (StageRules::FindLock(StageRules::File::kFallout4, a_id & 0x00FFFFFF, a_stage)) {
				controls = false;
			}
			for (const auto& lock : StageRules::LOCKS) {
				if (lock.releaseQuest == (a_id & 0x00FFFFFF) && lock.releaseStage == a_stage) {
					controls = true;
				}
			}
			history.emplace_back(a_id, a_stage);
			if (const auto award = quest.awards.find(a_stage); award != quest.awards.end()) {
				achievements.insert(award->second);
			}
			if (quest.finishes.contains(a_stage)) {
				quest.completed = true;
				quest.running = false;
			}
			if (quest.completes.contains(a_stage)) {
				SetCompleted(quest);
			}
			if (quest.stops.contains(a_stage)) {
				quest.running = false;
			}
			if (const auto scene = quest.startsScene.find(a_stage); scene != quest.startsScene.end()) {
				playerScene = scene->second.first;
				playerSceneQuest = scene->second.second;
			}
			if (const auto scene = quest.stopsScene.find(a_stage); scene != quest.stopsScene.end() && scene->second == playerScene) {
				LeaveScene();
			}
			if (const auto takes = quest.takes.find(a_stage); takes != quest.takes.end()) {
				scripts.push_back({ a_id, a_stage, now + takes->second });
			} else {
				Script(a_id, a_stage);
			}
		}

		// What a stage's script does to its objectives and to other stages.
		void Script(std::uint32_t a_id, std::uint16_t a_stage)
		{
			auto& quest = quests.at(a_id);
			if (const auto goals = quest.closes.find(a_stage); goals != quest.closes.end()) {
				for (const auto objective : goals->second) {
					quest.open.erase(objective);
					quest.closed.insert(objective);
				}
			}
			if (const auto newGoals = quest.shows.find(a_stage); newGoals != quest.shows.end()) {
				quest.open.insert(newGoals->second.begin(), newGoals->second.end());
			}
			if (const auto start = quest.starts.find(a_stage); start != quest.starts.end()) {
				Do(start->second.first, start->second.second);
			}
			if (quest.adds.contains(a_stage) && ++quest.count == quest.countTo) {
				Do(a_id, quest.afterCount);
			}
			if (quest.counted.contains(a_stage) && std::ranges::all_of(quest.counted, [&](std::uint16_t a_one) { return quest.done.contains(a_one); })) {
				Do(a_id, quest.afterCount);
			}
		}

		[[nodiscard]] bool Scripted(std::uint32_t a_id, std::uint16_t a_stage) const
		{
			return std::ranges::any_of(scripts, [&](const auto& s) { return s.known && s.quest == a_id && s.stage == a_stage; });
		}

		// TESQuest::SetCompleted (+66ACE0, ID 2207732), which `completequest` calls: running or not, and only once.
		static void SetCompleted(Quest& a_quest)
		{
			if (!a_quest.completed) {
				a_quest.completed = true;
				a_quest.active = false;
				++a_quest.xp;
			}
		}
		// The console's `setobjectivecompleted <quest> <objective> 1` (+5D4BC0, ID 2204886), which refuses a completed quest, and
		// the setter it calls (+629BC0, ID 2206662), which does nothing unless the quest is running or bit 7 is set.
		void ConsoleCompleteObjective(std::uint32_t a_id, std::uint16_t a_objective)
		{
			auto& quest = quests.at(a_id);
			if (quest.completed || !(quest.running || quest.startingUp)) {
				return;
			}
			quest.open.erase(a_objective);
			quest.closed.insert(a_objective);
		}

		// The player walks into a scene of their own (a forcegreet), or out of the one they are in.
		void EnterScene(std::uint32_t a_scene, std::uint32_t a_quest)
		{
			playerScene = a_scene;
			playerSceneQuest = a_quest;
		}
		void LeaveScene()
		{
			playerScene = 0;
			playerSceneQuest = 0;
		}
		[[nodiscard]] std::uint32_t PlayerScene() const { return playerScene; }
		// Scenes that are a talk with a thing: they open the dialogue menu, and no NPC has a part in them.
		std::set<std::uint32_t> thingTalks;
		std::uint32_t           talksStopped = 0;  // Dialogue's StopForeignScene
		bool                    consoleLate = false;  // a look at the quests falls between a friend's stage being set here and the console running it
		// The scene the player is in, if a friend's stage started it (QuestSync::SessionScene).
		[[nodiscard]] std::uint32_t SessionScene() const { return sceneHold.SessionScene(); }

		// What the player is doing, as QuestSync reads it from the game.
		bool loading = false;   // a loading screen (WorldSync::InWorld false)
		bool paused = false;    // a menu is open (UI::menuMode)
		bool talking = false;   // in a conversation (DialogueMenu)
		bool fighting = false;  // in combat
		bool refsLoaded = true;  // the player is where the references of StageNeedsRef's rows are
		StageNeedsRef::Settling refSettling;
		TheirRun::Waits         runWaits;
		bool factionNear = false;  // one of the faction a hostile stage turns on the player is near (HostileHold)
		bool opening = false;   // a new character still in Vault 111 (Story::InOpening)
		bool story = false;     // the host shares the story (Story::Shared: the welcome's, false out of a session)
		bool safeShared = false;  // ... and its sQuests = safe (QuestSync's SafeShared: the welcome's, false out of a session)

		// ---- QuestSync ----

		// A stage from another player: live (they just did it), or from the session (a WorldState).
		void Apply(const Protocol::QuestStage& a_stage, bool a_live)
		{
			if (a_live) {
				playedBack.Report(a_stage.playerId, a_stage.quest, a_stage.stage);
			}
			quickSteps.Told(a_stage.quest, a_stage.stage);
			firstReports.Told(a_stage.quest, a_stage.stage);
			const auto it = quests.find(a_stage.quest);
			if (it == quests.end() || !Shared(it->second) || StageLog::Finished(Flags(it->second))) {
				return;
			}
			// QuestSync's stillToCome: one it comes after waits here, or runs its script
			const bool stillToCome = !it->second.done.contains(a_stage.stage) && it->second.plan &&
			                         std::ranges::any_of(StoryRules::ComesAfter(*it->second.plan, a_stage.stage), [&](std::uint16_t s) { return waiting.Contains(a_stage.quest, s) || Scripted(a_stage.quest, s); });
			if (Settled(a_stage.quest, a_stage.stage) && !stillToCome) {
				const auto& quest = it->second;
				if (!quest.dialogue && !Opening(a_stage.quest, a_stage.stage) && !Debug(a_stage.quest, a_stage.stage) && quest.stages.contains(a_stage.stage)) {
					stoppedShort.Told(a_stage.quest, a_stage.stage, quest.running, quest.current > 0 || !quest.done.empty(), quest.done.contains(a_stage.stage));
				}
				return;
			}
			// The opening is every player's own (Vault 111): dropped, as QuestSync drops one an older version reported.
			if (Opening(a_stage.quest, a_stage.stage)) {
				++openingDropped;
				return;
			}
			// A developer's quickstart is never shared: dropped, as QuestSync drops one an older version reported.
			if (Debug(a_stage.quest, a_stage.stage)) {
				++debugDropped;
				return;
			}
			if (!it->second.stages.contains(a_stage.stage)) {
				++unknown;
				return;
			}
			if (!waiting.Add(a_stage.quest, a_stage.stage)) {
				return;
			}
			if (a_live && a_stage.playerId != 0) {
				liveAt[Key(a_stage.quest, a_stage.stage)] = Live{ now, a_stage.playerId };
			}
		}

		// One poll (QuestSync::Frame, then Session's TakeOutgoing): POLL_INTERVAL of play. a_inSession:
		// welcomed; a_wanted: in a session or joining or rejoining one; a_hosting: this game runs the
		// session's server. Returns the reports to send.
		std::vector<Packet> Poll(bool a_inSession, bool a_wanted, Position a_me, const FriendAt& a_friendAt, bool a_hosting = false)
		{
			now += POLL_INTERVAL;
			inSession = a_inSession;
			me = a_me;
			std::erase_if(showing, [&](const auto& a_show) {
				if (a_show.second >= now) {
					return false;
				}
				quests[a_show.first].started = true;  // the stage's script has run
				return true;
			});
			for (const auto& script : std::exchange(scripts, {})) {
				if (script.ends > now) {
					scripts.push_back(script);
				} else {
					Script(script.quest, script.stage);
				}
			}
			friendAt = a_friendAt;
			if (loading) {
				Game game{ *this };
				waiting.Poll(now, game, true);
				return outbox.Take(now, { a_inSession, a_wanted, story, safeShared });
			}
			if (a_inSession || locked) {
				// Dialogue::Frame: a talk with a thing that a friend's stage began here is stopped (ForeignScene).
				const bool thing = thingTalks.contains(playerScene);
				talking = talking || thing;
				if (foreign.Update({ .scene = playerScene, .menu = talking, .shared = quests.contains(playerSceneQuest) && Shared(quests.at(playerSceneQuest)), .anyNpc = !thing,
									   .playerTalk = talking, .friendBegan = starts.ByFriend(playerScene, playerSceneQuest, {}, now) },
						now) == ForeignScene::Verdict::kStop) {
					++talksStopped;
					talking = false;
					LeaveScene();
				}
				// QuestSync::PlayerBusy: a conversation, or the player's own scene (not one a friend's stage started here).
				busy = sceneHold.Holds({ .talking = talking, .scene = playerScene, .sceneQuest = playerSceneQuest, .sceneQuestWaiting = playerScene != 0 && waiting.Contains(playerSceneQuest) }, now);
				combatHold = CombatHold();
				std::erase_if(liveAt, [&](const auto& a_entry) { return now - a_entry.second.at >= StageRules::LIVE_FOR; });
				std::erase_if(offers, [&](const auto& a_entry) { return now - a_entry.second.seen >= std::chrono::minutes(5); });
				CheckReleased(a_inSession);
				Game game{ *this };
				gaveUp += waiting.Poll(now, game, paused).size();
				std::erase_if(waited, [&](std::uint32_t a_quest) { return !waiting.Contains(a_quest); });
				caughtUpStarted += std::erase_if(catchingUp, [&](std::uint32_t a_quest) { return !waiting.Contains(a_quest); });
				if (!paused) {
					CheckLock(a_inSession);
				}
			}
			// The console runs what was set a moment later: before this look at the quests, or only after it (consoleLate).
			auto run = std::exchange(console, {});
			if (consoleLate) {
				std::swap(run, consoleNext);
			}
			for (const auto& [quest, stage] : run) {
				Do(quest, stage);
			}

			if (!reportFrom) {
				reportFrom = now + SETTLE_TIME;
			}
			const bool report = now >= *reportFrom;
			unstarted.Expire(now);
			// QuestSync::CompleteStopped
			if (const auto news = a_inSession && report ? stoppedShort.TakeNews() : nullptr) {
				for (const auto& [id, missed] : *news) {
					auto& quest = quests.at(id);
					if (quest.running || quest.completed || !Shared(quest)) {
						continue;
					}
					std::vector<StageLog::StoppedStage> stages;
					for (const auto stage : quest.stages) {
						const bool completes = quest.completes.contains(stage) || quest.finishes.contains(stage);
						stages.push_back({ .index = stage, .done = quest.done.contains(stage), .shutsDown = stage == quest.shutDown && stage != 0, .completes = completes, .completesHere = completes });
					}
					if (StageLog::StoppedAs(stages, missed, quest.runOnce, quest.type) == StageLog::Stopped::kComplete) {
						remoteStageAt[id] = now;
						SetCompleted(quest);
					}
				}
			}
			// QuestSync::QueueBaseline: the host's progress so far, once its own server has welcomed it.
			if (a_hosting && a_inSession && report && !opening && !baselineQueued) {
				baselineQueued = true;
				hostStarts.Begin();
				for (const auto& [id, quest] : quests) {
					if (Started(id, quest) || quest.completed) {
						hostStarts.Know(id);
					}
				}
				for (const auto& [id, quest] : quests) {
					if (Shared(quest) && (Started(id, quest) || quest.completed)) {
						for (const auto stage : quest.done) {
							if (!Opening(id, stage) && !Debug(id, stage) && !SetByQuickstart(id, stage)) {  // every player's own; a quickstart set at the console, and what it set, is this game's only
								baseline.push_back({ id, stage, quest.story || quest.safe, quest.safe });
							}
						}
					}
				}
			}
			while (!baseline.empty() && outbox.Size() < BASELINE_BATCH) {
				outbox.Add(Protocol::Encode(Protocol::QuestStage{ baseline.front().quest, baseline.front().stage, Protocol::QUEST_STAGE_EARLIER }, Protocol::MessageType::kReportQuestStage),
					baseline.front().story, baseline.front().safe);
				baseline.pop_front();
				++baselined;
			}
			for (const auto& [id, quest] : quests) {
				// QuestSync's "completed" line: a quest completed in this game, not by a friend's stage, is told to the others
				// (who did it). Not one that a console quickstart finished here (its current stage is one the quickstart's
				// script set): that is this game's only, as the stage is.
				const auto [doneIt, firstDone] = knownDone.try_emplace(id, quest.completed);
				if (!firstDone && doneIt->second != quest.completed) {
					doneIt->second = quest.completed;
					const auto stageFrom = remoteStageAt.find(id);
					const bool byOther = stageFrom != remoteStageAt.end() && now - stageFrom->second < REMOTE_COMPLETION_WINDOW;
					if (quest.completed && report && !byOther && !quest.dialogue && !SetByQuickstart(id, quest.current)) {
						outbox.Add(Protocol::Encode(Protocol::QuestDone{ 0, id }, Protocol::MessageType::kReportQuestDone), false, quest.safe);
						++completed;
					}
				}

				StageLog::Stages done(quest.done.begin(), quest.done.end());
				const auto [known, firstLook] = doneStages.try_emplace(id);
				if (firstLook) {
					known->second = std::move(done);
					continue;
				}
				auto       fresh = StageLog::NewlyDone(known->second, std::move(done));
				setHere.TakeOut(id, fresh, known->second, now);
				const auto remote = remoteStageAt.find(id);
				const bool reaction = remote != remoteStageAt.end() && now - remote->second < SCRIPT_REACTION_WINDOW;
				if (reaction && playerScene != 0 && playerSceneQuest == id) {
					quickSteps.SceneSeen(id);
				}
				// The story's too while not welcomed, whatever the story is then (the outbox sends them if the welcome shares it).
				if ((fresh.empty() && !unstarted.Has(id) && !quickSteps.Has(id)) || !report || ((quest.story || quest.safe) && a_inSession && !story) ||
					(quest.safe && a_inSession && !safeShared) || opening) {
					continue;
				}
				fresh = quickSteps.Step(id, std::move(fresh), reaction, now);
				if (!fresh.empty()) {
					starts.OwnStage(id, now);
				}
				starts.Doubt(id, quickSteps.Has(id));
				if (reaction || (fresh.empty() && !unstarted.Has(id))) {
					continue;
				}
				if (!Started(id, quest) && !startedHere.contains(id)) {
					unstarted.Add(id, fresh, now);
					continue;
				}
				fresh = unstarted.Take(id, std::move(fresh), now);
				StageLog::Stages early;
				if (a_hosting && a_inSession) {
					if (startedHere.contains(id)) {
						hostStarts.Know(id);
					} else if (hostStarts.News(id)) {
						for (const auto stage : known->second) {
							const auto rule = StageRules::Find(StageRules::File::kFallout4, id & 0x00FFFFFF, stage);
							if (!rule || !(rule->flags & StageRules::kMoves)) {
								if (!std::ranges::binary_search(fresh, stage)) {
									StageLog::Insert(early, stage);
									StageLog::Insert(fresh, stage);
								}
							}
						}
					}
				}
				if (!a_hosting && a_inSession && !quest.dialogue) {
					for (const auto stage : firstReports.Below(id, fresh, known->second)) {
						const auto rule = StageRules::Find(StageRules::File::kFallout4, id & 0x00FFFFFF, stage);
						if ((!rule || !(rule->flags & StageRules::kMoves)) && !OthersMemory(id, stage)) {
							StageLog::Insert(early, stage);
							StageLog::Insert(fresh, stage);
						}
					}
				}
				for (const auto stage : fresh) {
					if (Opening(id, stage)) {
						continue;  // the opening is every player's own (the vault's 110 outside)
					}
					if (Debug(id, stage)) {
						continue;  // a quickstart set at the console is this game's only
					}
					if (SetByQuickstart(id, stage)) {
						++quickstartSet;
						continue;  // and so is what its script set
					}
					if (OthersMemory(id, stage)) {
						++othersMemory;
						continue;  // the memory's, whose player isn't this one: this game's copy of its scenes set it
					}
					outbox.Add(Protocol::Encode(Protocol::QuestStage{ id, stage, std::ranges::binary_search(early, stage) ? Protocol::QUEST_STAGE_EARLIER : 0u }, Protocol::MessageType::kReportQuestStage), quest.story || quest.safe, quest.safe);
					++reported;
				}
			}
			return outbox.Take(now, { a_inSession, a_wanted, story, safeShared });
		}

		// Session::OnDisconnected: QuestSync::OnSessionEnded and Story::SetShared(false).
		void OnSessionEnded()
		{
			if (locked) {
				waiting.Keep({ locked->quest, locked->releaseQuest });
			} else {
				waiting.Clear();
				longWaits.Clear();
				runWaits.Clear();
			}
			waited.clear();
			liveAt.clear();
			offers.clear();
			warnedAt.reset();
			remoteStageAt.clear();
			setHere.Clear();
			quickSteps.Clear();
			firstReports.Clear();
			playedBack.Clear();
			stoppedShort.Clear();
			startedHere.clear();
			catchingUp.clear();
			startHolds.clear();
			baseline.clear();
			baselineQueued = false;
			hostStarts.Clear();
			story = false;
			safeShared = false;
			sceneHold.Clear();
			starts.Clear();
		}

		// Session::SwitchServer: QuestSync::OnServerChanged.
		void OnServerChanged() { outbox.NewSession(); }

		// A save is loaded: QuestSync::Rebaseline.
		void Load(const QuestSave& a_save)
		{
			quests = a_save.quests;
			achievements = a_save.achievements;
			controls = a_save.controls;
			scripts.clear();
			for (const auto& [quest, stage, left] : a_save.scripts) {
				scripts.push_back({ quest, stage, now + left, false });
			}
			doneStages.clear();
			knownDone.clear();
			remoteStageAt.clear();
			setHere.Clear();
			quickSteps.Clear();
			firstReports.Clear();
			playedBack.Clear();
			stoppedShort.Clear();
			reportFrom.reset();
			waiting.Clear();
			longWaits.Clear();
			runWaits.Clear();
			waited.clear();
			liveAt.clear();
			offers.clear();
			warnedAt.reset();
			locked.reset();
			console.clear();
			consoleNext.clear();
			showing.clear();
			unstarted.Clear();
			outbox.Clear();
			startedHere.clear();
			catchingUp.clear();
			startHolds.clear();
			baseline.clear();
			baselineQueued = false;
			hostStarts.Clear();
			sceneHold.Clear();
			starts.Clear();
			LeaveScene();  // the save says what scene the player is in: none, in these tests
		}

		[[nodiscard]] QuestSave Save() const
		{
			QuestSave save{ quests, achievements, controls };
			for (const auto& s : scripts) {
				save.scripts.emplace_back(s.quest, s.stage, s.ends - now);
			}
			return save;
		}

		// ---- what the player sees ----

		[[nodiscard]] const std::set<std::string>&      Achievements() const { return achievements; }
		[[nodiscard]] bool                              Controls() const { return controls; }
		[[nodiscard]] bool                              Locked() const { return locked.has_value(); }
		[[nodiscard]] const std::vector<std::string>&   Notices() const { return notices; }
		[[nodiscard]] StageLog::Stages                  Waiting(std::uint32_t a_quest) const { return waiting.Waiting(a_quest); }
		[[nodiscard]] std::size_t                       WaitingCount() const { return waiting.Size(); }
		[[nodiscard]] const std::vector<std::pair<std::uint32_t, std::uint16_t>>& Skipped() const { return skipped; }
		[[nodiscard]] Clock::time_point                 Now() const { return now; }
		// Every stage set in this game, in order: its own progress, friends' and what scripts set.
		[[nodiscard]] const std::vector<std::pair<std::uint32_t, std::uint16_t>>& History() const { return history; }

		int         moved = 0;  // stages that moved the player (a teleport, a fade, MoveTo)
		int         paid = 0;   // stages that took caps or items from the player
		std::size_t reported = 0;
		std::size_t othersMemory = 0;  // the memory's stages done here, whose player isn't this one: not reported (QuestSync's OthersMemory)
		std::size_t completed = 0;  // quests completed in this game that the others were told of (the "completed" line)
		std::size_t applied = 0;
		std::size_t caughtUp = 0;
		std::size_t gaveUp = 0;
		std::size_t unknown = 0;
		std::size_t released = 0;  // controls given back by the lock's timeout
		std::size_t openingDropped = 0;  // friends' stages of the opening, never set (StageRules::IsOpening)
		std::size_t debugDropped = 0;    // friends' developer quickstarts, never set (StageRules::IsDebug)
		std::size_t quickstartSet = 0;   // stages a quickstart done in this game set, not reported (StageRules::QUICKSTART_SETS)
		std::size_t baselined = 0;  // stages of this game's progress so far reported when it hosts (QueueBaseline)
		std::size_t caughtUpStarted = 0;  // quests started here for the session whose friends' stages are all set
		std::size_t followed = 0;  // stages set after a follow offer, once the player was beside the friend
		std::size_t closed = 0;    // memories' quests closed here, whose player wasn't in them (StageRules::ClosesOutside)
		std::vector<std::uint32_t> started;  // quests a friend's stage started here, in order
		std::vector<std::uint32_t> skipStarted;  // quests started here in the place of a friend's mover that was not set (StageRules::SKIPPED_STARTS), in order

	private:
		// QuestSync's own timings.
		static constexpr auto SETTLE_TIME = std::chrono::seconds(5);
		static constexpr auto SCRIPT_REACTION_WINDOW = std::chrono::seconds(3);
		static constexpr auto REMOTE_COMPLETION_WINDOW = std::chrono::seconds(10);
		static constexpr auto AFTER_COMBAT = std::chrono::seconds(5);
		static constexpr auto MAX_COMBAT_HOLD = std::chrono::seconds(60);
		static constexpr std::size_t BASELINE_BATCH = 256;

		struct Baselined
		{
			std::uint32_t quest = 0;
			std::uint16_t stage = 0;
			bool          story = false;
			bool          safe = false;
		};

		struct Live
		{
			Clock::time_point at;
			std::uint32_t     playerId = 0;
		};

		struct LockHeld
		{
			std::uint32_t quest = 0;
			std::uint16_t stage = 0;
			std::uint32_t releaseQuest = 0;
			std::uint16_t releaseStage = 0;
		};

		// The game as the queue sees it (QuestSync's Game).
		struct Game
		{
			QuestGame& self;

			StageLog::Quest Quest(std::uint32_t a_quest) const { return self.StateOf(a_quest); }
			bool            Settled(std::uint32_t a_quest, std::uint16_t a_stage) const { return self.Settled(a_quest, a_stage); }
			StageLog::Set   Set(std::uint32_t a_quest, std::uint16_t a_stage) const { return self.SetHere(a_quest, a_stage); }
			Clock::duration Hold(std::uint32_t a_quest, std::uint16_t a_stage) const
			{
				if (const auto start = self.startHolds.extract(Key(a_quest, a_stage))) {
					return start.mapped();
				}
				return StageRules::Hold(StageRules::Find(StageRules::File::kFallout4, a_quest & 0x00FFFFFF, a_stage));
			}
			std::vector<std::uint16_t> After(std::uint32_t a_quest, std::uint16_t a_stage) const
			{
				const auto it = self.quests.find(a_quest);
				return it != self.quests.end() && it->second.plan ? StoryRules::ComesAfter(*it->second.plan, a_stage) : std::vector<std::uint16_t>{};
			}
			std::optional<std::uint16_t> LateUntil(std::uint32_t a_quest, std::uint16_t a_stage) const
			{
				const auto it = self.quests.find(a_quest);
				return it != self.quests.end() && it->second.plan ? StoryRules::LateUntil(*it->second.plan, a_stage) : std::nullopt;
			}
			bool Scripted(std::uint32_t a_quest, std::uint16_t a_stage) const { return self.Scripted(a_quest, a_stage); }
			bool Runs(std::uint32_t a_quest, std::uint16_t a_stage) const { return self.Scripted(a_quest, a_stage); }
			bool SetsAnother(std::uint32_t a_quest, std::uint16_t a_stage) const
			{
				return (a_quest >> 24) == 0 && StageRules::SetsAnother(StageRules::File::kFallout4, a_quest & 0x00FFFFFF, a_stage);
			}
			template <class Fn>
			void ForTargets(std::uint32_t a_quest, std::uint16_t a_stage, Fn&& a_fn) const
			{
				for (const auto& row : StageTargets::Of(static_cast<std::uint8_t>(a_quest >> 24), a_quest & 0x00FFFFFF, a_stage)) {
					a_fn((static_cast<std::uint32_t>(row.toFile) << 24) | row.toQuest, row.toStage);
				}
			}
		};

		static std::uint64_t Key(std::uint32_t a_quest, std::uint16_t a_stage) { return (static_cast<std::uint64_t>(a_quest) << 16) | a_stage; }

		static std::uint16_t Flags(const Quest& a_quest)
		{
			return static_cast<std::uint16_t>((a_quest.running ? StageLog::QUEST_RUNNING : 0) | (a_quest.completed ? StageLog::QUEST_COMPLETED : 0));
		}

		// QuestSync's Shared: the story's quests with the story, and the SAFE ones (the story's too) only with sQuests = safe.
		bool Shared(const Quest& a_quest) const { return (!(a_quest.story || a_quest.safe) || story) && (!a_quest.safe || safeShared); }

		// QuestSync's IsOpeningStage: MQ102 below 10 and DialogueVault111, Fallout4.esm's (load order index 00).
		static bool Opening(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			return (a_quest >> 24) == 0 && StageRules::IsOpening(StageRules::File::kFallout4, a_quest & 0x00FFFFFF, a_stage);
		}

		// QuestSync's IsDebugStage: a developer's quickstart (StageRules' kDebug rows: Mass Fusion's DN084 1 to 9 and BoS303 0 to 3,
		// the airport battle's 0 to 8 and the others on the way to a faction's kick-out), Fallout4.esm's.
		static bool Debug(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			return (a_quest >> 24) == 0 && StageRules::IsDebug(StageRules::File::kFallout4, a_quest & 0x00FFFFFF, a_stage);
		}

		// QuestSync's SetByQuickstart: a stage that a quickstart done in this game sets (StageRules::QUICKSTART_SETS), Fallout4.esm's.
		bool SetByQuickstart(std::uint32_t a_quest, std::uint16_t a_stage) const
		{
			return (a_quest >> 24) == 0 &&
			       StageRules::SetByQuickstart(StageRules::File::kFallout4, a_quest & 0x00FFFFFF, a_stage, [&](StageRules::File a_by, std::uint32_t a_byQuest, std::uint16_t a_byStage) {
					   const auto by = a_by == StageRules::File::kFallout4 ? quests.find(a_byQuest) : quests.end();
					   return by != quests.end() && by->second.done.contains(a_byStage);
				   });
		}

		// QuestSync's SessionStarted: an objective shown, a dialogue quest running or with stages done, or a quest of
		// StageRules::CHAIN_STARTS (Fallout4.esm's: Kellogg's memory) running or with stages done once its way in is done here
		// (QuestSync's ChainStarted), or one of STAGE_STARTS (the Prydwen's arrival) whose first stage is done here.
		bool Started(std::uint32_t a_id, const Quest& a_quest) const
		{
			if (a_quest.started || (a_quest.dialogue && (a_quest.running || !a_quest.done.empty()))) {
				return true;
			}
			const auto first = (a_id >> 24) == 0 ? StageRules::FindStageStart(StageRules::File::kFallout4, a_id & 0x00FFFFFF) : nullptr;
			if (first && a_quest.done.contains(first->stage)) {
				return true;
			}
			const auto row = (a_id >> 24) == 0 ? StageRules::FindChainStart(StageRules::File::kFallout4, a_id & 0x00FFFFFF) : nullptr;
			return StageRules::ChainStarted(row, row && Has(row->wayInQuest, row->wayInStage), a_quest.running, !a_quest.done.empty());
		}

		// QuestSync's OthersMemory: a stage of Kellogg's memory done here by itself, where this game's player didn't go in.
		bool OthersMemory(std::uint32_t a_id, std::uint16_t a_stage) const
		{
			const auto row = (a_id >> 24) == 0 ? StageRules::FindChainStart(StageRules::File::kFallout4, a_id & 0x00FFFFFF) : nullptr;
			return StageRules::OthersMemory(row, a_stage, row && Has(row->wayInQuest, row->wayInStage));
		}

		bool Unlocking(std::uint32_t a_quest) const { return locked && (a_quest == locked->quest || a_quest == locked->releaseQuest); }

		StageLog::Quest StateOf(std::uint32_t a_id)
		{
			const auto it = quests.find(a_id);
			if (it == quests.end() || !StageLog::Settable(Shared(it->second), Unlocking(a_id)) || StageLog::Finished(Flags(it->second))) {
				return StageLog::Quest::kGone;
			}
			const auto&         quest = it->second;
			const bool          ranBefore = !quest.running && (quest.completed || quest.current > 0 || !quest.done.empty());
			if (quest.dialogue && ranBefore) {
				return StageLog::Quest::kGone;  // the dialogue quest ran here and is over: the rest of it is dropped
			}
			StageLog::QuestHere here;
			here.inWorld = !loading;
			here.opening = opening;
			here.running = quest.running;
			here.started = Started(a_id, quest);
			here.busy = busy;
			here.inSession = inSession && Shared(quest);
			here.ranBefore = ranBefore;
			here.startedHere = startedHere.contains(a_id);
			const auto wait = StageLog::WaitsFor(here);
			if (wait == StageLog::Wait::kNone) {
				return StageLog::Quest::kReady;
			}
			if (wait != StageLog::Wait::kBusy || !here.running || !(here.started || here.startedHere)) {
				waited.insert(a_id);
			}
			return wait == StageLog::Wait::kStart ? StageLog::Quest::kStart : StageLog::Quest::kWait;
		}

		static StoryRules::Lower LowerOf(const Quest& a_quest, std::uint16_t a_stage)
		{
			return StoryRules::JudgeLower(*a_quest.plan, a_stage, a_quest.running, a_quest.current,
				[&](std::uint16_t a_objective) { return a_quest.open.contains(a_objective) ? 1 : a_quest.closed.contains(a_objective) ? 2 : 0; },
				[&](std::uint16_t a_other) { return a_quest.done.contains(a_other); });
		}

		bool Settled(std::uint32_t a_id, std::uint16_t a_stage) const
		{
			const auto it = quests.find(a_id);
			if (it != quests.end() && it->second.dialogue) {
				return it->second.done.contains(a_stage);  // a dialogue quest's: only a stage done here
			}
			// QuestSync's LowerOf: a goal of a quest mod's story, still open here
			const auto lower = it != quests.end() && it->second.plan ? std::optional{ LowerOf(it->second, a_stage) } : std::nullopt;
			if (lower && a_stage <= it->second.current && StoryRules::IsNews(*lower)) {
				return it->second.done.contains(a_stage);
			}
			// QuestSync's WentBack (Fallout4.esm's): a stage the quest goes on to after it went back here, or one play sets
			// after a higher stage done here (StageRules::SETS_AFTER), only once it is done here.
			if (it != quests.end() && (a_id >> 24) == 0) {
				const auto done = [&](std::uint16_t a_other) { return it->second.done.contains(a_other); };
				if (StageRules::WentBack(StageRules::File::kFallout4, a_id & 0x00FFFFFF, a_stage, done) ||
					StageRules::SetAfterHigher(StageRules::File::kFallout4, a_id & 0x00FFFFFF, a_stage, it->second.running, done)) {
					return it->second.done.contains(a_stage);
				}
				// QuestSync's OpenGoal (StageRules::OPEN_GOALS): one of several goals done in any order, still open here.
				if (StageRules::IsOpenGoal(StageRules::File::kFallout4, a_id & 0x00FFFFFF, a_stage, it->second.running, [&](std::uint16_t a_objective) { return it->second.open.contains(a_objective); })) {
					return it->second.done.contains(a_stage);
				}
			}
			if (it != quests.end() && it->second.running && StoryRules::TakesPlayedBack(lower, playedBack.ComesAfter(a_id, a_stage, it->second.current),
				(a_id >> 24) == 0 && StageRules::IsClosedGoal(StageRules::File::kFallout4, a_id & 0x00FFFFFF, a_stage, [&](std::uint16_t a_objective) { return it->second.closed.contains(a_objective); }))) {
				return it->second.done.contains(a_stage);
			}
			if (it == quests.end()) {
				return true;
			}
			// QuestSync's place of a quest whose current stage is no step of it (StageRules::SIDE_STAGES).
			const auto place = (a_id >> 24) == 0 ? StageRules::PlaceOf(StageRules::File::kFallout4, a_id & 0x00FFFFFF, it->second.running, it->second.current, it->second.done) : it->second.current;
			return a_stage <= place || it->second.done.contains(a_stage);
		}

		bool CombatHold()
		{
			if (fighting) {
				if (!combatSince) {
					combatSince = now;
				}
				lastCombat = now;
				return now - *combatSince < MAX_COMBAT_HOLD;
			}
			combatSince.reset();
			return now - lastCombat < AFTER_COMBAT;
		}

		bool NearFriend(std::uint32_t a_id) const
		{
			const auto at = a_id && friendAt ? friendAt(a_id) : std::nullopt;
			if (!at) {
				return false;
			}
			const float dx = at->x - me.x;
			const float dy = at->y - me.y;
			const float dz = at->z - me.z;
			return dx * dx + dy * dy + dz * dz <= StageRules::NEAR_FRIEND * StageRules::NEAR_FRIEND;
		}

		void SetStageHere(std::uint32_t a_id, std::uint16_t a_stage)
		{
			console.emplace_back(a_id, a_stage);
			if (const auto known = doneStages.find(a_id); known != doneStages.end()) {
				StageLog::Insert(known->second, a_stage);
			}
			setHere.Note(a_id, a_stage, now);
			remoteStageAt[a_id] = now;
			quickSteps.Set(a_id, a_stage);
			sceneHold.StageSet(a_id, now);  // its script may start a scene with the player in it: the session's
			starts.FriendStage(a_id, now);
			++applied;
		}

		// QuestSync's MarkFriendsStage: a stage marked done without its script (QuestStageLayout::MarkDone), known as a
		// friend's (not reported back, nor the completion that follows).
		void MarkFriendsStage(std::uint32_t a_id, std::uint16_t a_stage)
		{
			auto& quest = quests.at(a_id);
			quest.done.insert(a_stage);
			quest.current = (std::max)(quest.current, a_stage);
			if (const auto known = doneStages.find(a_id); known != doneStages.end()) {
				StageLog::Insert(known->second, a_stage);
			}
			remoteStageAt[a_id] = now;
			quickSteps.Set(a_id, a_stage);
		}

		// startquest: the quest runs, and starting it runs its start-up stage (its 0), where the model has one.
		void Start(std::uint32_t a_id)
		{
			auto& quest = quests.at(a_id);
			if (quest.running) {
				return;
			}
			quest.running = true;
			Do(a_id, 0);
		}

		// QuestSync's StartSkippedStarts: a friend's mover that was not set here (skipped for its move) still starts the
		// quests its script starts besides the move (StageRules::SKIPPED_STARTS), where the session doesn't share them and
		// they neither run nor ran here. A scene of such a quest is the player's own (sceneHold is not told, as there).
		void StartSkippedStarts(std::uint32_t a_local, std::uint16_t a_stage)
		{
			for (const auto& row : StageRules::SkippedStartsOf(StageRules::File::kFallout4, a_local, a_stage)) {
				const auto it = quests.find(row.starts);
				if (it == quests.end()) {
					continue;
				}
				const auto& quest = it->second;
				const bool  ranBefore = quest.completed || quest.current > 0 || !quest.done.empty();  // QuestSync's RanBefore
				if (!StageRules::SkippedStartDue(Shared(quest), quest.running, ranBefore)) {
					continue;
				}
				Start(row.starts);
				remoteStageAt[row.starts] = now;
				skipStarted.push_back(row.starts);
			}
		}

		StageLog::Set SetHere(std::uint32_t a_id, std::uint16_t a_stage)
		{
			const auto  local = a_id & 0x00FFFFFF;
			const auto& quest = quests.at(a_id);
			// QuestSync's LongScriptWaits: a stage that would end its quest under the quest's own long script.
			if (const auto end = (a_id >> 24) == 0 ? LongScripts::FindEnd(StageRules::File::kFallout4, local, a_stage) : nullptr;
				end && longWaits.Look(Key(a_id, a_stage), *end, quest.done.contains(end->starts), now)) {
				return StageLog::Set::kQuestWaits;
			}
			// QuestSync's RefWaits: a stage whose script acts on a reference that isn't loaded here, or not for long.
			if (const auto row = (a_id >> 24) == 0 ? StageNeedsRef::Find(StageRules::File::kFallout4, local, a_stage) : nullptr; row && !quest.done.contains(row->acts)) {
				if (!refSettling.Ready(Key(a_id, a_stage), refsLoaded, now)) {
					return StageLog::Set::kQuestWaits;
				}
				refSettling.Done(Key(a_id, a_stage));
			}
			// QuestSync's RunWaits: a stage whose script starts a job shared by its run waits for the other player's.
			std::vector<TheirRun::Job> jobs;
			for (const auto& row : StageTargets::Of(static_cast<std::uint8_t>(a_id >> 24), local, a_stage)) {
				if (const auto job = quests.find(row.toQuest); job != quests.end() && RadiantRules::ShareOf(row.toFile, row.toQuest) == RadiantRules::Share::kShared) {
					jobs.push_back({ row.toQuest, job->second.running, false });
				}
			}
			if (runWaits.Look(jobs, now)) {
				return StageLog::Set::kQuestWaits;
			}
			const bool  starting = !quest.running || (!Started(a_id, quest) && !startedHere.contains(a_id));
			// The model's start-up stage is its 0 (Do), where the quest has one: QuestStageLayout::StartUps.
			const auto  startUps = !quest.running && quest.stages.contains(0) ? std::vector<std::uint16_t>{ 0 } : std::vector<std::uint16_t>{};
			auto         judged = StageRules::Starting(StageRules::File::kFallout4, local, a_stage, startUps);
			if (quest.hostile.contains(a_stage)) {
				if (!judged) {
					judged.emplace();
				}
				judged->flags |= StageRules::kHostile;
			}
			const auto  rule = judged ? &*judged : nullptr;
			const auto  lock = StageRules::FindLock(StageRules::File::kFallout4, local, a_stage);
			const auto releaseId = lock ? (a_id & 0xFF000000) | lock->releaseQuest : 0u;

			StageRules::Situation situation;
			situation.sharedStory = story;
			const auto live = liveAt.find(Key(a_id, a_stage));
			situation.live = live != liveAt.end() && now - live->second.at < StageRules::LIVE_FOR;
			const bool unlocking = Unlocking(a_id);
			situation.held = combatHold && !unlocking;
			situation.opening = opening;
			situation.factionNear = factionNear && quest.hostile.contains(a_stage);
			if (lock) {
				situation.releaseComing = waiting.Contains(releaseId, lock->releaseStage) || Has(releaseId, lock->releaseStage);
			}
			if (unlocking) {
				situation.warned = StageRules::WARNING;
			} else if (warnedAt && now - *warnedAt < StageRules::WARNING_COVERS) {
				situation.warned = now - *warnedAt;
			}
			// QuestSync's follow offer: made once while live, open for OFFER_FOR, for the friend who did it (known here
			// when the sim knows where they are).
			// Its time is counted only while judged: a gap longer than OFFER_GAP (a loading screen: the queue paused) doesn't count.
			const auto offer = offers.find(Key(a_id, a_stage));
			if (offer != offers.end()) {
				auto&      o = offer->second;
				const auto gap = now - o.seen;
				if (gap > OFFER_GAP) {
					o.paused += gap;
				}
				o.seen = now;
				situation.offered = now - o.at - o.paused;
			}
			const std::uint32_t friendId = offer != offers.end() ? offer->second.playerId : live != liveAt.end() ? live->second.playerId : 0u;
			situation.followable = friendId != 0 && friendAt && friendAt(friendId).has_value();
			if (rule && (rule->flags & (StageRules::kMoves | StageRules::kHostile)) && (situation.live || (situation.offered && *situation.offered < StageRules::OFFER_FOR))) {
				situation.nearFriend = NearFriend(friendId);
			}
			// QuestSync's SOLO reads: a memory's way out, whether this player is in it (its way in done here), and its door.
			const auto solo = (a_id >> 24) == 0 ? StageRules::FindSolo(StageRules::File::kFallout4, local, a_stage) : nullptr;
			if (solo && solo->insideQuest) {
				situation.inside = Has(solo->insideQuest, solo->insideStage);
			}
			const auto verdict = StageRules::Judge(rule, situation);
			if (offer != offers.end() && verdict != StageRules::Verdict::kOffer) {
				if (verdict == StageRules::Verdict::kSet) {
					++followed;
				}
				offers.erase(offer);
			}
			switch (verdict) {
			case StageRules::Verdict::kSkip:
				skipped.emplace_back(a_id, a_stage);
				if (rule && (a_id >> 24) == 0 && StageRules::SkippedForMove(rule->flags, story)) {
					StartSkippedStarts(local, a_stage);
				}
				if (solo && solo->insideQuest) {
					// QuestSync's close of a game whose player isn't in the memory (CloseMemoryHere): the door marked done, then the
					// way out, without their scripts, and the quest completed.
					const StageRules::MemoryHere here{ .read = Modelled(solo->insideQuest) && (!solo->doorQuest || Modelled(solo->doorQuest)),
						.inside = situation.inside,
						.doorDone = solo->doorQuest && Has(solo->doorQuest, solo->doorStage),
						.running = quest.running,
						.doneHere = quest.done.contains(a_stage) };
					if (StageRules::ClosesOutside(solo, here)) {
						if (StageRules::ShutsDoor(solo, Modelled(solo->doorQuest) && quests.at(solo->doorQuest).running, here.doorDone)) {
							MarkFriendsStage(solo->doorQuest, solo->doorStage);
						}
						MarkFriendsStage(a_id, a_stage);
						quests.at(a_id).completed = true;
						++closed;
					}
				}
				return StageLog::Set::kSkipped;
			case StageRules::Verdict::kOffer:
				if (offer == offers.end()) {
					offers[Key(a_id, a_stage)] = Offer{ now, friendId, now };
					notices.push_back(std::format("{} {}: hold the teleport key within {} s", (rule->flags & StageRules::kHostile) ? "Fighting" : "Going into", a_id,
						std::chrono::duration_cast<std::chrono::seconds>(StageRules::OFFER_FOR).count()));
				}
				return (rule->flags & StageRules::kBridge) ? StageLog::Set::kLater : StageLog::Set::kQuestWaits;  // a bridge holds what came after it
			case StageRules::Verdict::kWarn:
				warnedAt = now;
				notices.push_back(std::format("Catching up with your friends' story in {} s (it may move you)",
					std::chrono::duration_cast<std::chrono::seconds>(StageRules::WARNING).count()));
				return StageLog::Set::kLater;
			case StageRules::Verdict::kLater:
				return StageLog::Set::kLater;
			case StageRules::Verdict::kQuestWaits:
				return StageLog::Set::kQuestWaits;
			case StageRules::Verdict::kOpeningWaits:  // it moves the player, and this game is still in the opening
			case StageRules::Verdict::kTrapWaits:     // it would shut in or kill the player where they stand (the sim's quests have none)
			case StageRules::Verdict::kMemoryWaits:   // it moves the player, who is in a memory's place (the sim has no places)
				return StageLog::Set::kQuestWaits;
			case StageRules::Verdict::kHostileWaits:  // a faction turned on the player, some of it near (the sim has no factions: never); a bridge holds the starts behind it
				return (rule->flags & StageRules::kBridge) ? StageLog::Set::kStartsWait : StageLog::Set::kQuestWaits;
			case StageRules::Verdict::kHostileOnly:  // the stage moves the player, who didn't go: not set, the faction turned on them (the sim has no factions)
				skipped.emplace_back(a_id, a_stage);
				return StageLog::Set::kSkipped;
			case StageRules::Verdict::kSet:
				break;
			}
			SetStageHere(a_id, a_stage);
			if (starting) {
				startedHere.insert(a_id);
				catchingUp.insert(a_id);
				startHolds[Key(a_id, a_stage)] = StageRules::Hold(rule);
				started.push_back(a_id);
			}
			if (lock) {
				locked = LockHeld{ a_id, a_stage, releaseId, lock->releaseStage };
				waiting.Lock(a_id, releaseId);
			}
			if (waited.erase(a_id) > 0) {
				++caughtUp;
			}
			return StageLog::Set::kSet;
		}

		void Unlock(bool a_inSession)
		{
			locked.reset();
			waiting.Unlock();
			if (!a_inSession) {
				waiting.Clear();
				longWaits.Clear();
				runWaits.Clear();
			}
		}

		void CheckReleased(bool a_inSession)
		{
			if (locked && (!Modelled(locked->releaseQuest) || Has(locked->releaseQuest, locked->releaseStage))) {
				Unlock(a_inSession);
			}
		}

		void CheckLock(bool a_inSession)
		{
			CheckReleased(a_inSession);
			if (!locked || !waiting.LockOverdue()) {
				return;
			}
			SetStageHere(locked->releaseQuest, locked->releaseStage);
			++released;
			notices.push_back("Your friends' story step didn't finish; you have your controls back");
			Unlock(a_inSession);
		}

		std::map<std::uint32_t, Quest>                      quests;
		std::set<std::string>                               achievements;
		bool                                                controls = true;
		std::vector<std::string>                            notices;
		std::vector<std::pair<std::uint32_t, std::uint16_t>> skipped;
		std::vector<std::pair<std::uint32_t, std::uint16_t>> history;

		Clock::time_point                                   now = Clock::time_point{} + std::chrono::hours(1);
		Position                                            me;
		FriendAt                                            friendAt;
		StageLog::Queue                                     waiting;
		std::set<std::uint32_t>                             waited;
		std::map<std::uint64_t, Live>                       liveAt;
		struct Offer
		{
			Clock::time_point at;
			std::uint32_t     playerId = 0;
			Clock::time_point seen;      // last judged
			Clock::duration   paused{};  // gaps between judgements longer than OFFER_GAP
		};
		static constexpr auto OFFER_GAP = std::chrono::seconds(2);
		std::map<std::uint64_t, Offer>                      offers;  // follow offers made (when, the friend to go with)
		std::optional<LockHeld>                             locked;
		std::optional<Clock::time_point>                    warnedAt;
		std::map<std::uint32_t, StageLog::Stages>           doneStages;
		StageLog::SetHere                                   setHere;
		std::map<std::uint32_t, bool>                       knownDone;  // last completed state seen per quest
		std::map<std::uint32_t, Clock::time_point>          remoteStageAt;
		std::optional<Clock::time_point>                    reportFrom;
		std::vector<std::pair<std::uint32_t, std::uint16_t>> console;  // set, to run at the end of the poll
		std::vector<std::pair<std::uint32_t, std::uint16_t>> consoleNext;  // ... at the end of the next (consoleLate)
		struct Running
		{
			std::uint32_t     quest = 0;
			std::uint16_t     stage = 0;
			Clock::time_point ends{};
			bool              known = true;  // StoryNatives heard it begin. Not one that goes on after a load
		};
		std::vector<Running>                                     scripts;  // stages' scripts that take their time (Quest::takes)
		std::vector<std::pair<std::uint32_t, Clock::time_point>> showing;  // objectives a stage's script shows a moment later
		StageLog::Unstarted                                 unstarted;
		StageLog::HostStarts                                hostStarts;
		StageLog::QuickSteps                                quickSteps;
		StageLog::FirstReports                              firstReports;
		StageLog::PlayedBack                                playedBack;
		LongScripts::Waits                                  longWaits;
		StageLog::StoppedShort                              stoppedShort;
		StageLog::Outbox<Packet>                            outbox;
		SceneHold::Watch                                    sceneHold;
		ForeignScene::Watch                                 foreign;
		ForeignScene::Starts                                starts;
		std::uint32_t                                       playerScene = 0;       // the scene the player is in (0: none)
		std::uint32_t                                       playerSceneQuest = 0;  // ... and the quest it belongs to
		bool                                                busy = false;
		bool                                                combatHold = false;
		bool                                                inSession = false;
		std::set<std::uint32_t>                             startedHere;
		std::set<std::uint32_t>                             catchingUp;
		std::map<std::uint64_t, Clock::duration>            startHolds;
		std::deque<Baselined>                               baseline;
		bool                                                baselineQueued = false;
		std::optional<Clock::time_point>                    combatSince;
		Clock::time_point                                   lastCombat{};
	};
}
