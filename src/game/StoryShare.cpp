#include "game/StoryShare.h"

#include "Config.h"
#include "StageAuthority.h"
#include "Text.h"
#include "game/Downed.h"
#include "game/GameStop.h"
#include "game/Hud.h"
#include "game/InputLayers.h"
#include "game/OpenMenus.h"
#include "game/Party.h"
#include "game/QuestChildren.h"
#include "game/QuestClassifierGame.h"
#include "game/QuestSync.h"
#include "game/RadiantSync.h"
#include "game/RemotePlayers.h"
#include "game/Rides.h"
#include "game/SceneHang.h"
#include "game/ShareWork.h"
#include "game/StageMoves.h"
#include "game/Story.h"
#include "game/StoryHandOver.h"
#include "game/StoryNatives.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <variant>

namespace StoryShare
{
	namespace
	{
		using namespace std::chrono_literals;
		using Clock = StoryRules::Clock;
		using Protocol::MessageType;
		using Protocol::StoryStep;

		constexpr auto        POLL_EVERY = 250ms;    // the moves
		constexpr std::size_t MAX_KEPT = 8192;       // stages kept until their quest is checked
		constexpr int         MAX_TRIES = 5;         // to bring our player beside a doer who landed

		enum class State : std::uint8_t
		{
			kPending,  // not checked yet
			kShared,
			kDiffers,
			kOver,        // shared without the plan, which only lays a rules file over our own rows of it
			kOtherPicks,  // it runs here with other places or people than everybody's
		};

		struct Entry
		{
			Protocol::StoryQuest quest;
			State                state = State::kPending;
		};

		struct Kept
		{
			Protocol::QuestStage stage;
			bool                 live = false;
		};

		struct Goal
		{
			Protocol::StoryMove move;
			int                 tries = 0;
			Clock::time_point   askedAt{};
		};

		std::map<std::uint32_t, Entry> entries;  // this session's plan
		std::uint32_t                  plan = 0;
		std::uint32_t                  revision = 0;  // Revision()
		std::uint16_t                  count = 0;  // the plan's quests, those this game lacks included
		bool                           whole = false;
		ShareWork::Asking              checking;
		std::vector<Kept>              kept;
		std::size_t                    keptDropped = 0;
		std::vector<std::variant<Protocol::RadiantStart, Protocol::RadiantStage>> keptRuns;

		// the host's
		std::optional<std::vector<Protocol::StoryQuest>> made;  // once a start of the game: the load order doesn't change
		std::map<std::uint32_t, std::set<std::string>>   laidBy;  // with it: whose rules are laid over a quest of the game
		bool                                             wasHosting = false, hostOn = false;
		bool                                             offered = false;  // where no game hosts: ours would make the plan
		bool                                             otherHosts = false;  // another player's game does (the welcome's word)
		StoryRules::Maker                                maker;
		std::optional<bool>                              forThisRun;  // the dev command's (SetForThisRun)
		std::uint32_t                                    planNumber = 0;
		ShareWork::Asking                                making;

		// the moves of scenes and lines
		std::size_t                                                            talksKnown = 0;  // that move the players, as the plan lists them
		StoryRules::Own                                                        own;
		StoryRules::Followed                                                   followed;
		StoryRules::Seat                                                       seat;
		SceneHang::Watch                                                       sceneHang;
		std::uint8_t                                                           followedWarn = 0;
		std::optional<Goal>                                                    goal;
		std::uint32_t                                                          followedQuest = 0;
		Clock::time_point                                                      nextPoll{}, nextWatch{}, watchedAt{};
		bool                                                                   unknownSaid = false;
		std::uint32_t                                                          ownMoves = 0, followedMoves = 0, unknownMoves = 0, callsLeftOut = 0;

		// the moves of stages
		StageMoves::Friends friendsStages;
		std::vector<Kept>   behind;  // a friend's lower stage that moves, done after a higher one that waits here for them
		std::uint32_t       stageSerial = 0;

		std::set<std::pair<std::uint64_t, StoryRules::Hold>> waitsSaid;
		std::vector<std::vector<std::uint8_t>>               outgoing;

		std::string PlayerName(std::uint32_t a_id)
		{
			const auto name = RemotePlayers::NameOf(a_id);
			return name.empty() ? Text::Get("quest.a_friend") : name;
		}

		std::string PluginOf(std::uint32_t a_quest)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			const auto file = quest ? quest->GetFile(0) : nullptr;
			return file ? std::string{ file->filename } : std::string{ "?" };
		}

		std::string NameOf(std::uint32_t a_quest)
		{
			const auto  quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			const char* name = quest ? quest->GetFullName() : nullptr;
			return name && *name ? std::string{ name } : std::format("{:08X}", a_quest);
		}

		// Someone of the scene speaks, or our player. A scene made from a template has its actors there (+636070, ID 2206828).
		bool Speaks(const RE::BGSScene* a_scene, const RE::PlayerCharacter* a_player)
		{
			if (a_player->IsTalking()) {
				return true;
			}
			const auto  quest = a_scene->parentQuest;
			const auto* record = a_scene;
			while (record->templateScene) {
				record = record->templateScene;
			}
			for (std::uint32_t k = 0; quest && k < record->actors.size(); ++k) {
				if (const auto ref = quest->GetAliasedRef(record->actors[k]).get(); ref && ref->IsTalking()) {
					return true;
				}
			}
			return false;
		}

