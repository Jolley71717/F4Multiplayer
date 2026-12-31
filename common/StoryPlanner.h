#pragma once

#include "CoopRules.h"
#include "QuestClassifier.h"
#include "StoryBook.h"
#include "game/OverRows.h"
#include "StoryWire.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The host's plan of the quest mods' stories (docs/MOD-QUEST-SHARING.md): which quests the session shares, and what each of
// their stages, scenes and lines needs of a friend's game, from the quest classifier's verdicts with the co-op rules files
// (common/CoopRules.h) laid over them. Free of the game: src/game/StoryShare.cpp feeds it.
namespace StoryPlanner
{
	using QuestFacts::Form;

	// The words of a rules file this mod acts on. The others are read, said not to be supported yet, and left out.
	inline constexpr CoopRules::Support SUPPORTED{ CoopRules::Word::kShare, CoopRules::Word::kDontShare, CoopRules::Word::kOwnChoice, CoopRules::Word::kEveryoneMoves,
		CoopRules::Word::kOnlyDoer, CoopRules::Word::kNoMove, CoopRules::Word::kHostile, CoopRules::Word::kNotHostile, CoopRules::Word::kAnyOrder };

	// A hash of what a quest is, equal in two games only if their files of it are (FNV-1a, 64 bits).
	class Hash
	{
	public:
		void Bytes(const void* a_data, std::size_t a_size)
		{
			const auto bytes = static_cast<const unsigned char*>(a_data);
			for (std::size_t k = 0; k < a_size; ++k) {
				_value = (_value ^ bytes[k]) * 0x100000001B3ull;
			}
		}
		void Number(std::uint64_t a_value) { Bytes(&a_value, sizeof(a_value)); }
		void Text(std::string_view a_text)
		{
			Number(a_text.size());
			for (const char c : a_text) {
				const char lower = CoopRules::Detail::Lower(c);  // the game's string pool keeps whichever case came first
				Bytes(&lower, 1);
			}
		}
		std::uint64_t Value() const { return _value; }

	private:
		std::uint64_t _value = 0xCBF29CE484222325ull;
	};

	// A quest of the load order. Every one of them, so a rule can name one the classifier's rule left out.
	struct Quest
	{
		Form                       form = 0;
		std::string                plugin;
		std::uint32_t              local = 0;
		std::string                editorId;
		bool                       story = false;  // the rule takes it for a story
		bool                       today = false;  // shared without a plan already (an official add-on's quest of a shared type): it stays as it is
		std::vector<std::uint16_t> stages;
		std::uint64_t              fingerprint = 0;
		bool                       eachGames = false;  // can run again: every run goes by itself, with what is picked anew for it (PluginFills.h)
		std::vector<Protocol::StoryPick> picks;             // what every game must fill the same (PluginPicks.h)
		bool                       unread = false;          // its plugin's file couldn't be read to its end for how it is filled
		std::string_view           why;                     // why it is taken for no story, when a player might wonder (QuestFilter::WhyNoStory)
	};

	// A scene or a line of a quest, with what its own script does to the player.
	// The verdict on a stage there was no time to read: whatever it may do, everyone is warned as for a move.
	inline QuestClassifier::Verdict OutOfTime()
	{
		QuestClassifier::Verdict late;
		late.unknown = true;
		late.why = "out of time";
		late.travels = "out of time";
		return late;
	}

	struct Talk
	{
		Form                       form = 0;
		Form                       quest = 0;
		std::vector<Form>          scenes;  // a line: those it is said in
		bool                       line = false;
		std::string                editorId;
		std::optional<std::string> travels;
	};

	// One plugin's rules, its own file's or ours, in load order.
	struct Rules
	{
		std::string                  plugin;
		std::vector<std::string>     masters;
		std::string                  from;  // whose file, for the log
		std::vector<CoopRules::Rule> list;
	};

