#include "SceneClassifier.h"

#include <algorithm>
#include <format>
#include <set>

namespace SceneClassifier
{
	namespace
	{
		using QuestFacts::ActionKind;
		using QuestFacts::Speaker;

		// DIALOGUE_TYPE 0, the player's dialogue (a branch's topics, a forced greeting), and DIALOGUE_SUBTYPE 0x76, Misc's
		// Greeting (said as the player activates the NPC): a line of either outside a scene is said because the player talked
		constexpr int PLAYER_DIALOGUE = 0;
		constexpr int GREETING = 0x76;

		void AddOnce(std::vector<std::pair<Form, int>>& a_list, const std::pair<Form, int>& a_set)
		{
			if (std::ranges::find(a_list, a_set) == a_list.end()) {
				a_list.push_back(a_set);
			}
		}

		bool Unknown(const QuestClassifier::Talk& a_talk) { return a_talk.effects.unknown || a_talk.unnamed; }

		// a line said by a player dialogue action (the player's pick, or the NPC's answer to it) or an NPC response action
		bool Picked(ActionKind a_kind) { return a_kind == ActionKind::kPlayerDialogue || a_kind == ActionKind::kNpcResponse; }
	}

	Reader::Reader(const QuestFacts::World& a_world, QuestClassifier::Classifier& a_classifier, const std::set<Form>* a_quests, const std::function<bool()>& a_stop)
	{
		const auto ours = [&](Form a_quest) { return !a_quests || a_quests->contains(a_quest); };
		const auto stop = [&] {
			stopped = stopped || (a_stop && a_stop());
			return stopped;
		};
		std::map<Form, QuestClassifier::Talk> talks;  // each line judged once
		const auto line = [&](Form a_info) -> const QuestClassifier::Talk& {
			auto it = talks.find(a_info);
			if (it == talks.end()) {
				it = talks.emplace(a_info, a_classifier.JudgeLine(a_info)).first;
				++lines;
				unknownLines += Unknown(it->second);
			}
			return it->second;
		};
		std::set<Form> inScenes;
		for (const auto& [form, scene] : a_world.scenes) {
			if (!scene.detailed || !ours(scene.quest)) {
				continue;
			}
			if (stop()) {
				return;
			}
			SceneVerdict v;
			v.scene = form;
			v.quest = scene.quest;
			v.beginsOnStart = scene.beginsOnStart;
			const auto talk = a_classifier.JudgeScene(form);
			v.effects = talk.effects;
			v.sets = talk.sets;
			bool       unknown = Unknown(talk);
			std::set<int> aliases;
			for (const auto& action : scene.actions) {
				v.playerPicks = v.playerPicks || action.kind == ActionKind::kPlayerDialogue;
				if (action.alias >= 0) {
					aliases.insert(action.alias);
					if (const auto it = scene.speakers.find(action.alias); it != scene.speakers.end() && it->second == Speaker::kPlayer) {
						v.playerSays = true;
					}
				}
			}
			for (const int alias : aliases) {
				const auto it = scene.speakers.find(alias);
				++v.speakers[it == scene.speakers.end() ? Speaker::kUnknown : it->second];
			}
			// the lines its actions say: what each sets is the scene's too
			std::vector<std::pair<Form, bool>> said;  // the line, and whether it is the player's pick or the answer to it
			for (const auto& action : scene.actions) {
				for (const auto* list : { &action.lines, &action.choices }) {
					for (const Form t : *list) {
						const auto* topic = a_world.TopicOf(t);
						if (!topic) {
							unknown = true;
							continue;
						}
						for (const Form i : topic->infos) {
							if (!a_world.InfoOf(i)) {
								unknown = true;
								continue;
							}
							const auto& lt = line(i);
							unknown = unknown || Unknown(lt);
							for (const auto& s : lt.sets) {
								AddOnce(v.sets, s);
							}
							said.emplace_back(i, Picked(action.kind));
							inScenes.insert(i);
						}
					}
				}
			}
			const bool player = v.playerPicks || v.playerSays;
			if (unknown) {
				v.why = v.effects.unknown ? v.effects.why : talk.unnamed ? "a stage it sets could not be named" : "a line it says is unknown";
			} else if (!player && v.speakers.contains(Speaker::kUnknown)) {
				unknown = true;
				v.why = "who speaks can't be told: it may be the player";
			}
			v.kind = unknown ? Kind::kUnknown : !v.sets.empty() ? (player ? Kind::kTalkAdvance : Kind::kWatchedAdvance) : (player ? Kind::kPlayerTalk : Kind::kAmbient);
			const By by = player ? By::kTalkScene : By::kNpcScene;
			for (const auto& s : talk.sets) {
				_setters[s].push_back({ by, form, form });
			}
			for (const auto& [i, picked] : said) {
				for (const auto& s : talks.at(i).sets) {
					auto& list = _setters[s];
					const Setter setter{ picked ? By::kPlayerLine : by, i, form };
					if (std::ranges::none_of(list, [&](const Setter& o) { return o.from == setter.from && o.scene == setter.scene; })) {
						list.push_back(setter);
					}
				}
			}
			_scenes.emplace(form, std::move(v));
		}
		linesInScenes = inScenes.size();

		// what starts each scene: another scene's action, a line (a greeting that opens a conversation), its quest's start
		for (const auto& [form, scene] : a_world.scenes) {
			for (const auto& action : scene.actions) {
				for (const Form s : action.scenes) {
					if (const auto it = _scenes.find(s); it != _scenes.end()) {
						it->second.startedBy.push_back(std::format("scene {:08X}", form));
					}
				}
			}
		}
		for (const auto& [form, info] : a_world.infos) {
			if (const auto it = info.scene ? _scenes.find(info.scene) : _scenes.end(); it != _scenes.end()) {
				it->second.startedBy.push_back(std::format("line {:08X}", form));
			}
		}
		for (auto& [form, v] : _scenes) {
			if (v.beginsOnStart) {
				v.startedBy.emplace_back("its quest's start");
			}
		}

		// the lines said outside any scene: the player's (a branch, a greeting) or an NPC's own (a hello, a combat line)
		for (const auto& [form, info] : a_world.infos) {
			if (inScenes.contains(form) || !ours(info.quest)) {
				continue;
			}
			if (stop()) {
				return;
			}
			const auto& lt = line(form);
			const auto* topic = a_world.TopicOf(info.topic);
			const bool  player = topic && (topic->type == PLAYER_DIALOGUE || topic->subtype == GREETING);
			for (const auto& s : lt.sets) {
				_setters[s].push_back({ player ? By::kPlayerLine : By::kNpcLine, form, 0 });
			}
		}
	}