		// A menu that has the player's attention, whether or not it stops the game. Neither the screen's fade nor the conversation's is.
		bool AMenuIsOpen()
		{
			using OpenMenus::Menu;
			for (std::uint32_t k = 0; k < static_cast<std::uint32_t>(Menu::kCount); ++k) {
				const auto menu = static_cast<Menu>(k);
				if (menu != Menu::kDialogue && menu != Menu::kFader && OpenMenus::Open(menu)) {
					return true;
				}
			}
			return false;
		}

		// Whether something carries our player: a vertibird, or a mod's own vehicle (RideRules::Carries). Nearly as the IsPlayerRiding
		// condition has it (+CA2D20, ID 2230350): one of the player's interactions is with an actor that is ridden. A
		// passenger's is made for an actor that is the furniture they are in (+BB33A0 ID 2227202, +CDD3C0 ID 2231243), so a chair has
		// none, and nor has a power armor frame, which leaves the state alone set.
		bool Rides(RE::PlayerCharacter* a_player)
		{
			const auto& state = static_cast<const RE::ActorState&>(*a_player);
			return RideRules::Carries(static_cast<std::uint32_t>(state.interactingState), a_player->GetMountHandle().get() != nullptr);
		}

		void WatchScene(Clock::duration a_played)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto scene = player && WorldSync::InWorld() ? player->GetCurrentScene() : nullptr;
			if (!scene) {
				sceneHang.Clear();
				return;
			}
			SceneHang::Seen seen;
			seen.scene = scene->GetFormID();
			seen.phase = scene->currentActivePhase;
			const auto file = scene->parentQuest ? scene->parentQuest->GetFile(0) : nullptr;
			seen.game = !file || StageAuthority::IsOfficialFile(file->filename);
			seen.speaks = Speaks(scene, player);
			seen.menu = OpenMenus::Open(OpenMenus::Menu::kDialogue);
			seen.rides = Rides(player);
			using User = RE::UserEvents::USER_EVENT_FLAG;
			seen.bound = !seen.menu && (!InputLayers::Lets(User::kMovement) || !InputLayers::Lets(User::kLooking) || player->aiControlledPackage || static_cast<int>(player->DoGetSitSleepState()) != 0);
			sceneHang.Advance(seen, AMenuIsOpen() ? Clock::duration{} : a_played);
		}

		// The scene our player is in, if it is another quest's than a_quest: the mission's own doesn't hold its own move, as it may
		// end only by it.
		RE::BGSScene* OthersScene(const RE::PlayerCharacter* a_player, std::uint32_t a_quest)
		{
			const auto scene = a_player->GetCurrentScene();
			const auto of = scene && scene->parentQuest ? scene->parentQuest->GetFormID() : 0u;
			return scene && of != a_quest && scene->GetFormID() != QuestSync::SessionScene() ? scene : nullptr;
		}

		// The scene our player is in, if it stands still and holds no story's move.
		RE::BGSScene* HungScene()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto scene = player ? player->GetCurrentScene() : nullptr;
			return scene && !OpenMenus::Open(OpenMenus::Menu::kDialogue) && sceneHang.Hangs(scene->GetFormID()) ? scene : nullptr;
		}

		void SayHangs(RE::BGSScene* a_scene, std::uint32_t a_for)
		{
			if (!sceneHang.Tell()) {
				return;
			}
			const auto  quest = a_scene->parentQuest;
			const char* sceneName = a_scene->GetFormEditorID();
			const char* questName = quest ? quest->GetFormEditorID() : nullptr;
			REX::WARN("StoryShare: our player's scene {:08X} '{}' of {:08X} '{}' stood still in phase {} for {} s of play, with nobody speaking: it no longer holds the story {:08X}", a_scene->GetFormID(),
				sceneName ? sceneName : "", quest ? quest->GetFormID() : 0u, questName ? questName : "", sceneHang.Phase(), std::chrono::duration_cast<std::chrono::seconds>(sceneHang.Still()).count(), a_for);
		}

		// Whether a scene or line is a quest's. One this game hasn't loaded, since the quest hasn't started here, may be: the
		// doer's game saw it run.
		bool MayBeOf(std::uint32_t a_source, std::uint32_t a_quest)
		{
			QuestChildren::Held held{ RE::TESForm::GetFormByID<RE::TESQuest>(a_quest) };
			const auto          form = RE::TESForm::GetFormByID(a_source);
			if (!form || held.State() == ChildWalk::State::kBusy) {
				return true;
			}
			if (const auto scene = form->As<RE::BGSScene>()) {
				return held.Has(scene);
			}
			const auto line = form->As<RE::TESTopicInfo>();
			return line && held.Has(line);
		}

		// Whether the plan has this stage itself as one that moves the players.
		bool Moves(const Protocol::StoryQuest& a_quest, std::uint16_t a_stage)
		{
			const auto it = std::ranges::find(a_quest.stages, a_stage, &Protocol::StoryStage::stage);
			return it != a_quest.stages.end() && (it->flags & Protocol::StoryStage::kMoves) != 0;
		}

		std::vector<StoryRuns::Stage> MovingOf(std::uint32_t a_quest, std::span<const std::uint16_t> a_stages)
		{
			std::vector<StoryRuns::Stage> moving;
			if (const auto quest = Find(a_quest)) {
				for (const auto stage : a_stages) {
					if (Moves(*quest, stage)) {
						moving.push_back({ a_quest, stage });
					}
				}
			}
			return moving;
		}

		std::vector<std::uint8_t> Word(const StoryRuns::Stage& a_stage, StoryStep a_step)
		{
			Protocol::StoryMove word{ 0, ++stageSerial, a_step, a_stage.quest, a_stage.quest };
			word.stage = a_stage.stage;
			return Protocol::Encode(word, MessageType::kReportStoryMove);
		}

		void Tell(const std::vector<StageMoves::Doer::Told>& a_told)
		{
			for (const auto& [stage, step] : a_told) {
				QuestSync::SendStageWord(stage.quest, Word(stage, step));  // never over our own outgoing: it isn't kept while the link is down
				REX::INFO("StoryShare: our stage {} of {:08X} {}", stage.stage, stage.quest, step == StoryStep::kBegun ? "moves us now: the others go on with it" : "ended without moving us: the others stay where they are");
			}
		}

		// What the hooks go by, from the quests shared here now.
		void Watch()
		{
			talksKnown = 0;
			std::vector<std::uint32_t>                       quests;
			std::map<std::uint32_t, Protocol::StoryQuest>    shared;  // its own copy: asked on the script VM's threads
			std::vector<Protocol::StoryQuest> all;
			for (const auto& [form, entry] : entries) {
				if (entry.state != State::kShared && entry.state != State::kOver) {
					continue;
				}
				quests.push_back(form);
				talksKnown += static_cast<std::size_t>(std::ranges::count_if(entry.quest.talks, [](const Protocol::StoryTalk& t) { return !t.stays; }));
				shared.emplace(form, entry.quest);
				if (entry.state == State::kShared) {
					all.push_back(entry.quest);
				}
			}
			StoryHandOver::SetQuests(all);
			StoryNatives::SetHostsStages(all, otherHosts, std::ranges::any_of(entries, [](const auto& e) { return e.second.state == State::kPending; }));
			std::erase_if(all, [](const Protocol::StoryQuest& q) { return (q.flags & Protocol::StoryQuest::kRepeats) == 0; });
			RadiantSync::SetPlanned(all);
			const auto plans = std::make_shared<const std::map<std::uint32_t, Protocol::StoryQuest>>(std::move(shared));
			StoryNatives::SetPlan(
				std::move(quests),
				[plans](std::uint32_t a_quest, std::uint32_t a_talk) {
					const auto it = plans->find(a_quest);
					return it != plans->end() && it->second.TalkOf(a_talk).stays;
				},
				[plans](std::uint32_t a_quest, std::uint16_t a_stage) {
					const auto it = plans->find(a_quest);
					return it != plans->end() && Moves(it->second, a_stage);
				});
		}

		void ForgetPlan()
		{
			entries.clear();
			++revision;
			talksKnown = 0;
			kept.clear();
			keptRuns.clear();
			count = 0;
			whole = false;
			checking.Reset();
			waitsSaid.clear();
			own.Clear();
			followed.Clear();
			goal.reset();
			StoryHandOver::Clear();
			RadiantSync::SetPlanned({});
			friendsStages.Clear();
			behind.clear();
			StoryNatives::Clear();
		}

		// Whether a higher stage of its quest that moves, which the same player did just now, still waits here: this one was done
		// after it, and a quest's lowest waiting stage is set first.
		bool Waits(const Protocol::QuestStage& a_stage)
		{
			return std::ranges::any_of(QuestSync::Waiting(a_stage.quest), [&](std::uint16_t s) {
				const std::array one{ s };
				return s > a_stage.stage && !MovingOf(a_stage.quest, one).empty() && QuestSync::LiveDoer(a_stage.quest, s) == a_stage.playerId;
			});
		}

		void HostFrame(Clock::time_point a_now)
		{
			if (!made) {
				if (making.Due(a_now) && WorldSync::InWorld()) {
					making.Asked(QuestClassifierGame::MakePlan(
									 [](StoryPlanner::Plan a_plan) {
										 made = std::move(a_plan.quests);
										 laidBy = std::move(a_plan.laidBy);
										 making.Came();
									 },
									 [] { making.Failed(Clock::now()); }),
						a_now);
				}
				return;
			}
			if (maker.Sent()) {
				return;
			}
			// To the server ahead of any stage of theirs (Session takes these packets first).
			maker.Send();
			ForgetPlan();
			plan = ++planNumber;
			// The plan itself stands for the whole run of the game, and what is left out of it may be another list by the next session.
			auto toShare = StoryPlanner::LeaveOut(*made, Config::Get().questModsLeftOut, PluginOf, laidBy);
			for (const auto& [name, n] : toShare.plugins) {
				REX::INFO("StoryShare: {} is left out by sQuestModsLeftOut: {}", name, n ? std::format("{} quests stay each player's own", n) : std::string{ "no quest of the plan is of it" });
			}
			count = static_cast<std::uint16_t>(toShare.quests.size());
			whole = true;
			std::vector<std::uint32_t> ids;
			for (auto& quest : toShare.quests) {
				quest.plan = plan;
				outgoing.push_back(Protocol::Encode(quest, MessageType::kReportStoryPlan));
				const bool over = (quest.flags & Protocol::StoryQuest::kOverRows) != 0;
				if (!over) {
					ids.push_back(quest.quest);
				}
				entries.emplace(quest.quest, Entry{ std::move(quest), over ? State::kOver : State::kShared });
			}
			outgoing.push_back(Protocol::Encode(Protocol::StoryQuest{ plan, count, count }, MessageType::kReportStoryPlan));
			++revision;
			Watch();
			QuestSync::OnStoriesShared(ids, true);
			REX::INFO("StoryShare: the session shares {} quests of other plugins", ids.size());
			if (!ids.empty()) {  // a host with no quest mod has nothing to be told, each time they host
				Hud::Notify(Text::Format("story.host_shares", { { "n", ids.size() } }));
			}
		}

		void Checked(std::uint32_t a_plan, const std::map<std::uint32_t, std::uint64_t>& a_here)
		{
			if (a_plan != plan || !checking.UnderWay()) {
				return;  // another plan came since
			}
			checking.Came();
			// A mod in another version: only the quests that are another there are left out, and those that lead into one.
			std::vector<const Protocol::StoryQuest*> all;
			for (const auto& [form, entry] : entries) {
				if (entry.state != State::kOver) {
					all.push_back(&entry.quest);
				}
			}
			const auto out = StoryRules::LeftOutHere(all, [&](const Protocol::StoryQuest& a_quest) {
				const auto it = a_here.find(a_quest.quest);
				return it != a_here.end() && it->second == a_quest.fingerprint;
			});
			std::map<std::string, std::vector<std::string>> differs;  // the plugin -> its quests, named
			for (const auto& [form, for_] : out) {
				differs[PluginOf(form)].push_back(NameOf(form));
				if (form == for_) {
					REX::INFO("StoryShare: {:08X} '{}' of {} isn't shared: it differs from the host's", form, NameOf(form), PluginOf(form));
				} else {
					REX::INFO("StoryShare: {:08X} '{}' of {} isn't shared: a stage of it starts {:08X} '{}', which differs from the host's", form, NameOf(form), PluginOf(form), for_, NameOf(for_));
				}
			}
			std::vector<std::uint32_t> ids;
			for (auto& [form, entry] : entries) {
				if (entry.state == State::kOver) {
					continue;
				}
				entry.state = out.contains(form) ? State::kDiffers : State::kShared;
				if (entry.state == State::kShared) {
					ids.push_back(form);
				}
			}
			++revision;
			const std::size_t lacks = count > entries.size() ? count - entries.size() : 0;
			REX::INFO("StoryShare: the host shares {} quests of other plugins: {} are the same here, {} differ ({} plugins), {} are of plugins this game hasn't loaded", count, ids.size(),
				all.size() - ids.size(), differs.size(), lacks);
			for (const auto& [plugin, quests] : differs) {
				Hud::Notify(Text::Format("story.differs", { { "mod", plugin }, { "quests", StoryRules::Named(quests) } }));
			}
			if (lacks) {
				Hud::Notify(Text::Format("story.lacks", { { "n", lacks } }));
			}
			if (!ids.empty()) {
				Hud::Notify(Text::Format("story.shares", { { "n", ids.size() } }));
			}
			Watch();
			QuestSync::OnStoriesShared(ids, false);
			for (const auto& stage : std::exchange(kept, {})) {
				if (Shares(stage.stage.quest)) {
					QuestSync::Apply(stage.stage, stage.live);
				}
			}
			for (const auto& run : std::exchange(keptRuns, {})) {
				if (const auto start = std::get_if<Protocol::RadiantStart>(&run)) {
					RadiantSync::OnStart(*start);
				} else {
					RadiantSync::OnStage(std::get<Protocol::RadiantStage>(run));
				}
			}
		}

		void FriendFrame(Clock::time_point a_now)
		{
			if (!whole || !checking.Due(a_now) || !WorldSync::InWorld() || std::ranges::none_of(entries, [](const auto& e) { return e.second.state == State::kPending; })) {
				return;
			}
			std::vector<std::uint32_t> ids;
			for (const auto& [form, entry] : entries) {
				if (entry.state != State::kOver) {
					ids.push_back(form);
				}
			}
			checking.Asked(QuestClassifierGame::Fingerprints(
							   ids, [number = plan](std::map<std::uint32_t, std::uint64_t> a_here) { Checked(number, a_here); },
							   [number = plan] {
								   if (number == plan) {
									   checking.Failed(Clock::now());
								   }
							   }),
				a_now);
		}

		// A quest whose scenes and lines the plan speaks of: one of its own, or one a rules file is laid over.
		const Protocol::StoryQuest* Known(std::uint32_t a_quest)
		{
			const auto* quest = Find(a_quest);
			return quest ? quest : Over(a_quest);
		}

		void Send(const Protocol::StoryMove& a_move)
		{
			outgoing.push_back(Protocol::Encode(a_move, MessageType::kReportStoryMove));
			REX::INFO("StoryShare: our move {} of {:08X} ({:08X}) {}", a_move.serial, a_move.source, a_move.quest,
				a_move.step == StoryStep::kBegun ? "begins: the others come along" : a_move.step == StoryStep::kLanded ? "landed" : "took us nowhere");
		}

		// Our player's own moves, as the natives saw them asked for.
		void OwnMoves(const RE::PlayerCharacter* a_player, bool a_steady, Clock::time_point a_now)
		{
			for (const auto& seen : StoryNatives::Take()) {
				const auto* quest = seen.known ? Known(seen.quest) : nullptr;
				if (!quest) {
					++unknownMoves;
					if (!std::exchange(unknownSaid, true)) {
						REX::INFO("StoryShare: a script moved our player, and it is no fragment of a scene, a line or a stage: nobody is brought along (logged once)");
					}
					continue;
				}
				followed.OwnCall(seen.source, a_now);  // by the time it is told: a friend's move heard of over the load counts from then too
				if (goal && goal->move.source == seen.source) {
					goal.reset();
				}
				if (seen.sessions || seen.source == QuestSync::SessionScene()) {
					continue;  // a scene a friend's stage started here: theirs is the move, and ours goes with it
				}
				if (const auto move = own.Called(seen.quest, seen.source, seen.from, seen.at, a_now)) {
					++ownMoves;
					if (std::ranges::find(quest->talks, seen.source, &Protocol::StoryTalk::form) == quest->talks.end()) {
						REX::INFO("StoryShare: {:08X} wasn't in the plan as one that moves the player: told as it played", seen.source);
					}
					Send(*move);
				}
			}
			if (own.Going()) {
				if (const auto move = own.Poll(StoryNatives::PlaceOf(a_player), a_steady, a_player->IsDead(false) || Downed::IsDown(), a_now)) {
					Send(*move);
				}
			}
			if (const auto left = StoryNatives::TakeLeftOut()) {
				callsLeftOut += left;
				REX::INFO("StoryShare: {} script calls that would have moved our player, or taken their controls or screen, left out of a friend's stage set here", left);
			}
		}

		// What our own stages that move came to. In a session or not: while the link is down the word is kept for its return.
		void OwnStages(Clock::duration a_played, bool a_steady)
		{
			if (const auto player = RE::PlayerCharacter::GetSingleton()) {
				const bool steady = a_steady && player->Get3D();
				Tell(StoryNatives::PollMoves(steady ? a_played : Clock::duration{}, player->IsDead(false) || Downed::IsDown(), steady ? std::optional{ StoryNatives::PlaceOf(player) } : std::nullopt));
			}
		}

		// The friends' stages that move and wait here.
		void FriendsStages(Clock::time_point a_now)
		{
			friendsStages.Tidy(a_now, [](const StoryRuns::Stage& s) {
				const auto waiting = QuestSync::Waiting(s.quest);
				return std::ranges::find(waiting, s.stage) != waiting.end();
			});
			std::vector<Kept> free;
			std::erase_if(behind, [&](const Kept& k) {
				if (Waits(k.stage)) {
					return false;
				}
				free.push_back(k);
				return true;
			});
			for (const auto& k : free) {
				QuestSync::Apply(k.stage, k.live);
			}
		}

		void GoOn(Clock::time_point a_now)
		{
			if (!followed.Pending() && !goal) {
				return;
			}
			const auto hold = HoldNow(followedQuest);
			if (hold == StoryRules::Hold::kNone && GoesPastScene(followedQuest) && followed.LetGo(followedWarn, a_now)) {
				if (const auto player = followed.Player()) {
					Hud::Notify(Text::Format("story.move_begun", { { "player", PlayerName(player) }, { "n", static_cast<int>(followedWarn) } }));
				}
			}
			const auto step = followed.Poll(hold, a_now);
			using Do = StoryRules::Followed::Do;
			switch (step.what) {
			case Do::kWait:
				REX::INFO("StoryShare: the mission's move after player {} waits: {}", step.move.playerId, Text::GetEnglish(StoryRules::HoldText(step.hold)));
				Hud::Notify(Text::Get(StoryRules::HoldText(step.hold)));
				break;
			case Do::kLost:
				REX::INFO("StoryShare: the mission's move after player {} is off: they came nowhere", step.move.playerId);
				Hud::Notify(Text::Format("story.move_lost", { { "player", PlayerName(step.move.playerId) } }));
				break;
			case Do::kGo:
				goal = Goal{ step.move };
				break;
			case Do::kNothing:
				break;
			}
			if (!goal) {
				return;
			}
			if (goal->tries > 0) {
				if (const auto at = Party::TeleportedTo(goal->move.playerId); at && *at >= goal->askedAt) {
					++followedMoves;
					goal.reset();
					return;
				}
				if (Party::Arriving()) {
					return;
				}
			}
			if (hold != StoryRules::Hold::kNone) {
				return;  // asked again once nothing is in the way
			}
			const auto& move = goal->move;
			const auto  left = HungSceneFor(followedQuest);
			if (goal->tries++ >= MAX_TRIES || !(goal->askedAt = a_now, Party::BringTo(move.playerId, move.cell, move.worldspace, { move.x, move.y, move.z }))) {
				REX::WARN("StoryShare: our player couldn't be brought after player {} (cell {:08X}, worldspace {:08X}, {} tries)", move.playerId, move.cell, move.worldspace, goal->tries);
				Hud::Notify(Text::Format("story.move_failed", { { "player", PlayerName(move.playerId) }, { "key", Party::TeleportKeyName() } }));
				goal.reset();
			} else if (left) {
				LeaveScene(*left);
			}
		}
	}

	bool Shares(std::uint32_t a_quest)
	{
		return Find(a_quest) != nullptr;
	}

	const Protocol::StoryQuest* Find(std::uint32_t a_quest)
	{
		if (entries.empty()) {
			return nullptr;
		}
		const auto it = entries.find(a_quest);
		return it != entries.end() && it->second.state == State::kShared ? &it->second.quest : nullptr;
	}

	const Protocol::StoryQuest* Over(std::uint32_t a_quest)
	{
		const auto it = entries.find(a_quest);
		return it != entries.end() && it->second.state == State::kOver ? &it->second.quest : nullptr;
	}

	bool SharesPluginOf(std::uint32_t a_form)
	{
		// The plugin's place in the load order: a light plugin's is the 12 bits after FE.
		const auto place = [](std::uint32_t a_id) { return (a_id >> 24) == 0xFE ? a_id >> 12 : a_id >> 24; };
		return (a_form >> 24) != 0xFF && std::ranges::any_of(entries, [&](const auto& a_entry) {
			return a_entry.second.state == State::kShared && place(a_entry.first) == place(a_form);
		});
	}

	std::uint32_t Revision()
	{
		return revision;
	}

	void Frame(bool a_inSession, bool a_hosting)
	{
		const auto now = Clock::now();
		if (a_hosting && !wasHosting) {
			hostOn = forThisRun.value_or(Config::Get().shareModQuests);  // for the session: read as the hosting starts
		}
		wasHosting = a_hosting;
		QuestClassifierGame::Frame();
		// In a session or not: what a friend's stage left behind here is seen to until its scripts have ended. One that came with a
		// save goes on as that save is played alone, in a game that never had a plan too.
		if (StoryNatives::Active() && WorldSync::InWorld()) {
			StoryNatives::Keep();
		}
		if (now >= nextWatch) {
			const bool plays = WorldSync::InWorld() && !Hud::LoadingScreenUp() && !GameStop::Now();
			const auto played = plays ? (std::min)(Clock::duration{ now - watchedAt }, Clock::duration{ 2 * POLL_EVERY }) : Clock::duration{};
			OwnStages(played, WorldSync::InWorld() && !Hud::LoadingScreenUp());
			if (plays && StoryNatives::Poll(played, [](std::uint32_t q) { return !QuestSync::Waiting(q).empty(); })) {
				Hud::Notify(Text::Get("quest.controls_back"));
			}
			if (a_inSession && !entries.empty()) {
				WatchScene(played);
			} else {
				sceneHang.Clear();
			}
			watchedAt = now;
			nextWatch = now + POLL_EVERY;
		}
		StoryHandOver::Alone(now, !a_inSession ? HandOver::PlanIs::kNone : whole || (a_hosting && !hostOn) ? HandOver::PlanIs::kWhole : HandOver::PlanIs::kUnknown, [](std::uint32_t a_quest) {
			const auto it = entries.find(a_quest);
			return it != entries.end() && it->second.state == State::kPending;
		});
		if (!a_inSession) {
			return;
		}
		StoryNatives::SetSessionScene(QuestSync::SessionScene());
		if (a_hosting) {
			if (hostOn) {
				HostFrame(now);
			}
		} else if (maker.Makes()) {
			HostFrame(now);
		} else {
			if (!std::exchange(offered, true) && forThisRun.value_or(Config::Get().shareModQuests)) {
				outgoing.push_back(Protocol::Encode(Protocol::StoryOffer{}, MessageType::kStoryOffer));  // a hosted session's server takes no notice
			}
			FriendFrame(now);
		}
		if (entries.empty()) {
			return;
		}
		StoryHandOver::Frame(now, outgoing, [](std::uint32_t a_quest) {
			if (const auto it = entries.find(a_quest); it != entries.end()) {
				it->second.state = State::kOtherPicks;
				++revision;
			}
		});
		if (now < nextPoll) {
			return;
		}
		nextPoll = now + POLL_EVERY;
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		const bool world = WorldSync::InWorld();
		if (world) {
			StoryNatives::Keep();
		}
		// Not while something carries them either: the friends would be put where the bird was, in the air. They land as they get off.
		OwnMoves(player, world && !Hud::LoadingScreenUp() && player->Get3D() && !Party::Arriving() && !Rides(player), now);
		GoOn(now);
		FriendsStages(now);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void OnPlan(const Protocol::StoryQuest& a_quest)
	{
		const bool ours = maker.Makes();
		if (!maker.Hears(wasHosting)) {
			return;
		}
		if (ours) {
			REX::INFO("StoryShare: the server has another player's plan: this game goes by that one");
		}
		if (ours || a_quest.plan != plan || (whole && a_quest.count != 0)) {
			ForgetPlan();
			plan = a_quest.plan;
		}
		count = a_quest.count;
		if (a_quest.count == 0) {
			ForgetPlan();
			StoryNatives::SetHostsStages({}, false);
			return;
		}
		if (!a_quest.IsEnd()) {
			entries.insert_or_assign(a_quest.quest, Entry{ a_quest, (a_quest.flags & Protocol::StoryQuest::kOverRows) ? State::kOver : State::kPending });
			++revision;
			return;
		}
		whole = true;
		checking.Reset();
		if (entries.empty()) {  // none of the host's mods is here: nothing to check
			REX::INFO("StoryShare: the host shares {} quests of plugins this game hasn't loaded", count);
			Hud::Notify(Text::Format("story.lacks", { { "n", count } }));
		}
		Watch();  // what is laid over our rows needs no check
	}

	void OnAsk()
	{
		if (maker.Asked(wasHosting)) {
			REX::INFO("StoryShare: no game hosts this session, and the server asks ours for the plan of the quest mods' stories");
			making = making.UnderWay() ? making : ShareWork::Asking{};
		}
	}

	void OnMove(const Protocol::StoryMove& a_move)
	{
		if (a_move.IsStage()) {  // kept though its quest isn't checked here yet: one who joins hears of it before their game has
			REX::INFO("StoryShare: player {}'s stage {} of {:08X} {}", a_move.playerId, a_move.stage, a_move.quest,
				a_move.step == StoryStep::kRuns ? "hasn't moved them yet: it waits here for that" : a_move.step == StoryStep::kBegun ? "moves them now" : "ended without moving them");
			friendsStages.Heard(a_move, Clock::now());
			return;
		}
		const auto* quest = Known(a_move.quest);
		if (!quest) {
			return;
		}
		const auto talk = quest->TalkOf(a_move.source);
		if (talk.stays || !MayBeOf(a_move.source, a_move.quest)) {
			REX::INFO("StoryShare: player {}'s move of {:08X} ({:08X}) isn't followed: {}", a_move.playerId, a_move.source, a_move.quest, talk.stays ? "a rules file" : "that is no scene or line of the quest");
			return;
		}
		REX::INFO("StoryShare: player {}'s move {} of {:08X} ({:08X}) {}", a_move.playerId, a_move.serial, a_move.source, a_move.quest,
			a_move.step == StoryStep::kBegun ? "begins" : a_move.step == StoryStep::kLanded ? "landed" : "ended");
		followedQuest = a_move.quest;
		followedWarn = talk.warn;
		if (followed.Heard(a_move, talk.warn, Clock::now())) {
			Hud::Notify(Text::Format("story.move_begun", { { "player", PlayerName(a_move.playerId) }, { "n", static_cast<int>(talk.warn) } }));
		}
	}

	void OnChanged(std::uint16_t a_quests)
	{
		REX::INFO("StoryShare: {} quests changed since the session was last played: what it had of them is set aside", a_quests);
		Hud::Notify(Text::Format("story.changed", { { "n", a_quests } }));
	}

	void OnPicks(const Protocol::StoryPicks& a_picks)
	{
		StoryHandOver::OnPicks(a_picks);
	}

	bool OtherHosts() { return otherHosts; }

	void OnWelcome(std::uint32_t a_ourId, std::uint32_t a_hostId)
	{
		otherHosts = a_hostId != 0 && a_hostId != a_ourId;
		if (!otherHosts) {
			StoryNatives::SetHostsStages({}, false);
		}
		StoryHandOver::SetUs(a_ourId);
	}

	void BeforeSave()
	{
		StoryHandOver::BeforeSave();
	}

	void BeforeLoad()
	{
		StoryHandOver::Loading();
	}

	void OnPlayerLeft(std::uint32_t a_player)
	{
		StoryHandOver::OnPlayerLeft(a_player);
		followed.Left(a_player);
		if (const auto waited = friendsStages.Left(a_player, Clock::now())) {
			REX::INFO("StoryShare: player {} left while {} stage(s) waited for their move: set here without it", a_player, waited);
		}
	}

	std::optional<std::vector<std::uint8_t>> AheadOf(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto quest = Find(a_quest);
		if (!quest || !Moves(*quest, a_stage) || !StoryNatives::ReportsMove(a_quest, a_stage, StoryRules::RunsOn(*StoryRules::CareOf(*quest, a_stage)))) {
			return std::nullopt;
		}
		REX::INFO("StoryShare: our stage {} of {:08X} hasn't moved us yet: the others wait with it", a_stage, a_quest);
		return Word({ a_quest, a_stage }, StoryStep::kRuns);
	}

	std::uint32_t LiveBy(std::uint32_t a_quest, std::span<const std::uint16_t> a_stages)
	{
		for (const auto& stage : MovingOf(a_quest, a_stages)) {
			if (const auto player = friendsStages.LiveBy(stage)) {
				return player;
			}
		}
		return 0;
	}

	StoryRules::DoersMove DoersMoveOf(std::uint32_t a_quest, std::span<const std::uint16_t> a_stages, std::uint32_t a_player)
	{
		const auto moving = MovingOf(a_quest, a_stages);
		if (!moving.empty() && friendsStages.Behind(moving.front(), a_player)) {
			return StoryRules::DoersMove::kRuns;
		}
		return friendsStages.Of(moving, a_player).what;
	}

	void SayDoerWaits(std::uint32_t a_quest, std::uint16_t a_stage, std::uint32_t a_player)
	{
		using Say = StageMoves::Friends::Say;
		const auto say = friendsStages.Waits({ a_quest, a_stage }, Clock::now());
		if (say == Say::kFirst) {
			REX::INFO("StoryShare: {:08X} stage {} moves the players and waits here until it moves player {}", a_quest, a_stage, a_player);
		} else if (say == Say::kTell) {
			REX::INFO("StoryShare: {:08X} stage {} still waits for player {}: our player is told", a_quest, a_stage, a_player);
			Hud::Notify(Text::Format("story.wait_doer", { { "player", PlayerName(a_player) } }));
		}
	}

	void OnStageSet(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		friendsStages.Done({ a_quest, a_stage });
	}

	void OnPlayerJoined() { StoryHandOver::OnPlayerJoined(); }

	bool Keeps(const Protocol::QuestStage& a_stage, bool a_live)
	{
		const auto it = entries.find(a_stage.quest);
		if (it == entries.end() || it->second.state == State::kOver) {
			return false;
		}
		if (it->second.state == State::kShared) {
			if (StoryHandOver::Keeps(a_stage, a_live)) {
				return true;
			}
			if (!a_live || a_stage.playerId == 0 || !Moves(it->second.quest, a_stage.stage) || !Waits(a_stage)) {
				return false;
			}
			if (behind.size() < MAX_KEPT) {
				REX::INFO("StoryShare: {:08X} stage {} moves the players and was done after a higher one that still waits here: set after it", a_stage.quest, a_stage.stage);
				behind.push_back({ a_stage, a_live });
			}
			return true;
		}
		if (it->second.state == State::kPending) {
			if (kept.size() < MAX_KEPT) {
				kept.push_back({ a_stage, a_live });
			} else if (keptDropped++ == 0) {
				REX::WARN("StoryShare: more than {} stages came before their quests were checked; dropping some", MAX_KEPT);
			}
		}
		return true;
	}

	namespace
	{
		template <class T>
		bool KeepRun(const T& a_message)
		{
			const auto it = entries.find(a_message.quest);
			if (it == entries.end() || it->second.state != State::kPending) {
				return false;  // RadiantSync's to judge: it knows only those shared here
			}
			if (keptRuns.size() < MAX_KEPT) {
				keptRuns.push_back(a_message);
			}
			return true;
		}
	}

	bool Keeps(const Protocol::RadiantStart& a_start) { return KeepRun(a_start); }
	bool Keeps(const Protocol::RadiantStage& a_stage) { return KeepRun(a_stage); }

	StoryRules::Hold HoldNow(std::uint32_t a_quest)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return StoryRules::Hold::kLoading;
		}
		StoryRules::Here here;
		here.opening = Story::InOpening();
		here.loading = !WorldSync::InWorld() || Hud::LoadingScreenUp();
		here.down = player->IsDead(false) || Downed::IsDown();
		here.memory = Party::InMemory();
		here.talking = OpenMenus::Open(OpenMenus::Menu::kDialogue);
		here.flies = ::Rides::OnOthersFlight(a_quest);
		here.scene = OthersScene(player, a_quest) != nullptr;
		const auto hung = here.scene ? HungScene() : nullptr;
		here.hangs = hung != nullptr;
		here.seated = seat.Holds(static_cast<int>(player->DoGetSitSleepState()) != 0, Clock::now());
		here.menu = GameStop::Now();
		const auto hold = StoryRules::HoldOf(here);
		if (hold == StoryRules::Hold::kNone && hung) {
			SayHangs(hung, a_quest);
		}
		return hold;
	}

	std::optional<LeftScene> HungSceneFor(std::uint32_t a_quest)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto hung = player && OthersScene(player, a_quest) ? HungScene() : nullptr;
		return hung && hung->parentQuest ? std::optional{ LeftScene{ hung->parentQuest->GetFormID(), hung->GetFormID() } } : std::nullopt;
	}

	void LeaveScene(const LeftScene& a_left)
	{
		if (StoryNatives::GiveBackOf(a_left.quest, a_left.scene)) {
			Hud::Notify(Text::Get("quest.controls_back"));
		}
	}

	bool GoesPastScene(std::uint32_t a_quest)
	{
		const auto hung = Find(a_quest) ? HungScene() : nullptr;
		if (hung) {
			SayHangs(hung, a_quest);
		}
		return hung != nullptr;
	}

	void SayWaits(std::uint32_t a_quest, std::uint16_t a_stage, StoryRules::Hold a_hold)
	{
		const auto text = StoryRules::HoldText(a_hold);
		if (text.empty() || !waitsSaid.emplace(static_cast<std::uint64_t>(a_quest) << 16 | a_stage, a_hold).second) {
			return;
		}
		REX::INFO("StoryShare: {:08X} stage {} moves our player and waits: {}", a_quest, a_stage, Text::GetEnglish(text));
		Hud::Notify(Text::Get(text));
	}

	void OnGameLoaded()
	{
		// The plan stands: the files are the same. A move under way was the last world's.
		own.Clear();
		sceneHang.Clear();
		followed.Clear();
		goal.reset();
		waitsSaid.clear();
		StoryNatives::Take();
		for (auto& [form, entry] : entries) {
			if (entry.state == State::kOtherPicks) {
				entry.state = State::kShared;  // the loaded world's quest has picks of its own, or none yet: looked at again
			}
		}
		StoryHandOver::Loaded();
		if (!entries.empty()) {
			++revision;
			Watch();
		}
		Tell(StoryNatives::LoadedMoves());  // after QuestSync::Rebaseline, which empties its outbox
		friendsStages.Loaded();
		behind.clear();
	}

	void OnSessionEnded()
	{
		ForgetPlan();
		plan = 0;
		offered = false;
		maker = {};
		outgoing.clear();
		unknownSaid = false;
		making = making.UnderWay() ? making : ShareWork::Asking{};
	}

	void OnServerChanged()
	{
		StoryNatives::SetHostsStages({}, false);
	}

	void SetForThisRun(std::optional<bool> a_on)
	{
		forThisRun = a_on;
	}

	std::string Describe()
	{
		std::size_t shared = 0, pending = 0, differs = 0, over = 0;
		for (const auto& [form, entry] : entries) {
			++(entry.state == State::kShared ? shared : entry.state == State::kPending ? pending : entry.state == State::kOver ? over : differs);
		}
		return std::format("stories: plan={} count={} shared={} pending={} differs={} over={} kept={} making={} talks={} watching={} ownMoves={} followed={} unknownMoves={} leftOut={}", plan, count, shared, pending,
			differs, over, kept.size(), making.UnderWay(), talksKnown, StoryNatives::Watching(), ownMoves, followedMoves, unknownMoves, callsLeftOut) + " " + StoryHandOver::Describe();
	}
}
