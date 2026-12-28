#include "game/QuestTallies.h"

#include "game/ConsoleQueue.h"
#include "game/Dialogue.h"
#include "game/Papyrus.h"
#include "game/QuestStageLayout.h"
#include "game/QuestSync.h"
#include "game/StageLog.h"
#include "game/Story.h"
#include "game/WorldSync.h"

#include <array>
#include <chrono>
#include <cstring>
#include <format>
#include <optional>
#include <string>

namespace QuestTallies
{
	namespace
	{
		using namespace QuestTally;
		using RE::BSScript::Variable;

		constexpr auto LOOK_EVERY = std::chrono::milliseconds(250);
		constexpr auto END_AGAIN = std::chrono::seconds(5);  // the stage that ends it asked for once more, if it didn't take

		constexpr std::array<const char*, FATES> FATE_NAMES{ "sent back", "let go", "killed by a player" };

		struct State
		{
			Fates                            known;
			Watch                            watch;
			std::optional<bool>              usable;  // the quest has no stage in the marks' range, and its script the variables
			std::optional<Clock::time_point> endAsked;
		};

		std::array<State, ROWS.size()> states;
		Clock::time_point              nextLook{};

		RE::TESQuest* QuestOf(const Row& a_row)
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			return handler ? handler->LookupForm<RE::TESQuest>(a_row.quest, StageRules::FileName(a_row.file)) : nullptr;
		}

