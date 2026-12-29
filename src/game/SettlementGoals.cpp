#include "game/SettlementGoals.h"

#include "game/GameStop.h"
#include "game/GoalCounts.h"
#include "game/Papyrus.h"
#include "game/QuestStageLayout.h"
#include "game/RadiantSync.h"
#include "game/SaveGuard.h"
#include "game/SaveLoadHold.h"
#include "game/StageLog.h"
#include "game/WorkshopObjectives.h"
#include "game/WorkshopResources.h"
#include "game/WorkshopSync.h"

#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace SettlementGoals
{
	namespace
	{
		using Clock = GoalCounts::Clock;
		using namespace std::chrono_literals;
		using Variable = RE::BSScript::Variable;
		using Script = RE::BSTSmartPointer<RE::BSScript::Object>;

		constexpr auto        LOOK_EVERY = 1s;
		constexpr std::size_t NEW_QUESTS_A_LOOK = 64;  // running quests whose scripts are read for goals the first time, each look

		// The array of WorkshopObjective structs (every script that calls UpdateWorkshopObjectives has it under this name), and
		// the property with the settlement's workbench: WorkshopEventsQuestScript's, and MinRecruitQuestScript's and RRR04Script's.
		constexpr std::string_view                GOALS = "WorkshopObjectives";
		constexpr std::array<std::string_view, 2> BENCHES{ "Alias_Workshop", "Workshop" };

		// A goal as its script holds it, and where it stands now.
		struct Goal
		{
			RE::TESQuest*  quest = nullptr;
			Script         script;
			std::int32_t   index = 0;
			std::int32_t   startStage = 0;
			std::int32_t   doneStage = 0;
			std::int32_t   rating = 0;
			std::int32_t   startingCount = 0;
			bool           useBase = false;
			RE::TESGlobal* count = nullptr;  // the script's own count: read, never written
			RE::TESGlobal* target = nullptr;
			RE::TESGlobal* percent = nullptr;
			Variable       percentObject;  // the global's own script object, for the call that takes it
			std::uint32_t  bench = 0;      // the settlement's workbench, 0 if the script names none
		};

		std::unordered_map<std::uint32_t, float> pluginValues;  // each global's value in the plugins (OnDataReady)

		GoalCounts::Book                  book;
		GoalCounts::Reached               reached;
		std::unordered_set<std::uint32_t> with;       // quests whose scripts hold goals
		std::unordered_set<std::uint32_t> without;    // quests whose scripts hold none
		std::unordered_set<std::uint32_t> refreshed;  // percent globals whose text was brought up to date since the load or the session's end
		std::unordered_set<std::uint32_t> named;      // goals said in the log

		std::unordered_map<std::uint32_t, GoalCounts::Jobs> jobs;  // by workbench: JobsAt's, as of the last look
		Clock::time_point                 nextLook{};
		std::uint32_t                     written = 0;
		std::atomic<std::uint32_t>        putBack = 0;  // on a load's own thread too (BeforeSaveOrLoad), as the book is, which has its own lock
		std::uint32_t                     stagesAsked = 0;

		RE::TESGlobal* GlobalOf(const Variable* a_var)
		{
			if (!a_var || !a_var->is<RE::BSScript::Object>()) {
				return nullptr;
			}
			const auto object = RE::BSScript::get<RE::BSScript::Object>(*a_var);
			// GameScript::HandlePolicy::GetHandleForObject (+109A4F0): a form's handle is 0xFFFF << 32 | its form ID.
			const auto handle = object ? static_cast<std::uint64_t>(object->GetHandle()) : 0;
			return (handle >> 32) == 0xFFFF ? RE::TESForm::GetFormByID<RE::TESGlobal>(static_cast<std::uint32_t>(handle)) : nullptr;
		}

		std::int32_t IntOf(RE::BSScript::Struct& a_struct, std::string_view a_name)
		{
			const auto field = Papyrus::Field(a_struct, a_name);
			return field && field->is<std::int32_t>() ? RE::BSScript::get<std::int32_t>(*field) : 0;
		}

		bool BoolOf(RE::BSScript::Struct& a_struct, std::string_view a_name)
		{
			const auto field = Papyrus::Field(a_struct, a_name);
			return field && field->is<bool>() && RE::BSScript::get<bool>(*field);
		}

		// The workbench in the quest's alias that the script's property names. An alias's handle is its ID << 32 | its quest's
		// form ID (the same function).
		std::uint32_t BenchOf(RE::TESQuest& a_quest, RE::BSScript::Object& a_script)
		{
			for (const auto name : BENCHES) {
				const auto property = Papyrus::Variable(a_script, name);
				if (!property || !property->is<RE::BSScript::Object>()) {
					continue;
				}
				const auto alias = RE::BSScript::get<RE::BSScript::Object>(*property);
				const auto handle = alias ? static_cast<std::uint64_t>(alias->GetHandle()) : 0;
				if (static_cast<std::uint32_t>(handle) != a_quest.GetFormID() || (handle >> 32) >= 0xFFFF) {
					continue;
				}
				if (const auto bench = a_quest.GetAliasedRef(static_cast<std::uint32_t>(handle >> 32)).get()) {
					return bench->GetFormID();
				}
			}
			return 0;
		}

		// The goals of a quest's scripts into a_into. Whether any script is bound to it.
		bool ReadGoals(RE::TESQuest& a_quest, std::vector<Goal>& a_into)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return false;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), &a_quest);
			if (handle == handles.EmptyHandle()) {
				return false;
			}
			// The scripts first, read once the VM's lock of the bound ones is let go (ForEachBoundObject, +211A4A0, calls back under it).
			std::vector<Script>                                                                     scripts;
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				if (a_object) {
					scripts.emplace_back(a_object);
				}
				return Papyrus::BOUND_NEXT;
			} };
			vm->ForEachBoundObject(handle, visit);
			for (const auto& script : scripts) {
				const auto goals = Papyrus::Variable(*script, GOALS);
				if (!goals || !goals->is<RE::BSScript::Array>()) {
					continue;
				}
				const auto array = RE::BSScript::get<RE::BSScript::Array>(*goals);
				if (!array) {
					continue;
				}
				const auto bench = BenchOf(a_quest, *script);
				for (const auto& element : *array) {
					if (!element.is<RE::BSScript::Struct>()) {
						continue;
					}
					const auto row = RE::BSScript::get<RE::BSScript::Struct>(element);
					if (!row) {
						continue;
					}
					Goal goal;
					goal.count = GlobalOf(Papyrus::Field(*row, "currentCount"));
					goal.target = GlobalOf(Papyrus::Field(*row, "maxCount"));
					const auto percent = Papyrus::Field(*row, "percentComplete");
					goal.percent = GlobalOf(percent);
					goal.doneStage = IntOf(*row, "doneStage");
					if (!goal.count || !goal.target || !goal.percent || !GoalCounts::HasDoneStage(goal.doneStage)) {
						continue;  // not counted, no percent to show, or no stage that says it is met
					}
					goal.quest = &a_quest;
					goal.script = script;
					goal.index = IntOf(*row, "index");
					goal.startStage = IntOf(*row, "startStage");
					goal.rating = IntOf(*row, "ratingIndex");
					goal.startingCount = IntOf(*row, "startingCount");
					goal.useBase = BoolOf(*row, "useBaseValue");
					goal.percentObject = *percent;
					goal.bench = bench;
					a_into.push_back(std::move(goal));
				}
			}
			return !scripts.empty();
		}

		// The goals of the quests running here. A quest is read for goals once its scripts are bound, a few new ones a look.
		std::vector<Goal> RunningGoals()
		{
			std::vector<Goal> out;
			const auto        handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return out;
			}
			GoalCounts::NewQuests fresh{ NEW_QUESTS_A_LOOK };
			for (const auto quest : handler->GetFormArray<RE::TESQuest>()) {
				if (!quest || (quest->data.flags & StageLog::QUEST_RUNNING) == 0) {
					continue;
				}
				const auto id = quest->GetFormID();
				const bool known = with.contains(id);
				if (!known && (without.contains(id) || !fresh.Room())) {
					continue;
				}
				const auto before = out.size();
				const bool bound = ReadGoals(*quest, out);
				if (known) {
					continue;
				}
				fresh.Read(bound);
				if (out.size() > before) {
					with.insert(id);
				} else if (bound) {
					without.insert(id);
				}
			}
			return out;
		}

		// This game's rating at the workbench as the goal's script reads it, without what friends' pieces put on it.
		std::optional<float> OwnRating(const Goal& a_goal, GoalCounts::Kind a_kind)
		{
			const auto bench = a_goal.bench ? SaveGuard::LookUp<RE::TESObjectREFR>(a_goal.bench) : nullptr;
			const auto av = WorkshopResources::ValueOf(a_kind);
			if (!bench || bench->IsDeleted() || !av) {
				return std::nullopt;
			}
			const auto& values = static_cast<const RE::ActorValueOwner&>(*bench);
			return a_goal.useBase ? values.GetBaseActorValue(*av) : values.GetActorValue(*av) - values.GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *av);
		}

		// Whether the goal's target is the plugin's, not one this game worked out from its own settlement.
		bool Fixed(const Goal& a_goal, GoalCounts::Kind a_kind)
		{
			const auto plugin = pluginValues.find(a_goal.target->GetFormID());
			return GoalCounts::FixedTarget(plugin != pluginValues.end() && plugin->second == a_goal.target->value, RadiantSync::IsRadiant(a_goal.quest), a_kind);
		}

		// The percent the host's game tells of this very job; none for a goal every game has the same target of.
		std::optional<float> HostsPercent(const Goal& a_goal)
		{
			const auto kind = GoalCounts::KindOf(a_goal.rating);
			return kind && a_goal.bench != 0 && !Fixed(a_goal, *kind) ? GoalCounts::JobPercent(WorkshopSync::HostFigures(a_goal.bench), *kind) : std::nullopt;
		}

		bool StageDone(const Goal& a_goal, std::int32_t a_stage)
		{
			return QuestStageLayout::IsStageDone(a_goal.quest, static_cast<std::uint16_t>(a_stage));
		}

		// One goal for each percent global, the one it shows (GoalCounts::Rank).
		std::vector<Goal> ShownGoals()
		{
			std::vector<Goal>                              out;
			std::vector<int>                               ranks;
			std::unordered_map<std::uint32_t, std::size_t> at;
			for (auto& goal : RunningGoals()) {
				const auto rank = GoalCounts::Rank(StageDone(goal, goal.startStage), HostsPercent(goal).has_value());
				const auto [it, added] = at.try_emplace(goal.percent->GetFormID(), out.size());
				if (added) {
					out.push_back(std::move(goal));
					ranks.push_back(rank);
				} else if (rank > ranks[it->second]) {
					out[it->second] = std::move(goal);
					ranks[it->second] = rank;
				}
			}
			return out;
		}

		std::optional<float> SessionCount(const Goal& a_goal)
		{
			const auto kind = GoalCounts::KindOf(a_goal.rating);
			if (!kind || a_goal.bench == 0) {
				return std::nullopt;
			}
			return GoalCounts::Count(*kind, WorkshopSync::HostFigures(a_goal.bench), Fixed(a_goal, *kind), OwnRating(a_goal, *kind), WorkshopSync::FriendsWorth(a_goal.bench));
		}

		// The goal's objective is shown and neither completed nor failed.
		bool Open(const Goal& a_goal)
		{
			for (const auto objective : a_goal.quest->objectives) {
				if (objective && objective->index == a_goal.index) {
					const auto state = static_cast<std::int32_t>(objective->state);
					return (state & WorkshopObjectives::STATE_SHOWN) != 0 && (state & (WorkshopObjectives::STATE_COMPLETED | WorkshopObjectives::STATE_FAILED)) == 0;
				}
			}
			return false;
		}

		// The quest's texts have the global's value now: Quest.UpdateCurrentInstanceGlobal, as the counting script calls it.
		void RefreshText(const Goal& a_goal)
		{
			Papyrus::CallOn(a_goal.script, "UpdateCurrentInstanceGlobal", [&](RE::BSScrapArray<Variable>& a_out) {
				a_out = RE::BSScrapArray<Variable>{ 1 };
				a_out[0] = a_goal.percentObject;
			});
		}

		// The goal shown again with its new percent, as the counting script shows it to the player whose piece moved it.
		void ShowAgain(const Goal& a_goal)
		{
			Papyrus::CallOn(a_goal.script, "SetObjectiveDisplayed", [&](RE::BSScrapArray<Variable>& a_out) {
				a_out = RE::BSScrapArray<Variable>{ 3 };
				a_out[0] = a_goal.index;
				a_out[1] = true;
				a_out[2] = true;
			});
		}

		std::optional<float> ReadGlobal(std::uint32_t a_global)
		{
			const auto global = RE::TESForm::GetFormByID<RE::TESGlobal>(a_global);
			return global ? std::optional{ global->value } : std::nullopt;
		}

		void WriteGlobal(std::uint32_t a_global, float a_value)
		{
			if (const auto global = RE::TESForm::GetFormByID<RE::TESGlobal>(a_global)) {
				global->value = a_value;
			}
		}

		// A look's read of a global: none once a save or load has begun. A frame that began before a load and is still at work must
		// not put a percent on again once the load's thread has put them back (the hold begins before that, main.cpp).
		std::optional<float> ReadUnlessHeld(std::uint32_t a_global)
		{
			return SaveLoadHold::Global().Held(Clock::now()) ? std::nullopt : ReadGlobal(a_global);
		}

		void PutAllBack(std::string_view a_why)
		{
			const auto back = book.PutBack(ReadGlobal, WriteGlobal);
			if (back > 0) {
				putBack += static_cast<std::uint32_t>(back);
				REX::INFO("SettlementGoals: {}: this game's own percent back on {} settlement goals", a_why, back);
			}
		}
	}

	void OnDataReady()
	{
		if (const auto handler = RE::TESDataHandler::GetSingleton()) {
			for (const auto global : handler->GetFormArray<RE::TESGlobal>()) {
				if (global) {
					pluginValues.emplace(global->GetFormID(), global->value);
				}
			}
		}
	}

	void Frame(bool a_inSession)
	{
		if (!a_inSession && book.Lent() > 0) {
			OnSessionEnded();  // the link is down: nothing to go by
		}
		const auto now = Clock::now();
		if (now < nextLook || GameStop::Now()) {
			return;
		}
		nextLook = now + LOOK_EVERY;
		std::unordered_map<std::uint32_t, GoalCounts::Jobs> open;
		for (const auto& goal : ShownGoals()) {
			if (SaveLoadHold::Global().Held(Clock::now())) {
				return;  // a save or load began beside this frame
			}
			const auto id = goal.percent->GetFormID();
			bool write = false;
			bool say = false;
			if (a_inSession) {
				const bool done = StageDone(goal, goal.doneStage);
				const bool started = StageDone(goal, goal.startStage);
				const auto hosts = started && !done ? HostsPercent(goal) : std::nullopt;
				const auto count = started && !done ? SessionCount(goal) : std::nullopt;
				const auto start = static_cast<float>(goal.startingCount);
				const auto want = hosts ? hosts : count ? std::optional{ GoalCounts::Percent(*count, start, goal.target->value) } : std::nullopt;
				const GoalCounts::Script script{ goal.count->GetFormID(), start, goal.target->value };
				const auto step = book.Look(id, script, want, done, ReadUnlessHeld, WriteGlobal);
				if (step.wrote) {
					++written;
					write = true;
					say = step.say && Open(goal);
					if (named.insert(id).second) {
						const char* name = goal.quest->GetFullName();
						REX::INFO("SettlementGoals: {:08X} '{}' objective {} reads {}% here now, not this game's own {}% ({})", goal.quest->GetFormID(), name ? name : "", goal.index,
							*step.wrote, step.had, done ? "its goal is met" : hosts ? "the host's percent" : WorkshopSync::HostFigures(goal.bench) ? "the host's count" : "friends' pieces with ours");
					}
				}
				if (const auto kind = GoalCounts::KindOf(goal.rating); kind && goal.bench != 0 && started && !done && GoalCounts::IsJobKind(*kind) && !Fixed(goal, *kind) && Open(goal)) {
					open[goal.bench].Set(*kind, GoalCounts::JobWord(goal.percent->value));
				}
				// A radiant's stages are its run's owner's (RadiantSync): never asked for here.
				if (reached.Ask(id, count && *count >= goal.target->value && Open(goal) && !RadiantSync::IsRadiant(goal.quest), now)) {
					const bool asked = Papyrus::CallOn(goal.script, "SetStage", [&](RE::BSScrapArray<Variable>& a_out) {
						a_out = RE::BSScrapArray<Variable>{ 1 };
						a_out[0] = goal.doneStage;
					});
					++stagesAsked;
					REX::INFO("SettlementGoals: {:08X} objective {} is met by the session's count ({} of {}) and no game set its stage: stage {} {}", goal.quest->GetFormID(), goal.index,
						*count, goal.target->value, goal.doneStage, asked ? "set as its script would" : "could not be asked for");
				}
			}
			// The first look since the load or the session's end too: a save keeps the text a quest last had, which may be the session's.
			if (refreshed.insert(id).second || write) {
				RefreshText(goal);
			}
			if (say) {
				ShowAgain(goal);
			}
		}
		jobs = std::move(open);
	}

	GoalCounts::Jobs JobsAt(std::uint32_t a_bench)
	{
		const auto it = jobs.find(a_bench);
		return it != jobs.end() ? it->second : GoalCounts::Jobs{};
	}

	void BeforeSaveOrLoad()
	{
		PutAllBack("before the save or load");
	}

	void OnSessionEnded()
	{
		PutAllBack("out of the session");
		jobs.clear();
		book.Clear();
		reached.Clear();
		refreshed.clear();
		named.clear();
	}

	void OnGameLoaded()
	{
		book.Clear();  // the percents are the loaded save's
		jobs.clear();
		reached.Clear();
		refreshed.clear();
		named.clear();
		with.clear();
		without.clear();
	}

	std::string Describe()
	{
		std::string out = std::format("goals: quests={} lent={} written={} putBack={} stagesAsked={}", with.size(), book.Lent(), written, putBack.load(), stagesAsked);
		for (const auto& goal : RunningGoals()) {
			const auto count = SessionCount(goal);
			const auto kind = GoalCounts::KindOf(goal.rating);
			const auto own = kind ? OwnRating(goal, *kind) : std::nullopt;
			const auto hosts = HostsPercent(goal);
			out += std::format("; {:08X} objective={} bench={:08X} rating={} started={} done={} open={} percent={} ownPercent={} count={} target={} fixed={} own={} session={} friends={} hostPercent={}",
				goal.quest->GetFormID(), goal.index, goal.bench, goal.rating, QuestStageLayout::IsStageDone(goal.quest, static_cast<std::uint16_t>(goal.startStage)),
				QuestStageLayout::IsStageDone(goal.quest, static_cast<std::uint16_t>(goal.doneStage)), Open(goal), goal.percent->value,
				book.Own(goal.percent->GetFormID()).value_or(goal.percent->value), goal.count->value, goal.target->value,
				kind && Fixed(goal, *kind), own ? std::format("{}", *own) : "none", count ? std::format("{}", *count) : "none",
				kind && goal.bench != 0 ? std::format("{}", WorkshopSync::FriendsWorth(goal.bench)[*kind]) : "none", hosts ? std::format("{}", *hosts) : "none");
		}
		return out;
	}
}
