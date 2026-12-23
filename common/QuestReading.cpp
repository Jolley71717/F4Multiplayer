#include "QuestReading.h"

#include "PexReader.h"

#include <algorithm>

namespace QuestReading
{
	namespace
	{
		// questscan's Bare: a variable's name without its :: and _var (::MQ203_var is MQ203)
		std::string Bare(std::string_view a_var)
		{
			std::string n;
			for (std::size_t at = 0; at < a_var.size(); ++at) {
				if (a_var.substr(at, 2) == "::") {
					++at;
					continue;
				}
				n.push_back(a_var[at]);
			}
			if (n.size() >= 4 && QuestFacts::Same(std::string_view{ n }.substr(n.size() - 4), "_var")) {
				n.resize(n.size() - 4);
			}
			return n;
		}

		bool IsPlain(std::string_view a_type)
		{
			for (const auto plain : { "Int", "Float", "Bool", "String", "Var", "None", "ScriptObject" }) {
				if (QuestFacts::Same(a_type, plain)) {
					return true;
				}
			}
			return false;
		}

		void AddOnce(std::vector<std::string>& a_list, const std::string& a_name)
		{
			if (std::ranges::none_of(a_list, [&](const std::string& s) { return QuestFacts::Same(s, a_name); })) {
				a_list.push_back(a_name);
			}
		}
	}

	void Note(Sources& a_sources, QuestFacts::Quest& a_quest)
	{
		for (const auto& row : a_sources.fragments) {
			AddOnce(a_sources.fragmentScripts, row.script);
		}
		for (const auto* list : { &a_sources.bound, &a_sources.fragmentScripts }) {
			for (const auto& s : *list) {
				AddOnce(a_quest.scripts, s);
			}
		}
	}

	void Hold(QuestFacts::ByName<std::vector<Form>>& a_properties, std::set<std::string, QuestFacts::CaseLess>& a_split, std::string_view a_name, std::vector<Form> a_forms)
	{
		if (a_forms.empty() || a_split.contains(std::string{ a_name })) {
			return;
		}
		const auto it = a_properties.find(a_name);
		if (it == a_properties.end()) {
			a_properties.emplace(a_name, std::move(a_forms));
		} else if (it->second != a_forms) {
			a_split.insert(it->first);
			a_properties.erase(it);
		}
	}

	Reader::Reader(QuestFacts::World& a_world, const std::map<Form, Sources>& a_sources, Limits a_limits) :
		_world(a_world),
		_sources(a_sources),
		_limits(a_limits)
	{
		for (const auto& [form, quest] : _world.quests) {
			_byEditorId.emplace(quest.editorId, form);
		}
		for (const auto& [form, scene] : _world.scenes) {
			if (!scene.properties.empty()) {
				_held[scene.quest].push_back(&scene.properties);
			}
		}
		for (const auto& [form, line] : _world.infos) {
			if (!line.properties.empty()) {
				_held[line.quest].push_back(&line.properties);
			}
		}
	}

	void Reader::Quest(Form a_quest)
	{
		if (!_quests.insert(a_quest).second) {
			return;
		}
		if (const auto* facts = _limits.values ? _world.QuestOf(a_quest) : nullptr) {
			Values(facts->properties);
			if (const auto it = _held.find(a_quest); it != _held.end()) {
				for (const auto* properties : it->second) {
					Values(*properties);
				}
			}
		}
		if (const auto it = _sources.find(a_quest); it != _sources.end()) {
			for (const auto* list : { &it->second.bound, &it->second.fragmentScripts, &it->second.dialogueScripts }) {
				for (const auto& s : *list) {
					Script(s);
				}
			}
		}
	}

	void Reader::Values(const QuestFacts::ByName<std::vector<Form>>& a_properties)
	{
		for (const auto& [name, forms] : a_properties) {
			for (const auto form : forms) {
				if (_world.QuestOf(form)) {
					Quest(form);
				} else if (const auto* scene = _world.SceneOf(form); scene && scene->quest) {
					Quest(scene->quest);
				}
			}
		}
	}

	void Reader::Script(std::string_view a_name)
	{
		if (a_name.empty() || a_name.ends_with("[]") || a_name.find('#') != std::string_view::npos || IsPlain(a_name) || _tried.contains(a_name)) {
			return;
		}
		_tried.emplace(a_name);
		_todo.emplace_back(a_name);
		if (const auto it = _world.scriptQuests.find(a_name); it != _world.scriptQuests.end()) {
			Quest(it->second);
		}
	}

