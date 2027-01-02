#include "server/ServerRun.h"

// Quests: stages, stories, rewards, quest terminals, and the deaths quests count.

namespace ServerParts
{
	std::uint64_t ServerRun::questKey(const Protocol::QuestStage& a_stage)
	{
		return (static_cast<std::uint64_t>(a_stage.quest) << 16) | a_stage.stage;
	}

	// The session's quest aliases whose creature died (src/game/QuestAliasDeaths.h) as a_player's game hears them: the host's
	// game without its world's own (a death it reported with no friend near), as it isn't sent its own dead NPCs (hostDeaths).
	std::vector<std::uint8_t> ServerRun::aliasDeathsFor(const Player& a_player)
	{
		return Protocol::Encode(Protocol::QuestAliasDeaths{ questAliasDeaths.For(a_player.local) });
	}

	// The list changed: every welcomed game hears it, each as it should (aliasDeathsFor).
	void ServerRun::tellAliasDeaths()
	{
		for (const auto& [key, other] : players) {
			if (other.welcomed) {
				send(key, aliasDeathsFor(other), true);
			}
		}
	}

	// A run-once quest's creature died in the player's game while nothing shared it (Protocol::QuestAliasDeath): its alias goes
	// on the session's list of the dead as a spawn's does (handleSpawnDeath), under the same rule for a death only the host's
	// world has (friendNear). Not while a live spawn of that alias stands: that one's death is the session's. Judged as any
	// death report is: a quest of a plugin the session has, a place near a joiner, and within a joiner's budget of deaths and
	// their share of the list. The host's own game is the session's world.
	void ServerRun::handleQuestAliasDeath(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeQuestAliasDeath(a_data);
		if (!report) {
			return;
		}
		const auto                 key = report->key;
		const Protocol::ActorDeath death{ .refId = report->spawnId, .x = report->x, .y = report->y, .z = report->z };
		if (!ofSessionPlugin(key.quest)) {
			refusedOnce(a_player, "death of a quest's creature (no plugin of the session's)", std::format("{:08X} alias {}", key.quest, key.alias));
			return;
		}
		if (!a_player.local) {
			if ((death.x != 0.0f || death.y != 0.0f || death.z != 0.0f) && !nearPointLately(a_player, death.x, death.y, death.z, DEATH_REACH)) {
				refusedOnce(a_player, "death of a quest's creature far from them", std::format("{:08X} alias {} at {:.0f},{:.0f},{:.0f}", key.quest, key.alias, death.x, death.y, death.z));
				return;
			}
			if (!spend(a_player, &RateBudget::deaths, Clock::now())) {
				refusedOnce(a_player, "deaths of quest creatures past their budget", std::format("{:08X} alias {} (and any more until it refills)", key.quest, key.alias));
				return;
			}
		}
		const auto live = std::ranges::find_if(spawns, [&](const auto& a_entry) {
			return a_entry.second.kind == Protocol::SpawnKind::kQuestActor && a_entry.second.quest == key.quest && a_entry.second.alias == key.alias;
		});
		if (live != spawns.end()) {
			// The very one, granted as it died there (its game had not heard so): that spawn's death.
			if (live->first == report->spawnId && live->second.playerId == a_player.id) {
				handleSpawnDeath(a_player, death);
			}
			return;
		}
		auto& budget = budgetOf(a_player);
		if (!a_player.local && !questAliasDeaths.Holds(key)) {
			if (budget.aliasDeathsAdded >= MAX_ALIAS_DEATHS_PER_PLAYER) {
				refusedOnce(a_player, "deaths of quest creatures past their share", std::format("{:08X} alias {} (and any more this run)", key.quest, key.alias));
				return;
			}
			++budget.aliasDeathsAdded;
		}
		const bool hostsOwn = a_player.local && !friendNear(a_player, death);
		if (questAliasDeaths.Died(key, hostsOwn)) {
			touched();
			log(std::format("server: quest {:08X}'s creature from alias {} died unshared in player {}'s game: the alias is on the session's list of the dead ({} on it){}", key.quest,
				key.alias, a_player.id, questAliasDeaths.Size(), hostsOwn ? "; the host's world's own, seen by no friend: not told to the host's game" : ""));
			tellAliasDeaths();
		}
	}

