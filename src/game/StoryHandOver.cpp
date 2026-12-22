#include "game/StoryHandOver.h"

#include "Text.h"
#include "game/ConsoleQueue.h"
#include "game/HandOver.h"
#include "game/Hud.h"
#include "game/QuestStageLayout.h"
#include "game/QuestStart.h"
#include "game/QuestSync.h"
#include "game/RadiantSync.h"
#include "game/StoryNatives.h"
#include "game/WorldSync.h"

#include <format>
#include <map>
#include <optional>
#include <utility>

namespace StoryHandOver
{
	namespace
	{
		using HandOver::Held;
		using HandOver::State;
		using HandOver::Word;
		using Protocol::RadiantFill;

		RE::TESQuest* QuestOf(std::uint32_t a_quest) { return RE::TESForm::GetFormByID<RE::TESQuest>(a_quest); }

		std::string PlayerNameOf(std::uint32_t a_quest)
		{
			const auto quest = QuestOf(a_quest);
			const auto name = quest ? quest->GetFullName() : nullptr;
			return name && *name ? std::string{ name } : std::format("{:08X}", a_quest);
		}

		// The game's half of HandOver::Desk.
		struct Game
		{
			std::vector<std::vector<std::uint8_t>>*   outgoing = nullptr;  // while Frame runs
			const std::function<void(std::uint32_t)>* differs = nullptr;

			State StateOf(std::uint32_t a_quest) const
			{
				const auto quest = QuestOf(a_quest);
				if (!quest) {
					return State::kBusy;
				}
				switch (QuestStart::Judge(quest)) {
				case QuestStartRules::Verdict::kStart:
					return State::kStopped;
				case QuestStartRules::Verdict::kRunning:
					return quest->promoteTask ? State::kBusy : State::kRunning;
				case QuestStartRules::Verdict::kRanOnce:
					return State::kOver;
				default:
					return State::kBusy;
				}
			}

			std::string Name(std::uint32_t a_quest) const { return std::format("{:08X} '{}'", a_quest, PlayerNameOf(a_quest)); }

			std::optional<std::uint32_t> Resolve(const RadiantFill& a_fill) const { return RadiantSync::PickHere(a_fill); }

			bool Needs(std::uint32_t a_quest, std::uint32_t a_alias) const { return RadiantSync::MustFill(QuestOf(a_quest), a_alias); }

			std::string StartWithPicks(std::uint32_t a_quest, const std::vector<RadiantFill>& a_fills) const { return RadiantSync::StartWithPicks(QuestOf(a_quest), a_fills); }

			std::string StartOwn(std::uint32_t a_quest) const
			{
				const auto result = QuestStart::Start(QuestOf(a_quest));
				return result.started ? std::string{} : result.why.empty() ? std::string{ "the game refused" } : result.why;
			}

			std::vector<RadiantFill> PicksHere(std::uint32_t a_quest, const std::vector<Protocol::StoryPick>& a_picks) const { return RadiantSync::PicksHere(QuestOf(a_quest), a_picks); }

			std::vector<Held> TakeHeld() const { return StoryNatives::TakeHeld(); }
			void              LetGo(const Held& a_held, bool a_call) const { StoryNatives::LetGo(a_held, a_call); }
			void              SetGate(std::map<std::uint32_t, bool> a_gate) const { StoryNatives::SetGate(std::move(a_gate)); }

			std::vector<std::uint16_t> Done(std::uint32_t a_quest) const
			{
				const auto quest = QuestOf(a_quest);
				return quest ? QuestStageLayout::Done(quest) : std::vector<std::uint16_t>{};
			}

			// What a script here asked for: this game's own stage, shared as any of its play.
			void SetStage(std::uint32_t a_quest, std::uint16_t a_stage) const
			{
				REX::INFO("StoryHandOver: {} stage {} set now, which a script here asked for as the quest waited", Name(a_quest), a_stage);
				ConsoleQueue::Run(std::format("setstage {:08X} {}", a_quest, a_stage));
			}

			void Apply(const Protocol::QuestStage& a_stage, bool a_live) const { QuestSync::Apply(a_stage, a_live); }

			void Stop(std::uint32_t a_quest) const { ConsoleQueue::Run(std::format("stopquest {:08X}", a_quest)); }

			// Stopped, and its last run's fills let go of. A quest that runs once is refused a second start by its alreadyRun
			// (EnsureQuestStarted, +66B440, ID 2207742): the run it stands for is the one that gave way, so it is taken back.
			bool ReadyAgain(std::uint32_t a_quest) const
			{
				const auto quest = QuestOf(a_quest);
				if (!quest || (quest->data.flags & QuestStartRules::ENABLED) != 0 || QuestStartRules::Waits(QuestStart::Judge(quest))) {
					return false;
				}
				quest->alreadyRun = false;
				return StateOf(a_quest) == State::kStopped;
			}

			void Say(Word a_word, std::uint32_t a_quest) const
			{
				const auto key = a_word == Word::kWaits ? "story.picks_wait" : a_word == Word::kRefused ? "story.picks_refused" : "story.picks_differ";
				Hud::Notify(Text::Format(key, { { "quest", PlayerNameOf(a_quest) } }));
			}

			void Log(const std::string& a_text, bool a_warn) const
			{
				if (a_warn) {
					REX::WARN("StoryHandOver: {}", a_text);
				} else {
					REX::INFO("StoryHandOver: {}", a_text);
				}
			}

			void Send(const Protocol::StoryPicks& a_picks) const
			{
				if (outgoing) {
					outgoing->push_back(Protocol::Encode(a_picks, Protocol::MessageType::kReportStoryPicks));
				}
			}

			void Differs(std::uint32_t a_quest) const
			{
				if (differs) {
					(*differs)(a_quest);
				}
			}
		} game;

		HandOver::Desk<Game> desk{ game };
	}

	void SetUs(std::uint32_t a_player) { desk.SetUs(a_player); }

	void SetQuests(const std::vector<Protocol::StoryQuest>& a_shared) { desk.SetQuests(a_shared, Clock::now()); }

	void OnPicks(const Protocol::StoryPicks& a_picks) { desk.OnPicks(a_picks, Clock::now()); }

	void OnPlayerLeft(std::uint32_t a_player) { desk.OnPlayerLeft(a_player); }

	bool Keeps(const Protocol::QuestStage& a_stage, bool a_live) { return desk.Keeps(a_stage, a_live, Clock::now()); }

	void Frame(Clock::time_point a_now, std::vector<std::vector<std::uint8_t>>& a_outgoing, const std::function<void(std::uint32_t)>& a_differs)
	{
		if (desk.Idle() || !WorldSync::InWorld()) {
			return;
		}
		game.outgoing = &a_outgoing;
		game.differs = &a_differs;
		desk.Frame(a_now);
		game.outgoing = nullptr;
		game.differs = nullptr;
	}

	void Alone(Clock::time_point a_now, HandOver::PlanIs a_plan, const std::function<bool(std::uint32_t)>& a_unsure)
	{
		if (WorldSync::InWorld()) {
			desk.Alone(a_now, a_plan, a_unsure);
		}
	}

	void Loaded() { desk.Loaded(Clock::now()); }

	void BeforeSave() { desk.BeforeSave(Clock::now()); }

	std::vector<std::uint8_t> SaveRecord() { return desk.Save(); }

	void LoadRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve) { desk.Load(a_bytes, a_resolve, Clock::now()); }

	void RevertRecord() { desk.Revert(); }

	void Clear() { desk.Clear(); }

	std::string Describe() { return desk.Describe(); }
}