	void Reader::Names(const Pex::Script& a_script)
	{
		for (const auto& o : a_script.objects) {
			Script(o.parent);
			for (const auto& [var, type] : o.types) {
				Script(type);
			}
		}
		for (const auto& f : a_script.functions) {
			for (const auto& [var, type] : f.types) {
				Script(type);
			}
			for (const auto& i : f.code) {
				if (i.op == Pex::kCallStatic && !i.args.empty()) {
					Script(i.args[0]);
				}
				for (const auto a : i.args) {
					if (a.empty() || a.front() == '"' || (a.front() >= '0' && a.front() <= '9') || a.front() == '-') {
						continue;
					}
					const auto n = Bare(a);
					auto       q = _byEditorId.find(n);
					if (q == _byEditorId.end() && n.size() > 1 && (n[0] == 'p' || n[0] == 'P')) {
						q = _byEditorId.find(std::string_view{ n }.substr(1));
					}
					if (q != _byEditorId.end()) {
						Quest(q->second);
					}
				}
			}
		}
	}

	void Reader::Run(const Load& a_load, const std::function<bool()>& a_stop, const std::function<bool()>& a_late,
		const std::function<void(std::string_view, std::string_view)>& a_refused)
	{
		for (const auto& [property, holds] : _world.doors) {
			for (const auto& door : holds) {
				for (const auto& script : door.scripts) {
					Script(script);  // whether it may move who uses the door
				}
			}
		}
		while (!_todo.empty() && !(a_stop && a_stop())) {
			if (a_late && a_late()) {
				late = true;
				skipped += _todo.size();
				for (auto& name : _todo) {
					_world.unread.insert(std::move(name));
				}
				_todo.clear();
				break;
			}
			const auto name = std::move(_todo.front());
			_todo.pop_front();
			if (read + missing + failed >= _limits.scripts || held >= _limits.held) {
				_world.unread.insert(name);
				++skipped;
				continue;
			}
			std::string why;
			const auto  bytes = a_load(name, why);
			if (!bytes && why.empty()) {
				_world.unread.insert(name);  // a script the game names with no file: the game's natives, mostly
				++missing;
				continue;
			}
			std::optional<Pex::Script> script;
			std::size_t                added = 0;
			if (bytes) {
				script = Pex::Read(*bytes, &why);
			}
			if (!script || !QuestFacts::AddScript(_world, *script, why, &added, _limits.held - held)) {
				_world.unread.insert(name);
				++failed;
				if (a_refused) {
					a_refused(name, why);
				}
				continue;
			}
			held += added;
			++read;
			Names(*script);
		}
	}

	void Reader::Finish()
	{
		for (const auto form : _quests) {
			if (const auto it = _sources.find(form); it != _sources.end()) {
				QuestFacts::AddFragments(_world, form, it->second.fragments);
			}
		}
		const auto check = [&](const std::string& a_script) {
			if (!a_script.empty() && !_world.ScriptOf(a_script)) {
				_world.unread.insert(a_script);
			}
		};
		for (const auto& [form, scene] : _world.scenes) {
			check(scene.script);
		}
		for (const auto& [form, line] : _world.infos) {
			check(line.script);
		}
		if (_limits.values) {
			Rename();
			Numbers();
			_world.valuesRead = true;
		}
		_world.Index();
	}

	namespace
	{
		enum class Place : std::uint8_t
		{
			kName,   // of a function, a script or a property: no variable
			kRead,   // the variable's value is read
			kOther,  // written, or what isn't known to only read
		};

		// What an instruction does with its a_at'th argument.
		Place PlaceOf(std::uint8_t a_op, std::size_t a_at)
		{
			const auto read = [&](std::size_t a_from) { return a_at >= a_from ? Place::kRead : Place::kOther; };
			switch (a_op) {
			case Pex::kCallMethod:
				return a_at == 0 ? Place::kName : read(3);  // name, on whom, result, passed
			case Pex::kCallParent:
				return a_at == 0 ? Place::kName : read(2);  // name, result, passed
			case Pex::kCallStatic:
				return a_at < 2 ? Place::kName : read(3);  // script, name, result, passed
			case Pex::kPropGet:
				return a_at == 0 ? Place::kName : Place::kOther;
			case Pex::kPropSet:
				return a_at == 0 ? Place::kName : read(2);  // name, on whom, value
			case Pex::kJmpT:
			case Pex::kJmpF:
			case Pex::kReturn:
				return read(0);
			default:
				// the sums, not, the signs, assign, cast and the comparisons: result, then what they read
				return a_op >= Pex::kSumsFirst && a_op <= Pex::kComparesLast ? read(1) : Place::kOther;
			}
		}
	}