	struct Inputs
	{
		const std::vector<Quest>*                                     quests = nullptr;
		const std::vector<Talk>*                                      talks = nullptr;
		const std::vector<Rules>*                                     rules = nullptr;
		std::function<QuestClassifier::Verdict(Form, std::uint16_t)>  judge;
		// A faction by its ID within a plugin or by its editor ID (a plugin's own first); none if there is no such one.
		std::function<std::optional<Form>(const CoopRules::Record&, std::string_view)> faction;
		std::function<std::string(Form)>                              pluginId;  // "Plugin.esm 0012AB", for the log
		// A record of a loaded plugin by its ID there, whether or not the game has read it: a scene's comes with its quest
		std::function<std::optional<Form>(std::string_view, std::uint32_t)> formOf;
		std::function<std::set<Form>(Form, std::uint16_t)>                  starts;  // the other quests a stage starts or sets (Classifier::Starts)
		// a_dropped: those that close an objective and are no goal, a_harms: what a goal of a count does besides, for the log
		std::function<std::vector<QuestClassifier::Goal>(Form, const std::vector<int>&, std::vector<QuestClassifier::NoGoal>& a_dropped, std::vector<QuestClassifier::NoGoal>& a_harms)> goals;  // of these stages (Classifier::Goals)
	};

	struct Plan
	{
		std::vector<Protocol::StoryQuest> quests;  // numbered, `plan` left 0
		std::vector<std::string>          notes;   // for the log
		std::map<Form, std::set<std::string>> laidBy;  // a quest shared without a plan (kOverRows): the plugins whose rules are laid over it
	};

	// A plan without the plugins the host leaves out (sQuestModsLeftOut), numbered anew, and how many quests each named plugin
	// had in it: 0 for a name that is of no quest of the plan.
	struct LeftOut
	{
		std::vector<Protocol::StoryQuest>                quests;
		std::vector<std::pair<std::string, std::size_t>> plugins;
	};

	inline LeftOut LeaveOut(std::vector<Protocol::StoryQuest> a_quests, const std::vector<std::string>& a_plugins, const std::function<std::string(Form)>& a_pluginOf,
		const std::map<Form, std::set<std::string>>& a_laidBy = {})
	{
		LeftOut result;
		for (const auto& name : a_plugins) {
			if (std::ranges::none_of(result.plugins, [&](const auto& p) { return CoopRules::Detail::Same(p.first, name); })) {
				result.plugins.emplace_back(name, std::size_t{ 0 });
			}
		}
		for (auto& quest : a_quests) {
			// what is laid over a quest of the game goes with the plugin that lays it, never with the quest's own
			const auto by = a_laidBy.find(quest.quest);
			const auto of = by != a_laidBy.end() ? by->second : std::set<std::string>{ a_pluginOf(quest.quest) };
			const auto it = std::ranges::find_if(result.plugins, [&](const auto& p) { return std::ranges::any_of(of, [&](const auto& plugin) { return CoopRules::Detail::Same(p.first, plugin); }); });
			if (it != result.plugins.end()) {
				++it->second;
				continue;
			}
			quest.index = static_cast<std::uint16_t>(result.quests.size());
			result.quests.push_back(std::move(quest));
		}
		for (auto& quest : result.quests) {
			quest.count = static_cast<std::uint16_t>(result.quests.size());
		}
		return result;
	}

	namespace Detail
	{
		using CoopRules::PartKind;
		using CoopRules::Record;
		using CoopRules::Rule;
		using CoopRules::Word;

		// A rule as laid over one quest: with the file it came from.
		struct Laid
		{
			std::vector<Rule>         rules;
			std::vector<const Rules*> from;

			const Rules* From(const Rule* a_rule) const { return from[static_cast<std::size_t>(a_rule - rules.data())]; }
		};

		inline bool Names(const Record& a_record, std::string_view a_own, std::string_view a_plugin, std::uint32_t a_local, std::string_view a_editorId)
		{
			if (!CoopRules::Detail::Same(a_record.plugin.empty() ? a_own : std::string_view{ a_record.plugin }, a_plugin)) {
				return false;
			}
			return a_record.local ? *a_record.local == a_local : CoopRules::Detail::Same(a_record.editorId, a_editorId);
		}