	// A player's choice at a quest's terminal (src/game/TerminalRules.h): passed on to the others as theirs, and kept as the
	// session's latest of its row for a joiner.
	void ServerRun::handleTerminalChoice(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto choice = Protocol::DecodeTerminalChoice(a_data);
		if (!choice) {
			return;
		}
		// From a game in the world (a terminal is used there, and the others make a choice only near its maker), at a
		// player's pace at a terminal; a row set once is taken once while the last is fresh (the others' games make it once).
		if (!a_player.hasState) {
			refusedOnce(a_player, "terminal choice before their game said where they are", std::format("row {} = {}", choice->row, choice->value));
			return;
		}
		const auto now = Clock::now();
		if (const auto& kept = terminalChoices[choice->row]; Protocol::TERMINAL_VALUES[choice->row].once && kept && now - kept->at < TERMINAL_CHOICE_LIFE) {
			return;  // it happened already
		}
		if (!budgetOf(a_player).terminalChoices.Take(now)) {
			refusedOnce(a_player, "terminal choices faster than a terminal is used", std::format("row {} = {}", choice->row, choice->value));
			return;
		}
		choice->playerId = a_player.id;
		choice->ageSeconds = 0;
		terminalChoices[choice->row] = TerminalRow{ choice->value, a_player.id, Clock::now() };
		broadcast(Protocol::Encode(*choice, Protocol::MessageType::kTerminalChoice), true, a_player.key);
	}

	void ServerRun::handleQuestDone(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto done = Protocol::DecodeQuestDone(a_data);
		if (!done || !Protocol::IsShareableRef(done->quest)) {
			return;  // a game's own runtime quest is in no other game
		}
		// A completion is told once, at the pace quests are completed: the same quest again soon is a repeat.
		auto&      budget = budgetOf(a_player);
		const auto now = Clock::now();
		if (const auto it = budget.questDoneAt.find(done->quest); it != budget.questDoneAt.end() && now - it->second < QUEST_DONE_AGAIN) {
			refusedOnce(a_player, "quest completed again", std::format("{:08X}", done->quest));
			return;
		}
		if (!budget.questDones.Take(now)) {
			refusedOnce(a_player, "quests completed faster than play completes them", std::format("{:08X}", done->quest));
			return;
		}
		if (budget.questDoneAt.size() >= MAX_QUEST_DONES_KEPT) {
			std::erase_if(budget.questDoneAt, [&](const auto& a_entry) { return now - a_entry.second >= QUEST_DONE_AGAIN; });
			if (budget.questDoneAt.size() >= MAX_QUEST_DONES_KEPT) {
				budget.questDoneAt.clear();
			}
		}
		budget.questDoneAt[done->quest] = now;
		done->playerId = a_player.id;
		broadcast(Protocol::Encode(*done, Protocol::MessageType::kQuestDone), true, a_player.key);
	}