		// The script bound to the quest, by its name.
		RE::BSTSmartPointer<RE::BSScript::Object> ScriptOf(RE::TESQuest* a_quest, std::string_view a_name)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return {};
			}
			const std::string wanted{ a_name };
			const auto&       handles = vm->GetObjectHandlePolicy();
			const auto        handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), a_quest);
			if (handle == handles.EmptyHandle()) {
				return {};
			}
			RE::BSTSmartPointer<RE::BSScript::Object>                                               found;
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto  type = a_object ? a_object->type.get() : nullptr;
				const char* name = type ? type->GetName() : nullptr;
				if (!name || _stricmp(name, wanted.c_str()) != 0) {
					return Papyrus::BOUND_NEXT;
				}
				found = RE::BSTSmartPointer<RE::BSScript::Object>{ a_object };
				return Papyrus::BOUND_DONE;
			} };
			vm->ForEachBoundObject(handle, visit);
			return found;
		}

		// The script's variables, each there and of its type; the script is held with them.
		struct Vars
		{
			RE::BSTSmartPointer<RE::BSScript::Object> script;
			std::array<Variable*, PARTS>              state{};
			Variable*                                 returned = nullptr;
			Variable*                                 freed = nullptr;
			Variable*                                 killed = nullptr;
			Variable*                                 done = nullptr;

			[[nodiscard]] Counts Read() const
			{
				Counts out;
				for (std::size_t part = 0; part < PARTS; ++part) {
					out.state[part] = RE::BSScript::get<std::int32_t>(*state[part]);
				}
				out.returned = RE::BSScript::get<std::int32_t>(*returned);
				out.freed = RE::BSScript::get<std::int32_t>(*freed);
				out.killed = RE::BSScript::get<std::int32_t>(*killed);
				out.done = RE::BSScript::get<bool>(*done);
				return out;
			}

			void Write(const Counts& a_counts) const
			{
				for (std::size_t part = 0; part < PARTS; ++part) {
					*state[part] = a_counts.state[part];
				}
				*returned = a_counts.returned;
				*freed = a_counts.freed;
				*killed = a_counts.killed;
				*done = a_counts.done;
			}
		};

		std::optional<Vars> VarsOf(RE::TESQuest* a_quest, const Row& a_row)
		{
			Vars out;
			out.script = ScriptOf(a_quest, a_row.script);
			if (!out.script) {
				return std::nullopt;
			}
			const auto number = [&](std::string_view a_name) {
				const auto variable = Papyrus::Variable(*out.script, a_name);
				return variable && variable->is<std::int32_t>() ? variable : nullptr;
			};
			bool all = true;
			for (std::size_t part = 0; part < PARTS; ++part) {
				out.state[part] = number(a_row.parts[part].state);
				all = all && out.state[part];
			}
			out.returned = number(a_row.returned);
			out.freed = number(a_row.freed);
			out.killed = number(a_row.killed);
			out.done = Papyrus::Variable(*out.script, a_row.done);
			if (!all || !out.returned || !out.freed || !out.killed || !out.done || !out.done->is<bool>()) {
				return std::nullopt;
			}
			return out;
		}

		// Looked at once a world, as the quest first runs: a stage of its own in the marks' range (a mod's edit of the quest) or
		// a script without these variables, and the row stays off, each player's count their own as before.
		bool Usable(State& a_state, RE::TESQuest* a_quest, const Row& a_row, bool a_vars)
		{
			if (!a_state.usable) {
				const bool clash = std::ranges::any_of(a_quest->stages, [](const RE::TESQuestStage* a_stage) {
					return a_stage && IsMarkNumber(QuestStageLayout::Of(a_stage)->data.index);
				});
				a_state.usable = !clash && a_vars;
				if (!*a_state.usable) {
					REX::WARN("QuestTallies: {:08X}'s count isn't shared: {}", a_quest->GetFormID(),
						clash ? "the quest has stages of its own among the marks' numbers" : std::format("its script {} isn't the game's own", a_row.script));
				}
			}
			return *a_state.usable;
		}

		void Tell(RE::TESQuest* a_quest, const Row& a_row, State& a_state, std::size_t a_part, Fate a_fate)
		{
			if (!a_state.known.Add(a_part, a_fate)) {
				return;
			}
			const auto mark = MarkOf(a_part, a_fate);
			REX::INFO("QuestTallies: {:08X}: {} {} here: told to the session (mark {})", a_quest->GetFormID(), a_row.parts[a_part].state, FATE_NAMES[std::to_underlying(a_fate)], mark);
			QuestSync::ReportMark(a_quest, mark);
		}

		// The line an actor is saying now, 0 for none.
		std::uint32_t LineOf(RE::Actor* a_actor)
		{
			const auto process = a_actor && a_actor->IsTalking() ? a_actor->currentProcess : nullptr;
			const auto high = process ? process->high : nullptr;
			const auto item = high ? high->greetTopic : nullptr;
			return item && item->info ? item->info->GetFormID() : 0;
		}

		// Our player's conversation: the line that lets one of them go, said by either side.
		void WatchLine(const RE::TESQuest* a_quest, const Row& a_row, State& a_state, const Vars& a_vars, Clock::time_point a_now)
		{
			const auto topics = Dialogue::TopicManager();
			if (!topics || !topics->menuOpen) {
				return;
			}
			const auto speaker = topics->speaker.get();
			for (RE::Actor* actor : { static_cast<RE::Actor*>(RE::PlayerCharacter::GetSingleton()), speaker ? speaker->As<RE::Actor>() : nullptr }) {
				const auto line = LineOf(actor);
				if (line == 0 || (line & 0xFF000000) != (a_quest->GetFormID() & 0xFF000000)) {
					continue;
				}
				for (std::size_t part = 0; part < PARTS; ++part) {
					if ((line & 0x00FFFFFF) == a_row.parts[part].freedLine) {
						a_state.watch.Line(part, a_vars.Read().freed, a_now);
					}
				}
			}
		}

		// One a friend sent back: what the line does to them besides the count, so that our player can neither send them back
		// nor kill them again.
		void SentBack(RE::Actor* a_actor)
		{
			const bool ghost = Papyrus::CallMethod(a_actor, "Actor", "SetGhost", true, true);
			const bool blocked = Papyrus::CallMethod(static_cast<RE::TESObjectREFR*>(a_actor), "ObjectReference", "BlockActivation", true, true, false);
			const bool package = Papyrus::CallMethod(a_actor, "Actor", "EvaluatePackage", true, false);
			if (!ghost || !blocked || !package) {
				REX::WARN("QuestTallies: {:08X}, sent back by a friend, isn't wholly so here (ghost {}, blocked {}, package {})", a_actor->GetFormID(), ghost, blocked, package);
			}
		}

		void CompleteShown(const RE::TESQuest* a_quest, const Row& a_row, const Vars& a_vars)
		{
			for (const auto wanted : a_row.objectives) {
				const bool shown = std::ranges::any_of(a_quest->objectives, [&](const auto a_objective) {
					return a_objective && a_objective->index == wanted && static_cast<std::int8_t>(a_objective->state) == StageRules::OBJECTIVE_SHOWN;
				});
				if (shown) {
					Papyrus::CallOn(a_vars.script, "SetObjectiveCompleted", [&](RE::BSScrapArray<Variable>& a_out) {
						a_out = RE::BSScrapArray<Variable>{ 2 };
						a_out[0] = wanted;
						a_out[1] = true;
					});
				}
			}
		}

		void Look(RE::TESQuest* a_quest, const Row& a_row, State& a_state, const Vars& a_vars, bool a_hosting, Clock::time_point a_now)
		{
			auto                                        here = a_vars.Read();
			std::array<RE::NiPointer<RE::TESObjectREFR>, PARTS> refs;
			for (std::size_t part = 0; part < PARTS; ++part) {
				refs[part] = a_quest->GetAliasedRef(a_row.parts[part].alias).get();
				const auto actor = refs[part] ? refs[part]->As<RE::Actor>() : nullptr;
				if (!actor) {
					continue;  // dead or alive can't be told
				}
				if (const auto fate = a_state.watch.See(part, here.state[part], actor->IsDead(false), a_hosting, a_state.known, a_now)) {
					Tell(a_quest, a_row, a_state, part, *fate);
				}
			}
			if (const auto part = a_state.watch.Freed(here.freed, a_now)) {
				Tell(a_quest, a_row, a_state, *part, Fate::kFreed);
			}
			if (!a_state.known.Any() || a_state.watch.Counting()) {
				return;
			}

			auto       now = Reconcile(here, a_state.known);
			const auto check = Check(now);
			now.done = now.done || check.done;
			if (now != here) {
				a_vars.Write(now);
				a_quest->AddChange(RE::CHANGE_TYPES::kQuestScript);
				REX::INFO("QuestTallies: {:08X}'s count here follows the session's: states {}{}{}{}, returned {} (was {}), freed {} (was {}), killed {} (was {}), done {}",
					a_quest->GetFormID(), now.state[0], now.state[1], now.state[2], now.state[3], now.returned, here.returned, now.freed, here.freed, now.killed, here.killed, now.done);
				for (std::size_t part = 0; part < PARTS; ++part) {
					const auto actor = refs[part] ? refs[part]->As<RE::Actor>() : nullptr;
					if (here.state[part] != 1 && now.state[part] == 1 && actor && !actor->IsDead(false) && !a_state.known.Has(part, Fate::kKilled)) {
						SentBack(actor);
					}
				}
			}
			if (check.objectives) {
				CompleteShown(a_quest, a_row, a_vars);
			}
			// As the script sets it, and so reported as our own. Not while friends' stages of the quest still wait to be set
			// here: it may be among them.
			if (check.allSettled && !QuestStageLayout::IsStageDone(a_quest, a_row.ends) && QuestSync::Waiting(a_quest->GetFormID()).empty() &&
				(!a_state.endAsked || a_now - *a_state.endAsked >= END_AGAIN)) {
				a_state.endAsked = a_now;
				REX::INFO("QuestTallies: {:08X}: all four are settled in the session: stage {} set", a_quest->GetFormID(), a_row.ends);
				ConsoleQueue::Run(std::format("setstage {:08X} {}", a_quest->GetFormID(), a_row.ends));
			}
		}
	}

	void OnMark(const Meaning& a_mark, std::uint32_t a_from)
	{
		if (a_mark.kind != Kind::kMark) {
			return;
		}
		auto& state = states[static_cast<std::size_t>(a_mark.row - ROWS.data())];
		if (state.known.Add(a_mark.mark.part, a_mark.mark.fate)) {
			REX::INFO("QuestTallies: quest {:06X}: {} {} in {}", a_mark.row->quest, a_mark.row->parts[a_mark.mark.part].state, FATE_NAMES[std::to_underlying(a_mark.mark.fate)],
				a_from != 0 ? std::format("player {}'s game", a_from) : "the session"s);
		}
	}

	void Frame(bool a_inSession, bool a_hosting)
	{
		if (!a_inSession || !WorldSync::InWorld() || Story::InOpening()) {
			return;
		}
		const auto now = Clock::now();
		const bool look = now >= nextLook;
		if (look) {
			nextLook = now + LOOK_EVERY;
		}
		for (std::size_t i = 0; i < ROWS.size(); ++i) {
			const auto& row = ROWS[i];
			auto&       state = states[i];
			const auto  quest = QuestOf(row);
			if (!quest || (quest->data.flags & StageLog::QUEST_RUNNING) == 0 || !QuestSync::SharesHere(quest)) {
				continue;
			}
			// Each frame only while our player talks: a line may be skipped at once.
			const auto topics = Dialogue::TopicManager();
			if (!look && !(topics && topics->menuOpen)) {
				continue;
			}
			const auto vars = VarsOf(quest, row);
			if (!Usable(state, quest, row, vars.has_value()) || !vars) {
				continue;
			}
			WatchLine(quest, row, state, *vars, now);
			if (look) {
				Look(quest, row, state, *vars, a_hosting, now);
			}
		}
	}

	void Reset()
	{
		states = {};
	}
}