	// A script's variable is its own: an instance starts with the file's value, and only the script's code can write it, in any of
	// its states. So one that no instruction there writes holds that value for good. What others can write isn't taken for fixed:
	// a property's (::Name_var), which the plugin's record fills and any script with a reference may set, a script that extends
	// this one too, and a variable a property's own setter or getter names (Pex::Object::numbers).
	void Reader::Numbers()
	{
		std::map<std::string, QuestFacts::ByName<std::string>, QuestFacts::CaseLess> fixed;
		for (const auto& [name, script] : _world.scripts) {
			for (const auto& [var, value] : script.numbers) {
				if (!var.starts_with("::")) {
					fixed[name].emplace(var, value);
				}
			}
		}
		const auto each = [&](auto&& a_do) {
			for (auto& f : _world.functions) {
				if (const auto it = fixed.find(f.script); it != fixed.end() && !it->second.empty()) {
					a_do(f, it->second);
				}
			}
		};
		each([](const QuestFacts::Function& f, QuestFacts::ByName<std::string>& a_values) {
			for (const auto& [local, type] : f.types) {
				a_values.erase(local);  // the function's own of that name
			}
			for (const auto& i : f.code) {
				for (std::size_t k = 0; k < i.args.size(); ++k) {
					if (PlaceOf(i.op, k) == Place::kOther) {
						a_values.erase(i.args[k]);
					}
				}
			}
		});
		each([](QuestFacts::Function& f, const QuestFacts::ByName<std::string>& a_values) {
			for (auto& i : f.code) {
				for (std::size_t k = 0; k < i.args.size(); ++k) {
					if (PlaceOf(i.op, k) != Place::kRead) {
						continue;
					}
					if (const auto it = a_values.find(i.args[k]); it != a_values.end()) {
						i.args[k] = it->second;
					}
				}
			}
		});
	}

	bool Reader::Extends(std::string a_type, std::string_view a_base) const
	{
		for (int up = 0; up < 16 && !a_type.empty(); ++up) {
			if (QuestFacts::Same(a_type, a_base)) {
				return true;
			}
			const auto* script = _world.ScriptOf(a_type);
			a_type = script ? script->parent : std::string{};
		}
		return false;
	}

	void Reader::Rename()
	{
		constexpr Form PLAYER_REF = 0x14, PLAYER_FACTION = 0x1C21C;  // the engine's own forms, the same in every load order
		// each script's properties, with what every form that has the script gives them; none where two differ
		using Held = std::map<std::string, std::optional<Form>, QuestFacts::CaseLess>;
		std::map<std::string, Held, QuestFacts::CaseLess> byScript;
		std::map<std::string, int, QuestFacts::CaseLess>  holders;
		const auto note = [&](const std::string& a_script, const QuestFacts::ByName<std::vector<Form>>& a_properties) {
			auto&      values = byScript[a_script];
			const bool first = holders[a_script]++ == 0;
			for (auto& [name, form] : values) {
				if (!a_properties.contains(name)) {
					form.reset();  // left empty here: not the same everywhere
				}
			}
			for (const auto& [name, forms] : a_properties) {
				const auto form = forms.size() == 1 ? std::optional{ forms.front() } : std::nullopt;
				const auto [it, added] = values.emplace(name, first ? form : std::nullopt);
				if (!added && it->second != form) {
					it->second.reset();
				}
			}
		};
		for (const auto& [form, quest] : _world.quests) {
			// a script's parents too: what the mod extends has its properties filled on the same quest
			std::set<std::string, QuestFacts::CaseLess> noted;
			for (auto s : quest.scripts) {
				for (int up = 0; up < 16 && !s.empty() && noted.insert(s).second; ++up) {
					note(s, quest.properties);
					const auto* script = _world.ScriptOf(s);
					s = script ? script->parent : std::string{};
				}
			}
		}
		for (const auto& [form, scene] : _world.scenes) {
			if (!scene.script.empty()) {
				note(scene.script, scene.properties);
			}
		}
		for (const auto& [form, line] : _world.infos) {
			if (!line.script.empty()) {
				note(line.script, line.properties);
			}
		}
		std::map<std::string, QuestFacts::ByName<std::string>, QuestFacts::CaseLess> renamed;  // script -> variable -> what it is called now
		for (auto& [name, script] : _world.scripts) {
			const auto values = byScript.find(name);
			if (values == byScript.end()) {
				continue;
			}
			for (const auto& [property, form] : values->second) {
				const auto var = "::" + property + "_var";
				const auto type = script.types.find(var);
				if (!form || type == script.types.end()) {
					continue;
				}
				std::string to;
				if (*form == PLAYER_REF) {
					to = "::PlayerRef_var";
				} else if (*form == PLAYER_FACTION) {
					to = "::PlayerFaction_var";
				} else if ((_world.QuestOf(*form) && Extends(type->second, "Quest")) || (_world.SceneOf(*form) && Extends(type->second, "Scene"))) {
					// an alias's property holds its quest's form too: its type is no quest's
					to = "::" + QuestFacts::World::NameOf(*form) + "_var";
				}
				if (!to.empty() && !QuestFacts::Same(to, var)) {
					renamed[name][var] = to;
				}
			}
			if (const auto it = renamed.find(name); it != renamed.end()) {
				for (const auto& [var, to] : it->second) {
					script.types.emplace(to, script.types.find(var)->second);  // its type goes with it
				}
			}
		}
		for (auto& f : _world.functions) {
			const auto names = renamed.find(f.script);
			if (names == renamed.end()) {
				continue;
			}
			for (auto& i : f.code) {
				for (auto& a : i.args) {
					if (const auto it = names->second.find(a); it != names->second.end()) {
						a = it->second;
					}
				}
			}
		}
	}
}