	// A shared quest reward our player's game claimed (RewardBook): kept for the run and sent to everyone else here now, once;
	// one who joins later gets it with their welcome. The same line or stage from another player within
	// RewardBook::SAME_TURN_IN is refused: both turned it in at once, and each game gave its own.
	void ServerRun::handleQuestReward(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeQuestReward(a_data);
		if (!report) {
			return;
		}
		const auto          who = RewardBook::Who(a_player.helloId, a_player.id);
		const auto          now = Clock::now();
		RewardBook::Claimed reward{ report->kind, report->quest, report->source, report->xp, report->items };
		// What no honest turn-in gives, a stage's reward for a stage their game never said it did, or rewards at a pace no
		// turn-ins come at (RewardBook::Gate): refused, and nobody is sent it.
		if (const auto doubt = rewardGate.Check(who, reward, now); doubt != RewardBook::Doubt::kNone) {
			refusedOnce(a_player, std::format("quest reward ({})", RewardBook::Why(doubt)),
				std::format("{:08X} {} {}, {} item(s), {} XP", report->quest, report->kind == Protocol::RewardKind::kLine ? "line" : "stage", report->source, report->items.size(), report->xp));
			return;
		}
		const auto [entry, refusal] = rewardLedger.Add(a_player.id, who, reward, now);
		if (entry) {
			rewardGate.Took(who, reward, now);
		}
		if (!entry) {
			log(std::format("server: player {}'s reward ({:08X} {} {}) refused: {}", a_player.id, report->quest, report->kind == Protocol::RewardKind::kLine ? "line" : "stage",
				report->source, refusal == RewardBook::Ledger::Refusal::kRepeat ? "they reported it already" : "another player turned the same in just before"));
			return;
		}
		log(std::format("server: player {} turned in {:08X} ({} {}): reward {}, {} item(s), {} XP", a_player.id, report->quest, report->kind == Protocol::RewardKind::kLine ? "line" : "stage",
			report->source, entry->id, report->items.size(), report->xp));
		const auto packet = Protocol::Encode(Protocol::QuestReward{ entry->id, a_player.id, report->kind, report->quest, report->source, report->xp, report->items, rewardLedger.Run() },
			Protocol::MessageType::kQuestReward);
		const auto id = entry->id;
		for (const auto& [key, other] : players) {
			if (other.welcomed && key != a_player.key) {
				send(key, packet, true);
				rewardLedger.Sent(id, RewardBook::Who(other.helloId, other.id), Clock::now());
			}
		}
	}

	// The plan is whole: the stages of its quests an earlier run of the session kept count again, and go to everyone here.
	void ServerRun::takeUpStoryStages()
	{
		std::vector<Protocol::QuestStage> back;
		std::erase_if(storyStagesKept, [&](const Protocol::QuestStage& a_stage) {
			if (stories.Judge(a_stage.quest, questOf(a_stage.quest), a_stage.stage, true) != StageAuthority::Refusal::kNone) {
				return false;
			}
			if (questStages.size() < maxWorldEntries && questStageKeys.insert(questKey(a_stage)).second) {
				questStages.push_back(a_stage);
				back.push_back(a_stage);
			}
			return true;
		});
		if (!back.empty()) {
			log(std::format("server: {} stage(s) of quest mods' stories kept from an earlier run of the session count again", back.size()));
		}
		// An official add-on's (Vault-Tec Workshop's) went out with the welcome, before the plan. The games here then, the host's
		// among them, knew the quest for each player's own and let its stages go, so they are told again. One done already is
		// done no second time there.
		const auto told = back.size();
		for (const auto& stage : back) {
			storyStagesTold.insert(questKey(stage));
		}
		for (const auto& stage : questStages) {
			if (const auto* quest = stories.Find(stage.quest); quest && (quest->flags & Protocol::StoryQuest::kOverRows) == 0 && storyStagesTold.insert(questKey(stage)).second) {
				back.push_back(stage);
			}
		}
		if (back.empty()) {
			return;
		}
		if (back.size() > told) {
			log(std::format("server: {} stage(s) the session had before the plan are told again now it shares their quests", back.size() - told));
		}
		Protocol::ForEachChunk(back, Protocol::WORLD_STATE_CHUNK, [&](auto a_first, auto a_last, bool) {
			Protocol::WorldState world;
			world.containerFirstIndex = static_cast<std::uint32_t>(containerChanges.size());
			world.questStages.assign(a_first, a_last);
			broadcast(Protocol::Encode(world), true, 0);
		});
	}