	const SceneVerdict* Reader::Scene(Form a_scene) const
	{
		const auto it = _scenes.find(a_scene);
		return it == _scenes.end() ? nullptr : &it->second;
	}

	std::optional<StageVerdict> Reader::Stage(Form a_quest, int a_stage) const
	{
		const auto it = _setters.find({ a_quest, a_stage });
		if (it == _setters.end() || it->second.empty()) {
			return std::nullopt;
		}
		StageVerdict v{ a_quest, a_stage, Kind::kWatchedAdvance, it->second };
		if (std::ranges::any_of(v.setters, [](const Setter& s) { return s.by == By::kPlayerLine || s.by == By::kTalkScene; })) {
			v.kind = Kind::kTalkAdvance;
		} else if (std::ranges::any_of(v.setters, [&](const Setter& s) { const auto* scene = Scene(s.scene); return scene && scene->kind == Kind::kUnknown; })) {
			v.kind = Kind::kUnknown;
		}
		return v;
	}

	std::string_view KindName(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kTalkAdvance:
			return "talk-advance";
		case Kind::kPlayerTalk:
			return "player-talk";
		case Kind::kWatchedAdvance:
			return "watched-advance";
		case Kind::kAmbient:
			return "ambient";
		default:
			return "unknown";
		}
	}

	std::string_view Advice(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kTalkAdvance:
			return "share the stage, don't replay the scene";
		case Kind::kPlayerTalk:
			return "either player's own: mirror to the friend as a watcher";
		case Kind::kWatchedAdvance:
			return "share the stage; played where its NPCs run, the friend watches";
		case Kind::kAmbient:
			return "local only";
		default:
			return "never applied";
		}
	}

	std::string_view SetterName(By a_by)
	{
		switch (a_by) {
		case By::kPlayerLine:
			return "a player's line";
		case By::kTalkScene:
			return "a talk scene";
		case By::kNpcScene:
			return "an NPC scene";
		default:
			return "an NPC's line";
		}
	}

	std::string Words(const SceneVerdict& a_verdict)
	{
		std::string words = std::format("{}: {}", KindName(a_verdict.kind), Advice(a_verdict.kind));
		if (a_verdict.kind == Kind::kUnknown) {
			words += std::format(" ({})", a_verdict.why);
		}
		if (a_verdict.playerPicks) {
			words += "; the player picks lines";
		} else if (a_verdict.playerSays) {
			words += "; the player says lines";
		} else {
			words += "; NPCs only";
		}
		if (!a_verdict.speakers.empty()) {
			std::string list;
			for (const auto& [speaker, count] : a_verdict.speakers) {
				list += std::format("{}{} {}", list.empty() ? "" : ", ", QuestFacts::SpeakerName(speaker), count);
			}
			words += "; speakers: " + list;
		}
		if (!a_verdict.sets.empty()) {
			std::string list;
			for (const auto& [quest, stage] : a_verdict.sets) {
				list += (list.empty() ? "" : ", ") + (quest == a_verdict.quest ? std::to_string(stage) : std::format("{:08X} {}", quest, stage));
			}
			words += "; sets " + list;
		}
		if (!a_verdict.startedBy.empty()) {
			std::string list;
			for (std::size_t k = 0; k < a_verdict.startedBy.size() && k < 3; ++k) {
				list += (k ? ", " : "") + a_verdict.startedBy[k];
			}
			if (a_verdict.startedBy.size() > 3) {
				list += std::format(" and {} more", a_verdict.startedBy.size() - 3);
			}
			words += "; started by " + list;
		}
		if (a_verdict.effects.moves) {
			words += std::format("; moves ({})", *a_verdict.effects.moves);
		}
		if (a_verdict.effects.hostileChain) {
			words += std::format("; hostile ({})", *a_verdict.effects.hostileChain);
		}
		return words;
	}

	std::string Words(const StageVerdict& a_verdict)
	{
		std::string list;
		for (std::size_t k = 0; k < a_verdict.setters.size() && k < 3; ++k) {
			const auto& s = a_verdict.setters[k];
			list += std::format("{}{} {:08X}", k ? ", " : "", SetterName(s.by), s.from);
			if (s.scene && s.scene != s.from) {
				list += std::format(" in the scene {:08X}", s.scene);
			}
		}
		if (a_verdict.setters.size() > 3) {
			list += std::format(" and {} more", a_verdict.setters.size() - 3);
		}
		return std::format("{} ({}): {}", KindName(a_verdict.kind), list, Advice(a_verdict.kind));
	}
}
