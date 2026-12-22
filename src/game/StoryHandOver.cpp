#include "game/StoryHandOver.h"

#include "Text.h"
#include "game/HandOver.h"
#include "game/Hud.h"
#include "game/QuestStart.h"
#include "game/QuestSync.h"
#include "game/RadiantSync.h"
#include "game/StoryNatives.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace StoryHandOver
{
	namespace
	{
		using namespace std::chrono_literals;
		using HandOver::Do;
		using HandOver::State;
		using Protocol::RadiantFill;

		constexpr auto        POLL_EVERY = 100ms;
		constexpr auto        TRY_AGAIN = 10s;    // a start the game refused, or whose picks weren't loaded
		constexpr auto        SCRIPT_WAITS = 15s;  // a script held longer goes on without the quest
		constexpr auto        JOB_WAITS = 8s;      // a friend's run of a job whose start their stage made here too
		constexpr std::size_t MAX_KEPT = 1024;

		struct Kept
		{
			Protocol::QuestStage stage;
			bool                 live = false;
		};

		HandOver::Book                                          book;
		std::map<std::uint32_t, std::vector<Protocol::StoryPick>> picksOf;
		std::map<std::uint32_t, std::vector<Kept>>              kept;     // by quest, in the order they came
		std::map<std::uint32_t, Clock::time_point>              nextTry;
		std::set<std::uint32_t>                                 jobs;     // those that run again: their picks come with each run (RadiantSync)
		std::vector<std::pair<StoryNatives::Held, Clock::time_point>> scripts;
		Clock::time_point                                       nextPoll{};
		std::uint32_t                                           told = 0, took = 0, refused = 0, differed = 0, asked = 0;

		RE::TESQuest* QuestOf(std::uint32_t a_quest) { return RE::TESForm::GetFormByID<RE::TESQuest>(a_quest); }

		std::string NameOf(std::uint32_t a_quest)
		{
			const auto quest = QuestOf(a_quest);
			const auto name = quest ? quest->GetFullName() : nullptr;
			return name && *name ? std::string{ name } : std::format("{:08X}", a_quest);
		}

		State StateOf(std::uint32_t a_quest)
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

		std::optional<std::uint32_t> Resolve(const RadiantFill& a_fill) { return RadiantSync::PickHere(a_fill); }

		// The scripts whose start of a quest is held: the call made now, or answered without it.
		void LetGo(std::uint32_t a_quest, bool a_call)
		{
			for (auto it = scripts.begin(); it != scripts.end();) {
				if (it->first.quest != a_quest) {
					++it;
					continue;
				}
				StoryNatives::LetGo(it->first, a_call);
				it = scripts.erase(it);
			}
		}

		// What the script VM's threads go by.
		void Gate()
		{
			std::map<std::uint32_t, bool> gate;
			for (const auto quest : jobs) {
				gate.emplace(quest, false);  // only where a friend's stage starts one: their run of it comes too
			}
			for (const auto quest : book.Quests()) {
				gate.emplace(quest, book.Known(quest) || book.Held(quest) || book.Refused(quest));
			}
			StoryNatives::SetGate(std::move(gate));
		}

		void Start(std::uint32_t a_quest, Clock::time_point a_now)
		{
			if (const auto it = nextTry.find(a_quest); it != nextTry.end() && a_now < it->second) {
				return;
			}
			nextTry[a_quest] = a_now + TRY_AGAIN;
			const auto forced = HandOver::ForcesFor(*book.Fills(a_quest), Resolve);
			if (!forced.refused.empty()) {
				++refused;
				REX::WARN("StoryHandOver: {:08X} '{}' isn't started here: {}", a_quest, NameOf(a_quest), forced.refused);
				Hud::Notify(Text::Format("story.picks_refused", { { "quest", NameOf(a_quest) } }));
				book.Refuse(a_quest);
				kept.erase(a_quest);
				LetGo(a_quest, false);
				return;
			}
			if (!forced.waits.empty()) {
				REX::DEBUG("StoryHandOver: {:08X} waits: {}", a_quest, forced.waits);
				book.CannotYet(a_quest);
				return;
			}
			const auto why = RadiantSync::StartWithPicks(QuestOf(a_quest), forced.forces);
			if (!why.empty()) {
				REX::INFO("StoryHandOver: {:08X} '{}' didn't start here with everybody's picks, asked again in {} s: {}", a_quest, NameOf(a_quest), TRY_AGAIN.count(), why);
				book.CannotYet(a_quest);
				return;
			}
			++took;
			nextTry.erase(a_quest);
			REX::INFO("StoryHandOver: {:08X} '{}' started here with everybody's picks ({})", a_quest, NameOf(a_quest), forced.forces.size());
		}

		void Report(std::uint32_t a_quest, std::vector<std::vector<std::uint8_t>>& a_outgoing)
		{
			Protocol::StoryPicks picks{ 0, a_quest, RadiantSync::PicksHere(QuestOf(a_quest), picksOf[a_quest]) };
			if (picks.fills.empty()) {
				return;
			}
			for (const auto& fill : picks.fills) {
				if (fill.form == Protocol::RADIANT_UNSHARED_REF) {
					REX::INFO("StoryHandOver: {:08X} '{}' alias {} is something this game made for itself: the others' games can't take it, so they don't start the quest", a_quest,
						NameOf(a_quest), fill.alias);
				}
			}
			++told;
			REX::INFO("StoryHandOver: {:08X} '{}' runs here: its {} picks told", a_quest, NameOf(a_quest), picks.fills.size());
			a_outgoing.push_back(Protocol::Encode(picks, Protocol::MessageType::kReportStoryPicks));
		}
	}

	void SetUs(std::uint32_t a_player) { book.SetUs(a_player); }

	void SetQuests(const std::vector<Protocol::StoryQuest>& a_shared)
	{
		std::vector<std::uint32_t> ids;
		picksOf.clear();
		jobs.clear();
		for (const auto& quest : a_shared) {
			if ((quest.flags & Protocol::StoryQuest::kRepeats) != 0) {
				jobs.insert(quest.quest);
			} else if (!quest.picks.empty()) {
				ids.push_back(quest.quest);
				picksOf.emplace(quest.quest, quest.picks);
			}
		}
		book.SetQuests(ids);
		std::erase_if(kept, [&](const auto& e) { return !book.Has(e.first); });
		std::vector<std::uint32_t> gone;
		for (const auto& [script, since] : scripts) {
			if (!book.Has(script.quest) && !jobs.contains(script.quest)) {
				gone.push_back(script.quest);
			}
		}
		for (const auto quest : gone) {
			LetGo(quest, true);
		}
		Gate();
	}

	void OnPicks(const Protocol::StoryPicks& a_picks)
	{
		book.OnPicks(a_picks);
		nextTry.erase(a_picks.quest);
		Gate();
	}

	void OnPlayerLeft(std::uint32_t a_player) { book.OnPlayerLeft(a_player); }

	bool Keeps(const Protocol::QuestStage& a_stage, bool a_live)
	{
		if (!book.Has(a_stage.quest)) {
			return false;
		}
		if (book.Refused(a_stage.quest)) {
			return true;  // it isn't started here: none of its stages is set
		}
		if (const auto state = StateOf(a_stage.quest); !book.Held(a_stage.quest) && !kept.contains(a_stage.quest) && (state == State::kRunning || state == State::kOver)) {
			return false;
		}
		auto& stages = kept[a_stage.quest];
		if (stages.size() < MAX_KEPT) {
			stages.push_back({ a_stage, a_live });
		}
		book.Hold(a_stage.quest, Clock::now());
		return true;
	}

	void Frame(Clock::time_point a_now, std::vector<std::vector<std::uint8_t>>& a_outgoing, const std::function<void(std::uint32_t)>& a_differs)
	{
		if ((picksOf.empty() && jobs.empty()) || !WorldSync::InWorld()) {
			return;
		}
		for (const auto& held : StoryNatives::TakeHeld()) {
			REX::INFO("StoryHandOver: a script's start of {:08X} '{}' waits for everybody's picks", held.quest, NameOf(held.quest));
			scripts.emplace_back(held, a_now);
			if (jobs.contains(held.quest)) {
				continue;
			}
			if (book.Refused(held.quest) || !book.Has(held.quest)) {
				LetGo(held.quest, !book.Has(held.quest));
			} else {
				book.Hold(held.quest, a_now);
			}
		}
		for (auto it = scripts.begin(); it != scripts.end();) {
			if (jobs.contains(it->first.quest)) {
				// Made once a run of it is here, or none came: then this game's own run, shared like any.
				if (StateOf(it->first.quest) != State::kRunning && a_now - it->second < JOB_WAITS) {
					++it;
					continue;
				}
				StoryNatives::LetGo(it->first, true);
				it = scripts.erase(it);
				continue;
			}
			if (a_now - it->second < SCRIPT_WAITS) {
				++it;
				continue;
			}
			REX::INFO("StoryHandOver: the script that starts {:08X} goes on; the quest still waits", it->first.quest);
			StoryNatives::LetGo(it->first, false);
			it = scripts.erase(it);
		}
		if (a_now < nextPoll) {
			return;
		}
		nextPoll = a_now + POLL_EVERY;
		const auto steps = book.Poll(a_now, StateOf);
		for (const auto& step : steps) {
			switch (step.what) {
			case Do::kAsk:
				++asked;
				a_outgoing.push_back(Protocol::Encode(Protocol::StoryPicks{ 0, step.quest }, Protocol::MessageType::kReportStoryPicks));
				REX::INFO("StoryHandOver: nobody's picks for {:08X} '{}' came: may this game pick?", step.quest, NameOf(step.quest));
				break;
			case Do::kReport:
				Report(step.quest, a_outgoing);
				break;
			case Do::kCompare:
				if (const auto alias = HandOver::Differs(*book.Fills(step.quest), RadiantSync::PicksHere(QuestOf(step.quest), picksOf[step.quest]), Resolve)) {
					++differed;
					REX::WARN("StoryHandOver: {:08X} '{}' runs here with another pick than everybody's (alias {}): it isn't shared with this game", step.quest, NameOf(step.quest), *alias);
					Hud::Notify(Text::Format("story.picks_differ", { { "quest", NameOf(step.quest) } }));
					a_differs(step.quest);
				}
				break;
			case Do::kStart:
				Start(step.quest, a_now);
				break;
			case Do::kStartOwn:
				if (const auto it = nextTry.find(step.quest); it != nextTry.end() && a_now < it->second) {
					break;
				}
				nextTry[step.quest] = a_now + TRY_AGAIN;
				if (const auto result = QuestStart::Start(QuestOf(step.quest)); result.started) {
					nextTry.erase(step.quest);
					REX::INFO("StoryHandOver: {:08X} '{}' started here with this game's picks, for everybody", step.quest, NameOf(step.quest));
				} else {
					REX::INFO("StoryHandOver: {:08X} '{}' didn't start here: {}", step.quest, NameOf(step.quest), result.why);
				}
				break;
			case Do::kRelease:
				LetGo(step.quest, true);
				if (const auto it = kept.find(step.quest); it != kept.end()) {
					const auto stages = std::move(it->second);
					kept.erase(it);
					for (const auto& stage : stages) {
						QuestSync::Apply(stage.stage, stage.live);
					}
				}
				break;
			case Do::kWait:
				Hud::Notify(Text::Format("story.picks_wait", { { "quest", NameOf(step.quest) } }));
				REX::INFO("StoryHandOver: {:08X} '{}' starts once its places and people are loaded here", step.quest, NameOf(step.quest));
				break;
			}
		}
		if (!steps.empty()) {
			Gate();
		}
	}

	void Loaded()
	{
		// The scripts held were the last world's. The server's stages come again (QuestSync), so those kept go too.
		static_cast<void>(StoryNatives::TakeHeld());
		scripts.clear();
		kept.clear();
		nextTry.clear();
		book.Loaded();
		Gate();
	}

	void BeforeSave()
	{
		for (const auto& [script, since] : scripts) {
			StoryNatives::LetGo(script, false);
		}
		scripts.clear();
		for (const auto& held : StoryNatives::TakeHeld()) {
			book.Hold(held.quest, Clock::now());
			StoryNatives::LetGo(held, false);
		}
	}

	void Clear()
	{
		StoryNatives::SetGate({});
		for (const auto& held : StoryNatives::TakeHeld()) {
			scripts.emplace_back(held, Clock::now());
		}
		for (const auto& [script, since] : scripts) {
			StoryNatives::LetGo(script, true);
		}
		scripts.clear();
		kept.clear();
		nextTry.clear();
		picksOf.clear();
		jobs.clear();
		book.Clear();
	}

	std::string Describe()
	{
		std::size_t stages = 0;
		for (const auto& [quest, list] : kept) {
			stages += list.size();
		}
		return std::format("picks: quests={} told={} took={} asked={} refused={} differs={} scripts={} stagesKept={}", picksOf.size(), told, took, asked, refused, differed, scripts.size(), stages);
	}
}