	// The host's game says which built piece an alias of a shared quest holds (common/AliasPieces.h). From the host's own game
	// alone, under the rule and outside the event budget, as its settlers are. A piece told as the host's own (0) is named as the
	// others know it: by who its report came from, or the builder id its world's pieces are kept apart under.
	void ServerRun::handleAliasPiece(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !a_player.local || !options.rules.sharedWorkshop) {
			return;
		}
		auto told = Protocol::DecodeAliasPiece(a_data);
		if (!told || (told->ref != 0 && !stories.Find(told->quest) && !stories.HasPluginOf(told->quest))) {
			return;
		}
		if (told->ref != 0 && told->builder == 0) {
			told->builder = workshop.BuilderOf(a_player.id, a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0, told->ref);
		}
		if (aliasPieces.Take(*told)) {
			broadcast(Protocol::Encode(*told), true, a_player.key);
		}
	}

	// The plan is whole: what the session has of its quests may have been done in another version of their mod, where the numbers
	// may stand for something else. That is set aside, and what was set aside of the version played now counts again
	// (StoryBook::Turn). Where nobody can say in which version stages were done, they are dropped. Not a moment before the plan
	// is whole: one half sent, by a player who leaves, changes nothing. Everyone is
	// told how many began afresh.
	void ServerRun::turnStories()
	{
		std::uint16_t afresh = 0;
		std::vector<std::uint32_t> changed;  // a quest of each plugin that is another version now
		for (const auto& quest : stories.Quests()) {
			const auto is = stories.VersionIs(quest);
			if (is == StoryBook::Is::kSame) {
				continue;
			}
			std::vector<Protocol::QuestStage> old;
			const auto take = [&](std::vector<Protocol::QuestStage>& a_from, bool a_told) {
				std::erase_if(a_from, [&](const Protocol::QuestStage& s) {
					if (s.quest != quest.quest) {
						return false;
					}
					if (a_told) {
						questStageKeys.erase(questKey(s));
						storyStagesTold.erase(questKey(s));
					}
					old.push_back(s);
					return true;
				});
			};
			take(storyStagesKept, false);
			if (is == StoryBook::Is::kChanged) {
				if (std::ranges::none_of(changed, [&](std::uint32_t a_other) { return FormIds::SamePlugin(a_other, quest.quest); })) {
					changed.push_back(quest.quest);
				}
				take(questStages, true);
				storyPicksTold.erase(quest.quest);
			}
			const auto  stages = old.size();
			const auto* picks = stories.Picks(quest.quest);
			const bool  picked = picks && !picks->fills.empty();
			const auto turned = stories.Turn(quest, std::move(old));
			++revision;
			for (const auto& gone : turned.forgotten) {
				log(std::format("server: {:08X}: {} stage(s){} of an older version set aside are forgotten, as more versions' were set aside than are kept", gone.quest, gone.stages.size(),
					gone.picks.fills.empty() ? "" : " and the picks"));
			}
			if (is == StoryBook::Is::kUnknown) {
				if (stages != 0) {
					log(std::format("server: {:08X} is of a session file that doesn't say which version its stages are of: {} stage(s) the session had of it are dropped", quest.quest, stages));
					++afresh;
				}
				continue;
			}
			if (turned.aside) {
				log(std::format("server: {:08X} is another version's than when the session was last played: {} stage(s){} the session had of it are set aside until that version is back", quest.quest, stages, picked ? " and the picks" : ""));
			}
			if (turned.back) {
				log(std::format("server: {:08X} is of a version the session was played in before: {} stage(s){} set aside then count again", quest.quest, turned.back->stages.size(),
					turned.back->picks.fills.empty() ? "" : " and the picks"));
				storyStagesKept.insert(storyStagesKept.end(), turned.back->stages.begin(), turned.back->stages.end());
			} else if (turned.aside) {
				++afresh;
			}
		}
		// The dead creatures of such a plugin's quests, in the plan or not: the alias one is listed under may be someone else's
		// in this version, and a game would kill whoever its quest makes there (QuestAliasDeaths.h). Let go for good, not set
		// aside: at worst one stands alive again.
		if (const auto dead = questAliasDeaths.Forget([&](std::uint32_t a_quest) {
				return std::ranges::any_of(changed, [&](std::uint32_t a_other) { return FormIds::SamePlugin(a_other, a_quest); });
			});
			dead != 0) {
			++revision;
			log(std::format("server: {} dead creature(s) of quests are off the session's list, as their mod is another version's than when they died", dead));
			tellAliasDeaths();
		}
		if (afresh != 0) {
			broadcast(Protocol::Encode(Protocol::StoryOffer{ afresh }, Protocol::MessageType::kStoryAsk), true, 0);
		}
		for (const auto& picks : stories.AllPicks()) {
			if (stories.Find(picks.quest) && storyPicksTold.insert(picks.quest).second) {
				broadcast(Protocol::Encode(picks, Protocol::MessageType::kStoryPicks), true, 0);
			}
		}
	}

	// One quest of the host's plan of quest mods' stories: kept, and told to everyone else as it comes.
	void ServerRun::handleStoryPlan(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		// A plan goes out at once, up to more quests than a second's events: its maker's isn't cut short. It is one plan an ask
		// (StoryBook::Take), and what is refused counts as an event of theirs like any.
		if (!a_player.welcomed || (!a_player.local && !stories.Makes(a_player.id) && !allowEvent(a_player))) {
			return;
		}
		auto quest = Protocol::DecodeStoryQuest(a_data);
		if (!quest) {
			return;
		}
		if (const auto took = stories.Take(*quest, questOf(quest->quest).plugin, a_player.local, a_player.id); took != StoryBook::Took::kYes) {
			static_cast<void>(stories.Makes(a_player.id) && allowEvent(a_player));
			refusedOnce(a_player, std::format("story plan ({})", StoryBook::Why(took)), std::format("{:08X}, {} of {}", quest->quest, quest->index + 1, quest->count));
			return;
		}
		quest->plan = stories.Number();  // every game counts its own plans from 1
		if (quest->IsEnd()) {
			const auto who = a_player.local ? std::string{ "the host" } : std::format("player {}", a_player.id);
			log(quest->count == 0 ? std::format("server: {} shares no quest mods' stories", who) : std::format("server: {} shares {} quest(s) of other plugins", who, quest->count));
		}
		// As the book took it, which leaves out what no rules file may change.
		const auto* taken = quest->IsEnd() ? nullptr : stories.Find(quest->quest);
		if (taken && taken->stages.size() != quest->stages.size()) {
			log(std::format("server: {} stage(s) of {:08X} in the plan are none a rules file may change, and are left out of it", quest->stages.size() - taken->stages.size(), quest->quest));
		}
		broadcast(Protocol::Encode(taken ? *taken : *quest, Protocol::MessageType::kStoryPlan), true, a_player.key);
		if (quest->IsEnd() && quest->count != 0) {
			turnStories();
			takeUpStoryStages();
		}
	}

	// Their game would make the plan (kStoryOffer): only where no game hosts, and asked in turn (the tick).
	void ServerRun::handleStoryOffer(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (allowEvent(a_player) && options.hostIdentity == 0 && options.sharedStory && Protocol::DecodeStoryOffer(a_data)) {
			stories.Offer(a_player.id);
		}
	}

	// The places and people a planned quest picked in the game that started it, or a game's question whether it may pick. The first
	// set is everyone's; one who comes later with another, or with a question, is told that one.
	void ServerRun::handleStoryPicks(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto picks = Protocol::DecodeStoryPicks(a_data);
		if (!picks) {
			return;
		}
		const auto took = stories.TakePicks(*picks, a_player.id);
		if (took == StoryBook::Picked::kRefused) {
			refusedOnce(a_player, "story picks (not those of a quest of the host's plan that runs once)", std::format("{:08X}", picks->quest));
			return;
		}
		const auto packet = Protocol::Encode(*stories.Picks(picks->quest), Protocol::MessageType::kStoryPicks);
		if (took == StoryBook::Picked::kOther) {
			send(a_player.key, packet, true);
			return;
		}
		if (took == StoryBook::Picked::kKept) {
			++revision;  // saved with the session
		}
		log(took == StoryBook::Picked::kKept ? std::format("server: player {}'s picks for quest {:08X} are everyone's", a_player.id, picks->quest) :
											   std::format("server: player {} picks for quest {:08X}", a_player.id, picks->quest));
		storyPicksTold.insert(picks->quest);
		broadcast(packet, true, a_player.key);
		send(a_player.key, packet, true);
	}

	// A planned story's scene or line takes a player somewhere: told to the others, who go with them (each game judges when).
	void ServerRun::handleStoryMove(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto move = Protocol::DecodeStoryMove(a_data);
		if (!move) {
			return;
		}
		if (!stories.TakesMove(*move)) {
			refusedOnce(a_player, "story move (not of a quest of the host's plan, or a rules file keeps the others)", std::format("{:08X} of {:08X}", move->source, move->quest));
			return;
		}
		// Everyone is taken to where it landed: that is where the one who sends it stands, and nowhere else.
		if (move->step == Protocol::StoryStep::kLanded && !nearLately(a_player, move->cell, move->worldspace, move->x, move->y, move->z, STORY_LANDING)) {
			refusedOnce(a_player, "story move (its landing isn't where they are)", std::format("{:08X} of {:08X}: cell {:08X}, worldspace {:08X}", move->source, move->quest, move->cell, move->worldspace));
			return;
		}
		// The end of a wait goes through whatever the budget says: the others would wait for good.
		if (!a_player.local && !(move->IsStage() && !stories.Opens(*move)) && !spend(a_player, &RateBudget::storyMoves, Clock::now())) {
			refusedOnce(a_player, "story moves past their budget", std::format("{:08X} of {:08X} (and any more until it refills)", move->source, move->quest));
			return;
		}
		move->playerId = a_player.id;
		if (move->IsStage() && !stories.TakeStage(a_player.id, *move)) {
			return;
		}
		broadcast(Protocol::Encode(*move, Protocol::MessageType::kStoryMove), true, a_player.key);
	}

	void ServerRun::handleQuestStage(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto stage = Protocol::DecodeQuestStage(a_data);
		if (!stage || !Protocol::IsShareableRef(stage->quest)) {
			return;
		}
		// What no game in play reports, or none but the host's (StageAuthority): taken from nobody else, kept for nobody,
		// and no turn-in of it either.
		if (const auto refusal = stories.Judge(stage->quest, questOf(stage->quest), stage->stage, a_player.local); refusal != StageAuthority::Refusal::kNone) {
			refusedOnce(a_player, std::format("quest stage ({})", StageAuthority::Why(refusal)), std::format("{:08X} stage {}", stage->quest, stage->stage));
			return;
		}
		const auto now = Clock::now();
		const bool known = questStageKeys.contains(questKey(*stage));
		if (!known && !a_player.local && now - a_player.connectedAt < UNDONE_FOR && options.undoneStages.contains({ stage->quest, static_cast<std::uint32_t>(stage->stage) })) {
			log(std::format("server: player {} did {:08X} stage {} before the session went back with the host's save; not taken", a_player.id, stage->quest, stage->stage));
			return;
		}
		// A joiner's new stages within their budget and all joiners' (QUEST_STAGE_BURST); one the session has costs nothing.
		if (!known && !a_player.local && !spend(a_player, &RateBudget::questStages, now)) {
			refusedOnce(a_player, "quest stages past their budget", std::format("{:08X} stage {} (and any more until it refills)", stage->quest, stage->stage));
			return;
		}
		// Theirs to turn in: a stage's reward is taken from a game that said it did the stage (RewardBook::Gate), whoever's
		// report of it the session kept.
		// Not a mark, which is no stage and gives nothing.
		if (!QuestTally::IsMarkNumber(stage->stage)) {
			rewardGate.Stage(RewardBook::Who(a_player.helloId, a_player.id), stage->quest, stage->stage, now);
		}
		if (!withinShare(a_player, kQuestStages)) {
			return;
		}
		if (known) {
			// Kept already: the first report stays, but one kept bare (a session from before stages carried globals,
			// Protocol 70, or a reporter whose game lacked one) takes the globals a later report of it carries, so a
			// joiner's game sets it as the chooser's instead of skipping it. Not told to those in the session (they
			// had it bare); a stage kept with globals keeps them, whatever comes after.
			if (!stage->globals.empty()) {
				const auto kept = std::ranges::find_if(questStages, [&](const Protocol::QuestStage& a_kept) { return a_kept.quest == stage->quest && a_kept.stage == stage->stage; });
				if (kept != questStages.end() && kept->globals.empty()) {
					kept->globals = stage->globals;
					touched();
					log(std::format("server: {:08X} stage {} was kept without its globals; player {}'s report of it fills in {}", stage->quest, stage->stage, a_player.id, kept->globals.size()));
				}
			}
			return;
		}
		if (questStages.size() >= maxWorldEntries) {
			return;
		}
		// Kept without a reporter: a WorldState (and so the session file) carries none, and a stage caught
		// up from the session moves nobody along with whoever did it.
		const bool earlier = stage->playerId == Protocol::QUEST_STAGE_EARLIER;
		stage->playerId = 0;
		questStages.push_back(*stage);
		questStageKeys.insert(questKey(*stage));
		// Who did it, stamped whatever the sender said: a stage that moves the player is only followed by a
		// friend standing with the one who did it. Nobody did an earlier one just now.
		stage->playerId = earlier ? 0 : a_player.id;
		settleChoice(a_player, *stage);
		++budgetOf(a_player).added[kQuestStages];
		noteFill(kQuestStages, questStages.size());
		touched();
		broadcast(Protocol::Encode(*stage, Protocol::MessageType::kQuestStage), true, a_player.key);
	}

	// A radiant quest's run (RadiantRules) is relayed as it comes and not kept: each run has its own fills, and a
	// stage of one run isn't a stage of the next (a radiant runs again and again), so neither goes in the session's
	// state, whose stages are kept once per quest. A player who joins later doesn't share a run already going.
	void ServerRun::handleRadiantStart(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto start = Protocol::DecodeRadiantStart(a_data);
		if (!start) {
			return;
		}
		// A settlement attack's run is the host's game's alone to share (StageAuthority::TakesRadiantStart).
		if (!StageAuthority::TakesRadiantStart(questOf(start->quest), a_player.local)) {
			refusedOnce(a_player, "settlement attack's run (only the host's game shares one)", std::format("{:08X}", start->quest));
			return;
		}
		// The run's origin: the sender, or a player who has left and whose run the sender's game holds.
		if (start->playerId != 0 && start->playerId != a_player.id) {
			const bool here = std::ranges::any_of(players, [&](const auto& a_entry) { return a_entry.second.id == start->playerId; });
			if (!radiantRuns.TakesForOwner({ start->quest, start->playerId, start->serial }, here, StageAuthority::IsAttack(questOf(start->quest)))) {
				return;
			}
		} else {
			start->playerId = a_player.id;
			radiantRuns.Passed({ start->quest, start->playerId, start->serial });
		}
		broadcast(Protocol::Encode(*start, Protocol::MessageType::kRadiantStarted), true, a_player.key);
	}

	void ServerRun::handleRadiantStage(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto stage = Protocol::DecodeRadiantStage(a_data);
		if (!stage) {
			return;
		}
		// A stage of a settlement attack's run only of the host's game's run (StageAuthority::TakesRadiantStage): each game
		// that follows it reports its stages too. The host's game's player ID is its identity's, here now or not.
		if (const auto host = options.hostIdentity != 0 ? identities.find(options.hostIdentity) : identities.end();
			!StageAuthority::TakesRadiantStage(questOf(stage->quest), stage->origin, host != identities.end() ? host->second : 0)) {
			refusedOnce(a_player, "stage of a settlement attack's run that isn't the host's game's", std::format("{:08X} stage {} of player {}'s run", stage->quest, stage->stage, stage->origin));
			return;
		}
		stage->playerId = a_player.id;
		broadcast(Protocol::Encode(*stage, Protocol::MessageType::kRadiantStage), true, a_player.key);
	}
}
