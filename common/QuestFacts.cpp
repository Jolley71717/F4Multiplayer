#include "QuestFacts.h"

#include <algorithm>
#include <charconv>
#include <format>

namespace QuestFacts
{
	namespace
	{
		char Lower(char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c - 'A' + 'a') : a_c; }

		std::vector<std::string_view> Words(std::string_view a_line)
		{
			std::vector<std::string_view> words;
			std::size_t                   at = 0;
			while (at < a_line.size()) {
				while (at < a_line.size() && a_line[at] == ' ') {
					++at;
				}
				const auto end = a_line.find(' ', at);
				const auto stop = end == std::string_view::npos ? a_line.size() : end;
				if (stop > at) {
					words.push_back(a_line.substr(at, stop - at));
				}
				at = stop;
			}
			return words;
		}

		// the rest of a line after its first a_skip words
		std::string_view Rest(std::string_view a_line, std::size_t a_skip)
		{
			std::size_t at = 0;
			for (std::size_t k = 0; k < a_skip; ++k) {
				at = a_line.find(' ', at);
				if (at == std::string_view::npos) {
					return {};
				}
				++at;
			}
			return a_line.substr(at);
		}

		std::optional<Form> Hex(std::string_view a_text)
		{
			Form value = 0;
			const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value, 16);
			if (error != std::errc{} || end != a_text.data() + a_text.size()) {
				return std::nullopt;
			}
			return value;
		}

		std::optional<int> Int(std::string_view a_text)
		{
			int value = 0;
			const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
			if (error != std::errc{} || end != a_text.data() + a_text.size()) {
				return std::nullopt;
			}
			return value;
		}

		std::optional<std::vector<int>> Ints(std::string_view a_text)
		{
			std::vector<int> list;
			if (a_text == "-") {
				return list;
			}
			for (std::size_t at = 0; at <= a_text.size();) {
				const auto end = std::min(a_text.find(',', at), a_text.size());
				const auto value = Int(a_text.substr(at, end - at));
				if (!value) {
					return std::nullopt;
				}
				list.push_back(*value);
				at = end + 1;
			}
			return list;
		}

		std::string Dashless(std::string_view a_word) { return a_word == "-" ? std::string{} : std::string{ a_word }; }

		// a list of forms (8 hex digits each, by commas), or - for none
		std::optional<std::vector<Form>> Forms(std::string_view a_text)
		{
			std::vector<Form> list;
			if (a_text == "-") {
				return list;
			}
			for (std::size_t at = 0; at <= a_text.size();) {
				const auto end = std::min(a_text.find(',', at), a_text.size());
				const auto value = Hex(a_text.substr(at, end - at));
				if (!value) {
					return std::nullopt;
				}
				list.push_back(*value);
				at = end + 1;
			}
			return list;
		}

		// a list of names by commas, or - for none
		std::vector<std::string> Names(std::string_view a_text)
		{
			std::vector<std::string> list;
			if (a_text == "-") {
				return list;
			}
			for (std::size_t at = 0; at <= a_text.size();) {
				const auto end = std::min(a_text.find(',', at), a_text.size());
				if (end > at) {
					list.emplace_back(a_text.substr(at, end - at));
				}
				at = end + 1;
			}
			return list;
		}

		std::optional<Speaker> SpeakerNamed(std::string_view a_text)
		{
			for (const auto s : { Speaker::kUnknown, Speaker::kPlayer, Speaker::kUnique, Speaker::kPlaced, Speaker::kGeneric }) {
				if (a_text == SpeakerName(s)) {
					return s;
				}
			}
			return std::nullopt;
		}
	}

	std::string_view SpeakerName(Speaker a_speaker)
	{
		switch (a_speaker) {
		case Speaker::kPlayer:
			return "player";
		case Speaker::kUnique:
			return "unique";
		case Speaker::kPlaced:
			return "placed";
		case Speaker::kGeneric:
			return "generic";
		default:
			return "unknown";
		}
	}

	bool CaseLess::operator()(std::string_view a_left, std::string_view a_right) const
	{
		return std::lexicographical_compare(a_left.begin(), a_left.end(), a_right.begin(), a_right.end(),
			[](char a, char b) { return Lower(a) < Lower(b); });
	}

	bool Same(std::string_view a_left, std::string_view a_right)
	{
		return a_left.size() == a_right.size() && std::equal(a_left.begin(), a_left.end(), a_right.begin(), [](char a, char b) { return Lower(a) == Lower(b); });
	}

	const Quest* World::QuestOf(Form a_form) const
	{
		const auto it = quests.find(a_form);
		return it == quests.end() ? nullptr : &it->second;
	}

	namespace
	{
		constexpr std::string_view FORM_NAME = "Form_";

		std::optional<Form> FormNamed(std::string_view a_name)
		{
			return a_name.size() == FORM_NAME.size() + 8 && a_name.starts_with(FORM_NAME) ? Hex(a_name.substr(FORM_NAME.size())) : std::nullopt;
		}
	}

	std::string World::NameOf(Form a_form) { return std::format("{}{:08X}", FORM_NAME, a_form); }

	const Quest* World::QuestByEditorId(std::string_view a_editorId) const
	{
		if (const auto form = FormNamed(a_editorId)) {
			return QuestOf(*form);
		}
		const auto it = questsByEditorId.find(a_editorId);
		return it == questsByEditorId.end() ? nullptr : QuestOf(it->second);
	}

	const Script* World::ScriptOf(std::string_view a_name) const
	{
		const auto it = scripts.find(a_name);
		return it == scripts.end() ? nullptr : &it->second;
	}

	const Scene* World::SceneOf(Form a_form) const
	{
		const auto it = scenes.find(a_form);
		return it == scenes.end() ? nullptr : &it->second;
	}

	const Scene* World::SceneByEditorId(std::string_view a_editorId) const
	{
		if (const auto form = FormNamed(a_editorId)) {
			return SceneOf(*form);
		}
		const auto it = scenesByEditorId.find(a_editorId);
		return it == scenesByEditorId.end() ? nullptr : SceneOf(it->second);
	}

	const Topic* World::TopicOf(Form a_form) const
	{
		const auto it = topics.find(a_form);
		return it == topics.end() ? nullptr : &it->second;
	}

	const Info* World::InfoOf(Form a_form) const
	{
		const auto it = infos.find(a_form);
		return it == infos.end() ? nullptr : &it->second;
	}

	std::string HashString(std::string_view a_quoted)
	{
		std::uint32_t h = 2166136261u;
		for (const char c : a_quoted.substr(1, a_quoted.size() >= 2 ? a_quoted.size() - 2 : 0)) {
			h ^= static_cast<unsigned char>(Lower(c));
			h *= 16777619u;
		}
		return std::format("\"#{:08x}\"", h);
	}

	namespace
	{
		bool KeptWhole(std::uint8_t a_op)
		{
			using namespace Pex;
			static constexpr std::uint8_t kept[] = { kNot, kAssign, kCast, kCmpEq, kJmp, kJmpT, kJmpF, kCallMethod, kCallParent, kCallStatic, kReturn, kPropGet };
			return std::ranges::find(kept, a_op) != std::end(kept);
		}

		// An array's search: it writes the index it found into its second argument.
		bool Searches(std::uint8_t a_op) { return a_op == Pex::kArrayFind || a_op == Pex::kArrayRFind || a_op == Pex::kArrayFindStruct || a_op == Pex::kArrayRFindStruct; }

		template <class I>
		Instr ReduceAny(const I& a_instr)
		{
			Instr      out{ a_instr.op };
			const bool        all = KeptWhole(a_instr.op);
			const std::size_t most = Searches(a_instr.op) ? 2 : 1;
			for (std::size_t k = 0; k < a_instr.args.size() && (all || k < most); ++k) {
				const std::string_view a = a_instr.args[k];
				out.args.push_back(a.starts_with('"') ? HashString(a) : std::string{ a });
			}
			return out;
		}
	}

	// Every byte AddScript copies is counted (a held string as its object and its text, a map's entry as its node too), so
	// that a file made to name one long string many times, or to list many objects of one name, is refused before anything
	// of it is copied.
	bool AddScript(World& a_world, const Pex::Script& a_script, std::string& a_error, std::size_t* a_held, std::size_t a_most)
	{
		const std::size_t limit = std::min(kHeldPerByte * a_script.fileSize + 65536, a_most);
		const auto        held = [](std::string_view a_text) { return sizeof(std::string) + a_text.size(); };
		constexpr std::size_t node = 64;  // a map's or a deque's own bytes for an entry, about
		std::size_t       size = 0;
		const auto        tooBig = [&](std::string_view a_what) {
			a_error = std::format("{}: held, it would take more than {} bytes", a_what, limit);
			return false;
		};
		// each object once, by its name (case ignored, as Papyrus does): a second of one name is refused, a file the
		// compiler never writes and one that would copy every function of that name again for each
		ByName<std::size_t> index;
		for (std::size_t k = 0; k < a_script.objects.size(); ++k) {
			const auto& o = a_script.objects[k];
			if (!index.emplace(std::string{ o.name }, k).second) {
				a_error = std::format("two objects named {}", o.name);
				return false;
			}
			size += sizeof(Script) + node + 2 * held(o.name) + held(o.parent);
			for (const auto& [name, type] : o.types) {
				size += held(name) + held(type) + node;
			}
			for (const auto& [name, value] : o.numbers) {
				size += held(name) + held(value) + node;
			}
			if (size > limit) {
				return tooBig(o.name);
			}
		}
		// the functions, grouped by their object in one pass (one of no object is left out)
		std::vector<std::vector<const Pex::Function*>> of(a_script.objects.size());
		for (const auto& f : a_script.functions) {
			const auto it = index.find(f.object);
			if (it == index.end()) {
				continue;
			}
			size += sizeof(Function) + 2 * node + held(f.object) + held(f.state) + 2 * held(f.name);
			for (const auto p : f.params) {
				size += held(p);
			}
			for (const auto& [name, type] : f.types) {
				size += held(name) + held(type) + node;
			}
			for (const auto& i : f.code) {
				size += sizeof(Instr);
				for (const auto a : i.args) {
					size += held(a);
				}
			}
			if (size > limit) {
				return tooBig(f.object);
			}
			of[it->second].push_back(&f);
		}
		if (a_held) {
			*a_held = size;
		}
		for (std::size_t k = 0; k < a_script.objects.size(); ++k) {
			const auto& o = a_script.objects[k];
			auto&       s = a_world.scripts[std::string{ o.name }];
			s.name = o.name;
			s.parent = o.parent;
			for (const auto& [name, type] : o.types) {
				s.types.try_emplace(std::string{ name }, type);
			}
			for (const auto& [name, value] : o.numbers) {
				s.numbers.try_emplace(std::string{ name }, value);
			}
			for (const auto* f : of[k]) {
				auto& g = a_world.functions.emplace_back(Function{ s.name, std::string{ f->state }, std::string{ f->name } });
				for (const auto p : f->params) {
					g.params.emplace_back(p);
				}
				for (const auto& [name, type] : f->types) {
					g.types.try_emplace(std::string{ name }, type);
				}
				g.code.reserve(f->code.size());
				for (const auto& i : f->code) {
					Instr copy{ i.op };
					copy.args.assign(i.args.begin(), i.args.end());
					g.code.push_back(std::move(copy));
				}
				s.functions.push_back(&g);
				s.first.emplace(g.name, &g);  // the first of a name stays
			}
		}
		return true;
	}

	void World::Index()
	{
		startScenes.clear();
		for (const auto& [form, scene] : scenes) {
			if (scene.beginsOnStart && scene.quest) {
				startScenes[scene.quest].push_back(form);
			}
		}
		questsByEditorId.clear();
		scenesByEditorId.clear();
		for (const auto& [form, quest] : quests) {
			questsByEditorId.emplace(quest.editorId, form);  // the first stays
		}
		for (const auto& [form, scene] : scenes) {
			scenesByEditorId.insert_or_assign(scene.editorId, form);  // the last, as questscan's lookup keeps
		}
	}

	void AddFragments(World& a_world, Form a_quest, std::span<const StageFragment> a_table)
	{
		const auto quest = a_world.quests.find(a_quest);
		if (quest == a_world.quests.end()) {
			return;
		}
		// each script the rows name, in the order first named, with the stages each of its functions runs for
		std::vector<std::string>      order;
		ByName<ByName<std::set<int>>> bound;
		for (const auto& row : a_table) {
			if (!bound.contains(row.script)) {
				order.push_back(row.script);
			}
			bound[row.script][row.function].insert(row.stage);
		}
		std::set<std::pair<int, const Function*>> added;  // what the quest has already, and what is added here
		for (const auto& [stage, list] : quest->second.fragments) {
			for (const auto* f : list) {
				added.emplace(stage, f);
			}
		}
		for (const auto& name : order) {
			const auto* script = a_world.ScriptOf(name);
			if (!script) {
				continue;
			}
			const auto& functions = bound.at(name);
			for (const auto* f : script->functions) {
				if (!f->state.empty()) {
					continue;
				}
				const auto stages = functions.find(f->name);
				if (stages == functions.end()) {
					continue;
				}
				for (const int stage : stages->second) {
					if (added.emplace(stage, f).second) {
						quest->second.fragments[stage].push_back(f);
					}
				}
			}
		}
	}

	Instr Reduce(const Pex::Instr& a_instr) { return ReduceAny(a_instr); }
	Instr Reduce(const Instr& a_instr) { return ReduceAny(a_instr); }

	std::optional<Fixture> Parse(std::string_view a_text, std::string& a_error, std::span<const Pex::Script> a_scripts)
	{
		Fixture       fixture;
		auto&         world = fixture.world;
		for (const auto& s : a_scripts) {
			if (!AddScript(world, s, a_error)) {
				return std::nullopt;
			}
		}
		Script*       script = nullptr;
		Function*     function = nullptr;
		Recorded*     verdict = nullptr;
		bool          header = false;
		std::size_t   number = 0;
		struct Pending
		{
			Form        quest;
			int         stage;
			std::string script, state, name;
			std::size_t line;
		};
		std::vector<Pending> fragments;

		const auto fail = [&](std::string_view a_why) {
			a_error = std::format("line {}: {}", number, a_why);
			return std::nullopt;
		};

		for (std::size_t at = 0; at < a_text.size();) {
			const auto end = std::min(a_text.find('\n', at), a_text.size());
			auto       line = a_text.substr(at, end - at);
			at = end + 1;
			++number;
			if (!line.empty() && line.back() == '\r') {
				line.remove_suffix(1);
			}
			if (line.empty() || line.front() == '#') {
				continue;
			}
			const auto w = Words(line);
			if (w.empty()) {
				continue;
			}
			const auto key = w[0];
			if (!header) {
				if (key != "facts" || w.size() < 2 || w[1] != "1") {
					return fail("not a facts file of version 1");
				}
				header = true;
				continue;
			}
			if (verdict) {
				if (key == "end") {
					verdict = nullptr;
				} else if (key == "moves") {
					verdict->moves = std::string{ Rest(line, 1) };
				} else if (key == "wait" && w.size() == 2 && Int(w[1])) {
					verdict->wait = *Int(w[1]);
				} else if (key == "hostile-chain") {
					verdict->hostileChain = std::string{ Rest(line, 1) };
				} else if (key == "call") {
					verdict->calls.emplace_back(Rest(line, 1));
				} else if (key == "hostile") {
					verdict->hostile.emplace_back(Rest(line, 1));
				} else {
					return fail("not a verdict line");
				}
				continue;
			}
			if (key == "quest" && w.size() == 6) {
				const auto form = Hex(w[1]);
				const auto type = Int(w[3]);
				const auto flags = Hex(w[4]);
				const auto startup = Ints(w[5]);
				if (!form || !type || !flags || !startup) {
					return fail("a bad quest");
				}
				auto& q = world.quests[*form];
				q.form = *form;
				q.editorId = w[2];
				q.type = *type;
				q.flags = static_cast<std::uint16_t>(*flags);
				q.startup = *startup;
			} else if (key == "prop" && w.size() == 4) {
				const auto form = Hex(w[1]);
				if (!form || !world.quests.contains(*form)) {
					return fail("a property of no quest listed before it");
				}
				std::vector<Form> forms;
				if (w[3] != "-") {
					for (std::size_t p = 0; p <= w[3].size();) {
						const auto stop = std::min(w[3].find(',', p), w[3].size());
						const auto value = Hex(w[3].substr(p, stop - p));
						if (!value) {
							return fail("a bad form");
						}
						forms.push_back(*value);
						p = stop + 1;
					}
				}
				world.quests[*form].properties[std::string{ w[2] }] = std::move(forms);
			} else if (key == "script-quest" && w.size() == 3 && Hex(w[2])) {
				world.scriptQuests[std::string{ w[1] }] = *Hex(w[2]);
			} else if (key == "faction" && w.size() == 3 && Hex(w[1])) {
				world.factions.emplace(std::string{ w[2] }, *Hex(w[1]));
				world.factionForms.insert(*Hex(w[1]));
			} else if (key == "scene" && w.size() == 6) {
				const auto form = Hex(w[1]);
				const auto quest = w[3] == "-" ? std::optional<Form>{ 0 } : Hex(w[3]);
				const auto stages = Ints(w[5]);
				if (!form || !quest || !stages) {
					return fail("a bad scene");
				}
				world.scenes[*form] = Scene{ *form, std::string{ w[2] }, *quest, Dashless(w[4]), *stages };
			} else if (key == "door" && w.size() == 6 && (w[3] == "0" || w[3] == "1") && (w[4] == "0" || w[4] == "1")) {
				world.doors[std::string{ w[1] } + "." + std::string{ w[2] }].push_back({ w[3] == "1", w[4] == "1", Names(w[5]) });
			} else if (key == "dialogue-read" && w.size() == 1) {
				world.dialogueRead = true;
			} else if (key == "scene-detail" && w.size() == 4) {
				const auto form = Hex(w[1]);
				if (!form || !world.scenes.contains(*form) || (w[2] != "0" && w[2] != "1")) {
					return fail("a scene's detail of no scene listed before it");
				}
				auto& s = world.scenes[*form];
				s.detailed = true;
				s.beginsOnStart = w[2] == "1";
				s.functions = Names(w[3]);
			} else if (key == "scene-speaker" && w.size() == 4) {
				const auto form = Hex(w[1]);
				const auto alias = Int(w[2]);
				const auto speaker = SpeakerNamed(w[3]);
				if (!form || !world.scenes.contains(*form) || !alias || !speaker) {
					return fail("a bad scene speaker");
				}
				world.scenes[*form].speakers[*alias] = *speaker;
			} else if (key == "scene-action" && w.size() == 8) {
				const auto form = Hex(w[1]);
				const auto kind = Int(w[2]);
				const auto alias = w[3] == "-" ? std::optional<int>{ -1 } : Int(w[3]);
				auto       lines = Forms(w[4]);
				auto       choices = Forms(w[5]);
				auto       scenes = Forms(w[6]);
				auto       stages = Ints(w[7]);
				if (!form || !world.scenes.contains(*form) || !kind || *kind < 0 || *kind > 6 || !alias || !lines || !choices || !scenes || !stages) {
					return fail("a bad scene action");
				}
				world.scenes[*form].actions.push_back(
					SceneAction{ static_cast<ActionKind>(*kind), *alias, std::move(*lines), std::move(*choices), std::move(*scenes), std::move(*stages) });
			} else if (key == "topic" && w.size() == 5) {
				const auto form = Hex(w[1]);
				const auto quest = w[2] == "-" ? std::optional<Form>{ 0 } : Hex(w[2]);
				const auto type = Int(w[3]);
				const auto subtype = Int(w[4]);
				if (!form || !quest || !type || !subtype) {
					return fail("a bad topic");
				}
				auto& t = world.topics[*form];
				t.form = *form;
				t.quest = *quest;
				t.type = *type;
				t.subtype = *subtype;
			} else if (key == "info" && w.size() == 8) {
				const auto form = Hex(w[1]);
				const auto topic = Hex(w[2]);
				auto       stages = Ints(w[5]);
				const auto scene = w[6] == "-" ? std::optional<Form>{ 0 } : Hex(w[6]);
				const auto shared = w[7] == "-" ? std::optional<Form>{ 0 } : Hex(w[7]);
				if (!form || !topic || !world.topics.contains(*topic) || !stages || !scene || !shared) {
					return fail("an info of no topic listed before it");
				}
				auto& t = world.topics[*topic];
				t.infos.push_back(*form);
				world.infos[*form] = Info{ *form, *topic, t.quest, Dashless(w[3]), Names(w[4]), std::move(*stages), *scene, *shared, {} };
			} else if (key == "detail-prop" && w.size() == 4) {
				const auto form = Hex(w[1]);
				auto       forms = Forms(w[3]);
				const auto scene = form ? world.scenes.find(*form) : world.scenes.end();
				const auto info = form ? world.infos.find(*form) : world.infos.end();
				if (!forms || (scene == world.scenes.end() && info == world.infos.end())) {
					return fail("a property of no scene or info listed before it");
				}
				(scene != world.scenes.end() ? scene->second.properties : info->second.properties)[std::string{ w[2] }] = std::move(*forms);
			} else if (key == "script" && w.size() == 3) {
				auto& s = world.scripts[std::string{ w[1] }];
				s.name = w[1];
				s.parent = Dashless(w[2]);
				script = &s;
				function = nullptr;
			} else if (key == "type" && w.size() == 3 && script) {
				script->types[std::string{ w[1] }] = w[2];
			} else if (key == "function" && w.size() == 3 && script) {
				function = &world.functions.emplace_back(Function{ script->name, Dashless(w[1]), std::string{ w[2] } });
				script->functions.push_back(function);
				script->first.emplace(function->name, function);  // the first of a name stays
			} else if ((key == "param" || key == "local") && w.size() == 3 && function) {
				if (key == "param") {
					function->params.emplace_back(w[1]);
				}
				function->types[std::string{ w[1] }] = w[2];
			} else if (key == "i" && w.size() >= 2 && function) {
				const auto op = Int(w[1]);
				if (!op || *op < 0 || *op >= static_cast<int>(Pex::OPS.size())) {
					return fail("a bad opcode");
				}
				Instr i{ static_cast<std::uint8_t>(*op) };
				for (std::size_t k = 2; k < w.size(); ++k) {
					i.args.emplace_back(w[k]);
				}
				function->code.push_back(std::move(i));
			} else if (key == "fragment" && w.size() == 6 && Hex(w[1]) && Int(w[2])) {
				fragments.push_back({ *Hex(w[1]), *Int(w[2]), std::string{ w[3] }, Dashless(w[4]), std::string{ w[5] }, number });
			} else if (key == "verdict" && w.size() == 4) {
				const auto file = Int(w[1]);
				const auto id = Hex(w[2]);
				const auto stage = Int(w[3]);
				if (!file || !id || !stage) {
					return fail("a bad verdict");
				}
				verdict = &fixture.verdicts.emplace_back(Recorded{ static_cast<Form>(*file) << 24 | *id, *stage });
			} else {
				return fail(std::format("not a facts line: {}", key));
			}
		}
		if (!header) {
			number = 0;
			return fail("empty");
		}
		if (verdict) {
			return fail("a verdict with no end");
		}
		for (const auto& p : fragments) {
			number = p.line;
			const auto quest = world.quests.find(p.quest);
			const auto s = world.scripts.find(p.script);
			if (quest == world.quests.end() || s == world.scripts.end()) {
				return fail("a fragment of no quest or script listed");
			}
			const auto f = std::ranges::find_if(s->second.functions, [&](const Function* a_f) { return Same(a_f->state, p.state) && Same(a_f->name, p.name); });
			if (f == s->second.functions.end()) {
				return fail("a fragment's function not listed");
			}
			quest->second.fragments[p.stage].push_back(*f);
		}
		world.Index();
		return fixture;
	}
}