		inline const Rule* Of(const std::vector<const Rule*>& a_rules, CoopRules::Group a_group)
		{
			const auto it = std::ranges::find_if(a_rules, [&](const Rule* r) { return CoopRules::InfoOf(r->word).group == a_group; });
			return it == a_rules.end() ? nullptr : *it;
		}

		inline std::string Said(const Rule& a_rule, const Rules& a_from)
		{
			return std::format("{} line {}: {}{}", a_from.from, a_rule.line, CoopRules::InfoOf(a_rule.word).name, a_rule.reason.empty() ? "" : " (" + a_rule.reason + ")");
		}
	}

	inline Plan Make(const Inputs& a_in)
	{
		using namespace Detail;
		using CoopRules::Group;
		Plan       plan;
		const auto note = [&](std::string a_text) { plan.notes.push_back(std::move(a_text)); };

		// Each rule to its quest. A quest's own plugin's rules come first, so another plugin's win between equals.
		std::vector<Laid> laid(a_in.quests->size());
		for (const bool own : { true, false }) {
			for (const auto& file : *a_in.rules) {
				for (const auto& rule : file.list) {
					const bool others = !rule.quest.plugin.empty() && !CoopRules::Detail::Same(rule.quest.plugin, file.plugin);
					if (others == own) {
						continue;
					}
					if (others && std::ranges::none_of(file.masters, [&](const std::string& m) { return CoopRules::Detail::Same(m, rule.quest.plugin); })) {
						note(std::format("{} left out: {} is no master of {}", Said(rule, file), rule.quest.plugin, file.plugin));
						continue;
					}
					const auto it = std::ranges::find_if(*a_in.quests, [&](const Quest& q) { return Names(rule.quest, file.plugin, q.plugin, q.local, q.editorId); });
					if (it == a_in.quests->end()) {
						note(std::format("{} left out: no such quest", Said(rule, file)));
						continue;
					}
					if (!StoryBook::MayHold(it->plugin) && !others) {
						note(std::format("{} left out: {}'s quests go by this mod's own rows, but for what another plugin's file says of one", Said(rule, file), it->plugin));
						continue;
					}
					if (rule.part.kind == PartKind::kAll && rule.word == Word::kShare && (it->today || !StoryBook::MayHold(it->plugin))) {
						note(std::format("{} left out: {} {}", Said(rule, file), it->editorId, it->today ? "is shared already" : "isn't a quest this mod shares by its stages"));
						continue;
					}
					if (!it->today && !StoryBook::MayHold(it->plugin)) {
						note(std::format("{} left out: {} isn't shared by its stages, so there is nothing to lay it over", Said(rule, file), it->editorId));
						continue;
					}
					if (rule.part.kind == PartKind::kStages && std::ranges::none_of(it->stages, [&](std::uint16_t s) { return CoopRules::OnStage(rule.part, s); })) {
						note(std::format("{} left out: {} has no such stage", Said(rule, file), it->editorId));
						continue;
					}
					if (others) {
						note(std::format("{}, laid over {}'s quest {}", Said(rule, file), it->plugin, it->editorId));
					}
					auto& l = laid[static_cast<std::size_t>(it - a_in.quests->begin())];
					l.rules.push_back(rule);
					l.from.push_back(&file);
				}
			}
		}

		std::size_t left = 0;
		for (std::size_t k = 0; k < a_in.quests->size(); ++k) {
			const auto& quest = (*a_in.quests)[k];
			const auto& rules = laid[k];
			const bool  over = quest.today || !StoryBook::MayHold(quest.plugin);  // shared without a plan: only what a file lays over it
			if (quest.stages.empty() || (over && rules.rules.empty())) {
				continue;
			}
			const auto  whole = CoopRules::Counting(rules.rules, [](const Rule& r) { return r.part.kind == PartKind::kAll; });
			const auto* sharing = Of(whole, Group::kSharing);
			const auto  name = std::format("{} {}", quest.plugin, quest.editorId.empty() ? std::format("{:06X}", quest.local) : quest.editorId);
			if (!over && quest.unread) {
				if (quest.story || !rules.rules.empty()) {
					note(std::format("{} isn't shared: its plugin's file couldn't be read for what it picks as it starts", name));
				}
				continue;
			}
			if (!over && quest.picks.size() > Protocol::MAX_STORY_PICKS) {
				note(std::format("{} isn't shared: {} of its places and people would have to be the same in every game, more than can be handed over", name, quest.picks.size()));
				continue;
			}
			const bool  shares = over || (sharing ? sharing->word == Word::kShare : quest.story);
			if (!over && sharing && shares != quest.story) {
				note(std::format("{} {} by {}", name, shares ? "is shared" : "is not shared", Said(*sharing, *rules.From(sharing))));
			}
			if (!shares) {
				if (!quest.why.empty() && !sharing) {
					note(std::format("{} isn't shared, it is each player's own: {}", name, quest.why));
				}
				if (!rules.rules.empty() && !sharing) {
					note(std::format("{} isn't shared, so its {} rule(s) do nothing", name, rules.rules.size()));
				}
				continue;
			}
			if (plan.quests.size() == Protocol::MAX_STORY_QUESTS) {
				++left;
				continue;
			}
			Protocol::StoryQuest out;
			out.quest = quest.form;
			if (over) {
				out.flags |= Protocol::StoryQuest::kOverRows;
			} else {
				out.fingerprint = quest.fingerprint;
				out.picks = quest.picks;
			}
			if (!over && quest.eachGames) {
				out.flags |= Protocol::StoryQuest::kRepeats;
				note(std::format("{} runs again and again: every run goes by itself, with the {} places and people its game picks", name, out.picks.size()));
			} else if (!out.picks.empty()) {
				note(std::format("{}: the game that starts it picks {} of its places and people for everyone", name, out.picks.size()));
			}
			out.flags |= std::ranges::any_of(whole, [](const Rule* r) { return r->word == Word::kAnyOrder; }) ? Protocol::StoryQuest::kAnyOrder : std::uint8_t{ 0 };

			if (const auto* r = Of(whole, Group::kMoving); over || (r && r->word != Word::kEveryoneMoves)) {
				out.flags |= Protocol::StoryQuest::kTalksStay;
			}

			auto stages = quest.stages;
			std::ranges::sort(stages);
			stages.erase(std::ranges::unique(stages).begin(), stages.end());
			const auto file = over ? StageRules::FileOf(quest.plugin) : std::nullopt;
			if (over && sharing && sharing->word != Word::kShare) {
				if (const auto why = file ? OverRows::NoOwn(*file, quest.local, std::nullopt) : std::string_view{}; !why.empty()) {
					note(std::format("{}: {} left out: {}", name, Said(*sharing, *rules.From(sharing)), why));
				} else {
					out.flags |= Protocol::StoryQuest::kOwn;
					note(std::format("{} is each player's own by {}", name, Said(*sharing, *rules.From(sharing))));
				}
			}
			std::size_t unlisted = 0;
			for (const auto stage : stages) {
				Protocol::StoryStage s;
				s.stage = stage;
				auto       counting = CoopRules::Counting(rules.rules, [&](const Rule& r) { return CoopRules::OnStage(r.part, stage); });
				if (const auto* r = Of(counting, Group::kSharing); over && r && r->part.kind == PartKind::kAll) {
					if (out.flags & Protocol::StoryQuest::kOwn) {
						continue;  // set in nobody else's game, whatever else is said of it
					}
					std::erase(counting, r);  // shared already, or left out above: nothing to say of a stage, and it lifts nothing of our rows
				}
				const auto said = [&](const Rule& r) { return std::format("{} stage {}: {}", name, stage, Said(r, *rules.From(&r))); };
				const auto* row = file ? StageRules::Find(*file, quest.local, stage) : nullptr;
				if (over) {
					if (counting.empty()) {
						continue;  // our rows', whole
					}
					const auto* share = Of(counting, Group::kSharing);
					const bool  lifts = share && share->word == Word::kShare;
					if (const auto why = file ? OverRows::Refuses(*file, quest.local, stage, lifts) : std::string_view{}; !why.empty()) {
						if (std::ranges::any_of(counting, [](const Rule* r) { return r->part.kind == PartKind::kStages; })) {  // a rule on the whole quest leaves it out unsaid
							note(std::format("{} left out: {}", said(*counting.front()), why));
						}
						continue;
					}
					if (const auto why = share && !lifts && file ? OverRows::NoOwn(*file, quest.local, stage) : std::string_view{}; !why.empty()) {
						note(std::format("{} left out: {}", said(*share), why));
						continue;
					}
					if (row && (row->flags & (StageRules::kPays | StageRules::kStory))) {
						note(said(*share) + ", so the others' games run it too, which our own row keeps from them");
					}
					if (row && (row->flags & StageRules::kMoves) && !Of(counting, Group::kMoving)) {
						s.flags |= Protocol::StoryStage::kRowMoves;
					}
					s.waits = row ? row->wait : std::uint16_t{ 0 };
				}
				const auto verdict = over ? QuestClassifier::Verdict{} : a_in.judge(quest.form, stage);
				if (a_in.starts && !over) {
					for (const auto other : a_in.starts(quest.form, stage)) {
						if (std::ranges::find(out.starts, other) == out.starts.end()) {
							out.starts.push_back(other);
						}
					}
				}
				if (verdict.travels) {
					s.flags |= Protocol::StoryStage::kMoves;
				} else if (verdict.moves) {
					s.flags |= Protocol::StoryStage::kTakes;
				}
				for (const auto& turned : verdict.hostile) {
					if (turned.faction && std::ranges::find(s.factions, turned.faction) == s.factions.end() && s.factions.size() < Protocol::MAX_STORY_FACTIONS) {
						s.factions.push_back(turned.faction);
					}
				}
				if (!over) {
					s.waits = static_cast<std::uint16_t>(std::clamp<int>(verdict.wait, 0, 65535));
				}
				bool       ruled = false;  // a file says what it does, where the classifier couldn't
				if (const auto* r = Of(counting, Group::kMoving)) {
					ruled = true;
					constexpr std::uint8_t GUARDS = Protocol::StoryStage::kMoves | Protocol::StoryStage::kTakes;
					if (r->word == Word::kEveryoneMoves) {
						s.flags = static_cast<std::uint8_t>((s.flags & ~GUARDS) | Protocol::StoryStage::kMoves);
						s.warn = static_cast<std::uint8_t>(r->warn.value_or(s.warn));
					} else if (r->word == Word::kNoMove) {
						s.flags = static_cast<std::uint8_t>(s.flags & ~GUARDS);
						note(said(*r) + ", so nobody is warned of it");
					} else {
						s.flags = static_cast<std::uint8_t>((s.flags & ~GUARDS) | Protocol::StoryStage::kOnlyDoer);
						note(said(*r) + ", so the others' games run nothing of it");
					}
				}
				if (const auto* r = Of(counting, Group::kFighting)) {
					if (r->word == Word::kNotHostile) {
						s.factions.clear();
						if (over) {
							s.flags |= Protocol::StoryStage::kCalm;
						}
						note(said(*r) + ", so it waits for nobody");
					} else {
						if (r->whenQuest.Named()) {
							note(said(*r) + ": when= isn't supported yet, so it always waits");
						}
						const auto faction = r->faction.Named() ? a_in.faction(r->faction, rules.From(r)->plugin) : std::nullopt;
						if (faction && std::ranges::find(s.factions, *faction) == s.factions.end() && s.factions.size() < Protocol::MAX_STORY_FACTIONS) {
							s.factions.push_back(*faction);
						} else if (r->faction.Named() && !faction) {
							note(said(*r) + ": no such faction (name it by its plugin and ID)");
						}
					}
				} else if (verdict.hostileChain && s.factions.empty()) {
					note(std::format("{} stage {} turns a faction on the player that can't be named ({}): it waits for nobody", name, stage, *verdict.hostileChain));
				}
				if (!s.factions.empty()) {
					s.flags |= Protocol::StoryStage::kHostile;
				}
				// "share" on the stage takes back a wider rule; on the quest it says nothing of the stage
				if (const auto* r = Of(counting, Group::kSharing); r && r->word != Word::kShare && r->part.kind != PartKind::kAll) {
					s.flags |= Protocol::StoryStage::kOwnChoice;
				} else if (r && r->word == Word::kOwnChoice) {
					s.flags |= Protocol::StoryStage::kOwnChoice;
				}
				if (verdict.unknown && !ruled) {
					s.flags |= Protocol::StoryStage::kUnreadable;
					note(std::format("{} stage {} can't be read in full, so it is shared as a plain one, and its moves are left out for a friend who catches up: {}", name, stage, verdict.why));
				}
				if (verdict.breaks) {
					s.hostsBench = true;
					std::string unsent;
					for (const auto& [objective, done] : verdict.objectives) {
						if (objective <= 0xFFFF && s.objectives.size() < Protocol::MAX_STORY_OBJECTIVES) {
							s.objectives.push_back({ static_cast<std::uint16_t>(objective), done });
						} else {
							unsent += std::format(" {}", objective);
						}
					}
					for (const auto objective : verdict.untold) {
						unsent += objective < 0 ? std::string{ " ?" } : std::format(" {}", objective);
					}
					note(std::format("{} stage {} damages a workbench's own pieces ({}): only the host's game runs it{}", name, stage, *verdict.breaks,
						unsent.empty() ? "" : ", and the others aren't told of the objectives" + unsent));
				}
				if (over || s.flags != 0 || s.waits != 0 || s.hostsBench) {
					if (out.stages.size() < Protocol::MAX_STORY_STAGES) {
						out.stages.push_back(std::move(s));
					} else {
						++unlisted;
					}
				}
			}
			if (unlisted) {
				note(std::format("{}: {} stages that need care are more than a plan holds ({}), so nobody is warned of the last {}", name, out.stages.size() + unlisted, Protocol::MAX_STORY_STAGES, unlisted));
			}

			if (a_in.goals && !over) {
				std::set<int> counted, harmless, ownOrder;
				std::size_t   afterAll = 0;
				std::vector<QuestClassifier::NoGoal> dropped, harms;
				for (const auto& goal : a_in.goals(quest.form, std::vector<int>{ stages.begin(), stages.end() }, dropped, harms)) {
					// neither fits a plan's 16 bits: left out, never cut to another's number
					if (goal.objective >= Protocol::StoryGoal::kNone || goal.next >= Protocol::StoryGoal::kNone || (goal.objective < 0 && goal.next < 0)) {
						note(std::format("{} stage {} closes objective {}, a number no plan holds: it is no goal", name, goal.stage, goal.objective));
						continue;
					}
					const auto care = std::ranges::find(out.stages, static_cast<std::uint16_t>(goal.stage), &Protocol::StoryStage::stage);
					// what a rules file says of the stage comes before what the walk found of it
					if (care != out.stages.end() && ((care->flags & (goal.rule == QuestClassifier::GoalRule::kHarmless ? ~std::uint8_t{ 0 } : Protocol::StoryStage::kOwnChoice)) ||
																				 (care->hostsBench && goal.rule == QuestClassifier::GoalRule::kHarmless))) {
						continue;
					}
					if (out.goals.size() == Protocol::MAX_STORY_GOALS) {
						note(std::format("{}: more goals than a plan holds ({}): the rest count as passed once a higher stage is done", name, Protocol::MAX_STORY_GOALS));
						break;
					}
					if (goal.after.size() > 0xFF || afterAll + goal.after.size() > Protocol::MAX_STORY_AFTER || (!goal.after.empty() && goal.after.back() >= Protocol::StoryGoal::kNone)) {
						note(std::format("{} stage {} comes after {} stages, more than a plan holds: a friend's counts as passed once a higher one is done", name, goal.stage, goal.after.size()));
						continue;
					}
					afterAll += goal.after.size();
					const bool counts = goal.rule == QuestClassifier::GoalRule::kCounted;
					out.goals.push_back({ static_cast<std::uint16_t>(goal.stage), goal.objective < 0 ? Protocol::StoryGoal::kNone : static_cast<std::uint16_t>(goal.objective),
						goal.next < 0 ? Protocol::StoryGoal::kNone : static_cast<std::uint16_t>(goal.next), counts, { goal.after.begin(), goal.after.end() } });
					(counts ? counted : goal.rule == QuestClassifier::GoalRule::kOwnOrder ? ownOrder : harmless).insert(goal.stage);
				}
				const auto listed = [](const std::vector<QuestClassifier::NoGoal>& a_list) {
					std::string text;
					for (const auto& [stage, why] : a_list) {
						text += std::format("{}{} ({})", text.empty() ? "" : ", ", stage, why);
					}
					return text;
				};
				if (!dropped.empty()) {
					note(std::format("{}: stages that close an objective and may do more late, so a friend's is passed once a higher one is done here: {}", name, listed(dropped)));
				}
				if (!harms.empty()) {
					note(std::format("{}: goals of a count that do more than count: {}", name, listed(harms)));
				}
				if (!counted.empty()) {
					std::string list;
					for (const int stage : counted) {
						list += std::format("{}{}", list.empty() ? "" : ", ", stage);
					}
					note(std::format("{}: stages {} are goals of one count or check, done in any order", name, list));
				}
				if (!ownOrder.empty()) {
					std::string list;
					for (const int stage : ownOrder) {
						list += std::format("{}{}", list.empty() ? "" : ", ", stage);
					}
					note(std::format("{}: stages {} close an objective that the quest shows only after a higher stage, so a friend's counts while it is open", name, list));
				}
				if (!harmless.empty()) {
					note(std::format("{}: {} stages close an objective and do no harm late, so a friend's counts while it is open", name, harmless.size()));
				}
			}

			for (const auto& talk : *a_in.talks) {
				if (talk.quest != quest.form) {
					continue;
				}
				const auto id = a_in.pluginId(talk.form);  // "Plugin.esm 0012AB"
				const auto applies = [&](const Rule& r) {
					if (r.part.kind == PartKind::kAll) {
						return true;
					}
					if (r.part.kind == PartKind::kStages) {
						return false;
					}
					const auto& own = r.part.talk.plugin.empty() ? quest.plugin : r.part.talk.plugin;
					const auto  is = [&](Form a_form, std::string_view a_editorId) {
						if (!r.part.talk.local) {
							return !a_editorId.empty() && CoopRules::Detail::Same(a_editorId, r.part.talk.editorId);
						}
						return CoopRules::Detail::Same(a_in.pluginId(a_form), std::format("{} {:06X}", own, *r.part.talk.local));
					};
					if (r.part.kind == PartKind::kLine) {
						return talk.line && is(talk.form, {});
					}
					return talk.line ? std::ranges::any_of(talk.scenes, [&](Form s) {
						const auto scene = std::ranges::find_if(*a_in.talks, [&](const Talk& t) { return t.form == s && !t.line; });
						return is(s, scene == a_in.talks->end() ? std::string_view{} : std::string_view{ scene->editorId });
					}) :
					                   is(talk.form, talk.editorId);
				};
				const auto  counting = CoopRules::Counting(rules.rules, applies);
				const auto* r = Of(counting, Group::kMoving);
				if (over && !r) {
					continue;
				}
				// "everyone-moves" on the whole quest names no scene or line that moves anyone: only those that do
				const bool moves = r && !(r->part.kind == PartKind::kAll && r->word == Word::kEveryoneMoves) ? r->word == Word::kEveryoneMoves : talk.travels.has_value();
				if (r && !moves && talk.travels) {
					note(std::format("{} {} {}: {}, so nobody goes with the player it moves", name, talk.line ? "line" : "scene", id, Said(*r, *rules.From(r))));
				}
				// one that a rule keeps still is listed for that: else its script's move would count as it plays
				const bool stays = r && !moves && r->part.kind != PartKind::kAll;
				if (moves || stays) {
					out.talks.push_back({ talk.form, talk.line, static_cast<std::uint8_t>(r ? r->warn.value_or(10) : 10), stays });
				}
			}
			// A rule on a scene or a line the game hasn't read yet: by its ID, it holds all the same.
			for (std::size_t n = rules.rules.size(); n-- > 0;) {  // the last read wins
				const auto& rule = rules.rules[n];
				if ((rule.part.kind != PartKind::kScene && rule.part.kind != PartKind::kLine) || CoopRules::InfoOf(rule.word).group != Group::kMoving) {
					continue;
				}
				const auto& record = rule.part.talk;
				const auto  plugin = record.plugin.empty() ? std::string_view{ quest.plugin } : std::string_view{ record.plugin };
				const auto  form = record.local && a_in.formOf ? a_in.formOf(plugin, *record.local) : std::nullopt;
				const bool  read = std::ranges::any_of(*a_in.talks, [&](const Talk& t) {
                    return t.quest == quest.form && (form ? t.form == *form : !record.local && !t.editorId.empty() && CoopRules::Detail::Same(t.editorId, record.editorId));
				});
				if (read) {
					continue;
				}
				if (!form) {
					note(std::format("{}: {}: the game hasn't loaded that {} yet, so the rule does nothing: name it by its ID", name, Said(rule, *rules.from[n]), rule.part.kind == PartKind::kLine ? "line" : "scene"));
				} else if (std::ranges::find(out.talks, *form, &Protocol::StoryTalk::form) == out.talks.end()) {
					out.talks.push_back({ *form, rule.part.kind == PartKind::kLine, static_cast<std::uint8_t>(rule.warn.value_or(10)), rule.word != Word::kEveryoneMoves });
				}
			}
			if (out.talks.size() > Protocol::MAX_STORY_TALKS) {
				// what is only known to move counts as it plays, listed or not: the rules' own stay
				std::ranges::stable_partition(out.talks, [](const Protocol::StoryTalk& t) { return t.stays || t.warn != 10; });
				note(std::format("{}: {} scenes and lines are too many to list, so {} of them are told as they play", name, out.talks.size(), out.talks.size() - Protocol::MAX_STORY_TALKS));
				out.talks.resize(Protocol::MAX_STORY_TALKS);
			}
			if (over) {
				if (out.stages.empty() && out.talks.empty() && !(out.flags & (Protocol::StoryQuest::kAnyOrder | Protocol::StoryQuest::kOwn))) {
					continue;
				}
				auto& by = plan.laidBy[quest.form];
				for (const auto* from : rules.from) {
					by.insert(from->plugin);
				}
				note(std::format("{}: {} stage(s), {} scene(s) and line(s) go by a rules file, the rest as without it", name, out.stages.size(), out.talks.size()));
			}
			plan.quests.push_back(std::move(out));
		}
		if (left) {
			note(std::format("{} more quest(s) than a plan holds ({}) are not shared", left, Protocol::MAX_STORY_QUESTS));
		}
		std::set<Form> planned;
		for (const auto& quest : plan.quests) {
			planned.insert(quest.quest);
		}
		for (auto& quest : plan.quests) {
			std::erase_if(quest.starts, [&](Form f) { return !planned.contains(f); });
			std::ranges::sort(quest.starts);
			if (quest.starts.size() > Protocol::MAX_STORY_STARTS) {
				quest.starts.resize(Protocol::MAX_STORY_STARTS);
			}
		}
		for (std::size_t k = 0; k < plan.quests.size(); ++k) {
			plan.quests[k].index = static_cast<std::uint16_t>(k);
			plan.quests[k].count = static_cast<std::uint16_t>(plan.quests.size());
		}
		return plan;
	}
}
