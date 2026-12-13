#include "game/QuestClassifierGame.h"

#include "Config.h"
#include "MainThread.h"
#include "PexReader.h"
#include "QuestClassifier.h"
#include "QuestFacts.h"
#include "game/Papyrus.h"
#include "game/QuestClassifierReport.h"
#include "game/QuestFilter.h"
#include "game/QuestStageLayout.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace QuestClassifierGame
{
	namespace
	{
		using QuestFacts::Form;
		using Clock = std::chrono::steady_clock;

		// The four masters, in StageRules::File's order: their quests keep their hand rows, and are judged only to compare.
		constexpr std::array<std::string_view, 4> MASTERS{ "Fallout4.esm", "DLCCoast.esm", "DLCRobot.esm", "DLCNukaWorld.esm" };

		constexpr std::size_t MAX_SCRIPTS = 8000;           // read for one load order; past it, a script is as one that could not be read
		constexpr std::uint64_t MAX_SCRIPT_BYTES = 8 << 20;  // a .pex bigger than this is not read (the base game's biggest is under 300 KB)
		constexpr std::size_t MAX_STAGE_LINES = 5000;      // logged; the rest are kept for the dev command
		constexpr auto        TIME_BUDGET = std::chrono::minutes(2);

		struct QuestInfo
		{
			std::string              plugin;  // the file that made it ("" none loaded has it)
			std::uint32_t            local = 0;
			bool                     light = false;
			int                      master = -1;  // StageRules::File, or -1 for another plugin's
			std::string              editorId;
			std::string              name;
			int                      type = 0;
			bool                     shared = false;  // QuestFilter::Watched
			std::vector<std::string> scripts;         // bound to it
			std::vector<int>         stages;          // ascending
		};

		struct Gathered
		{
			QuestFacts::World                     world;
			std::map<Form, QuestInfo>             quests;
			std::map<std::uint32_t, std::uint8_t> masterOf;  // a master's load index -> StageRules::File
			std::size_t                           bound = 0;  // quests with a script bound
			bool                                  masters = false;
		};

		std::atomic<bool> stopping{ false };
		std::atomic<bool> begun{ false };

		std::mutex                               resultsLock;
		std::map<Form, std::vector<std::string>> blocks;  // each judged quest's lines
		std::string                              progress = "not started (it starts at data load)";

		void SetProgress(std::string a_text)
		{
			std::scoped_lock lock{ resultsLock };
			progress = std::move(a_text);
		}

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

		// The plugin that made a form, by its ID (a light plugin's by its FE index).
		const RE::TESFile* FileOfId(std::uint32_t a_formId)
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return nullptr;
			}
			if ((a_formId >> 24) == 0xFE) {
				return handler->LookupLoadedLightModByIndex(static_cast<std::uint16_t>((a_formId >> 12) & 0xFFF));
			}
			return handler->LookupLoadedModByIndex(static_cast<std::uint8_t>(a_formId >> 24));
		}

		// A script VM object's handle as the form it stands for: GameScript::HandlePolicy::GetHandleForObject (+109A4F0)
		// gives a form 0xFFFF << 32 | its form ID, and an alias its ID << 32 | its quest's form ID (questscan's VMAD reading
		// gives an alias property its quest's form too); an inventory item or an active effect has a tag in the top 16
		// bits, and no form here.
		std::optional<Form> FormOfHandle(std::size_t a_handle)
		{
			if ((a_handle >> 48) != 0 || static_cast<std::uint32_t>(a_handle) == 0) {
				return std::nullopt;
			}
			return static_cast<Form>(a_handle & 0xFFFFFFFF);
		}

		void FormsOf(const RE::BSScript::Variable& a_var, std::vector<Form>& a_into)
		{
			if (a_var.is<RE::BSScript::Object>()) {
				if (const auto object = RE::BSScript::get<RE::BSScript::Object>(a_var)) {
					if (const auto form = FormOfHandle(object->GetHandle())) {
						a_into.push_back(*form);
					}
				}
			} else if (a_var.is<RE::BSScript::Array>()) {
				if (const auto array = RE::BSScript::get<RE::BSScript::Array>(a_var)) {
					for (const auto& element : *array) {
						if (element.is<RE::BSScript::Object>()) {
							FormsOf(element, a_into);
						}
					}
				}
			}
		}

		// The scripts bound to a quest, and its scripts' object properties' forms into a_quest (the first with forms of
		// each name stays, as questscan keeps the first of a VMAD's).
		std::vector<std::string> BoundTo(RE::TESQuest* a_quest, QuestFacts::Quest& a_facts)
		{
			std::vector<std::string> names;
			const auto               game = RE::GameVM::GetSingleton();
			const auto               vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return names;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), a_quest);
			if (handle == handles.EmptyHandle()) {
				return names;
			}
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto  type = a_object ? a_object->type.get() : nullptr;
				const char* name = type ? type->GetName() : nullptr;
				if (!name || !*name) {
					return Papyrus::BOUND_NEXT;
				}
				names.emplace_back(name);
				for (const RE::BSScript::ObjectTypeInfo* cls = type; cls; cls = cls->GetParent()) {
					const auto* properties = cls->GetPropertyIter();
					for (std::uint32_t p = 0; properties && p < cls->GetNumProperties(); ++p) {
						const char* property = properties[p].name.c_str();
						if (!property || !*property || a_facts.properties.contains(property)) {
							continue;
						}
						const auto* var = a_object->GetProperty(properties[p].name);
						std::vector<Form> forms;
						if (var) {
							FormsOf(*var, forms);
						}
						if (!forms.empty()) {
							a_facts.properties.emplace(property, std::move(forms));
						}
					}
				}
				return Papyrus::BOUND_NEXT;
			} };
			vm->ForEachBoundObject(handle, visit);
			return names;
		}

		// On the main thread: every quest's facts, the factions, and which quests are to be judged.
		std::unique_ptr<Gathered> Gather()
		{
			auto       g = std::make_unique<Gathered>();
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return g;
			}
			for (std::size_t k = 0; k < MASTERS.size(); ++k) {
				if (const auto* file = handler->LookupLoadedModByName(MASTERS[k])) {
					g->masterOf[file->compileIndex] = static_cast<std::uint8_t>(k);
				}
			}
			g->masters = Config::Get().devChannel;
			g->world.scenesRead = false;
			std::map<std::string, std::set<Form>, QuestFacts::CaseLess> attached;  // script -> the quests it is bound to
			for (const auto quest : handler->GetFormArray<RE::TESQuest>()) {
				if (!quest) {
					continue;
				}
				const Form  form = quest->GetFormID();
				auto&       facts = g->world.quests[form];
				const char* editorId = quest->formEditorID.c_str();
				facts.form = form;
				facts.editorId = editorId ? editorId : "";
				facts.type = quest->data.questType;
				facts.flags = quest->data.flags;
				for (const auto s : QuestStageLayout::StartUps(quest)) {
					facts.startup.push_back(s);
				}
				QuestInfo info;
				const auto* file = FileOfId(form);
				info.plugin = file ? file->GetFilename() : "";
				info.light = (form >> 24) == 0xFE;
				info.local = info.light ? form & 0xFFF : form & 0xFFFFFF;
				if (const auto it = g->masterOf.find(form >> 24); it != g->masterOf.end() && !info.light) {
					info.master = it->second;
				}
				info.editorId = facts.editorId;
				info.name = std::string{ RE::TESFullName::GetFullName(*quest) };
				info.type = quest->data.questType;
				info.shared = QuestFilter::Watched({ form, quest->data.questType, !quest->objectives.empty(), facts.editorId });
				for (const auto stage : quest->stages) {
					if (stage) {
						info.stages.push_back(QuestStageLayout::Of(stage)->data.index);
					}
				}
				std::ranges::sort(info.stages);
				info.stages.erase(std::ranges::unique(info.stages).begin(), info.stages.end());
				info.scripts = BoundTo(quest, facts);
				g->bound += !info.scripts.empty();
				for (const auto& s : info.scripts) {
					attached[s].insert(form);
				}
				g->quests.emplace(form, std::move(info));
			}
			for (const auto& [script, quests] : attached) {
				if (quests.size() == 1) {
					g->world.scriptQuests.emplace(script, *quests.begin());  // the one quest a script is attached to
				}
			}
			for (const auto faction : handler->GetFormArray<RE::TESFaction>()) {
				if (faction) {
					g->world.factionForms.insert(faction->GetFormID());
				}
			}
			return g;
		}

		// A script's .pex as the game's script loader opens it (+10DCEB0): "Scripts/<name>.pex", ':' made '\'.
		std::optional<std::vector<std::byte>> ReadScript(std::string_view a_name)
		{
			std::string path = "Scripts/";
			for (const char c : a_name) {
				path.push_back(c == ':' ? '\\' : c);
			}
			path += ".pex";
			RE::BSTSmartPointer<RE::BSResource::Stream> stream;
			if (RE::BSResource::GetOrCreateStream(path.c_str(), stream) != RE::BSResource::ErrorCode::kNone || !stream) {
				return std::nullopt;
			}
			if (stream->DoOpen() != RE::BSResource::ErrorCode::kNone) {
				return std::nullopt;
			}
			const std::uint64_t size = stream->totalSize;
			std::optional<std::vector<std::byte>> bytes;
			if (size > 0 && size <= MAX_SCRIPT_BYTES) {
				bytes.emplace(static_cast<std::size_t>(size));
				std::uint64_t have = 0;
				while (have < size) {
					std::uint64_t read = 0;
					if (stream->DoRead(bytes->data() + have, size - have, read) != RE::BSResource::ErrorCode::kNone || read == 0) {
						break;
					}
					have += read;
				}
				if (have != size) {
					bytes.reset();
				}
			}
			stream->DoClose();
			return bytes;
		}

		// The scripts a walk from the judged quests can reach, read into the world: each quest's bound scripts, and from
		// each script read, the scripts it names (its parent, its variables', parameters' and locals' types, the scripts its
		// static calls name, any script attached to one quest only and so that quest's) and the quests its code names by
		// editor ID (a variable named as a quest, with or without a leading p, as the walk finds them).
		class Reader
		{
		public:
			explicit Reader(Gathered& a_g) :
				g(a_g)
			{}

			void Quest(Form a_quest)
			{
				if (!quests.insert(a_quest).second) {
					return;
				}
				if (const auto it = g.quests.find(a_quest); it != g.quests.end()) {
					for (const auto& s : it->second.scripts) {
						Script(s);
					}
				}
			}

			void Script(std::string_view a_name)
			{
				if (a_name.empty() || a_name.ends_with("[]") || a_name.find('#') != std::string_view::npos || IsPlain(a_name) || tried.contains(a_name)) {
					return;
				}
				tried.emplace(a_name);
				todo.emplace_back(a_name);
				if (const auto it = g.world.scriptQuests.find(a_name); it != g.world.scriptQuests.end()) {
					Quest(it->second);
				}
			}

			void Run()
			{
				while (!todo.empty() && !stopping.load(std::memory_order_relaxed)) {
					const auto name = std::move(todo.front());
					todo.pop_front();
					if (read + failed >= MAX_SCRIPTS) {
						g.world.unread.insert(name);
						++skipped;
						continue;
					}
					const auto  bytes = ReadScript(name);
					std::string error;
					auto        script = bytes ? Pex::Read(*bytes, &error) : std::nullopt;
					if (!script || !QuestFacts::AddScript(g.world, *script, error)) {
						g.world.unread.insert(name);
						if (bytes && ++failed <= 20) {
							REX::WARN("QuestClassifier: {}.pex: {}", name, error);
						}
						failed += !bytes;
						continue;
					}
					++read;
					for (const auto& o : script->objects) {
						Script(o.parent);
						for (const auto& [var, type] : o.types) {
							Script(type);
						}
					}
					for (const auto& f : script->functions) {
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
								auto       q = byEditorId.find(n);
								if (q == byEditorId.end() && n.size() > 1 && (n[0] == 'p' || n[0] == 'P')) {
									q = byEditorId.find(std::string_view{ n }.substr(1));
								}
								if (q != byEditorId.end()) {
									Quest(q->second);
								}
							}
						}
					}
				}
			}

			// each quest read's fragments, by the Creation Kit's naming rule: Fragment_Stage_NNNN_Item_MM of a script bound
			// to it, in the empty state, by item within a stage
			void Fragments()
			{
				for (const auto form : quests) {
					const auto info = g.quests.find(form);
					auto       facts = g.world.quests.find(form);
					if (info == g.quests.end() || facts == g.world.quests.end()) {
						continue;
					}
					std::map<std::pair<int, int>, const QuestFacts::Function*> found;
					for (const auto& s : info->second.scripts) {
						const auto* script = g.world.ScriptOf(s);
						if (!script) {
							continue;
						}
						for (const auto* f : script->functions) {
							if (!f->state.empty()) {
								continue;
							}
							if (const auto at = StageOf(f->name)) {
								found.try_emplace(*at, f);
							}
						}
					}
					for (const auto& [at, f] : found) {
						facts->second.fragments[at.first].push_back(f);
					}
				}
			}

			Gathered&                                           g;
			std::set<Form>                                      quests;  // whose scripts were asked for
			std::set<std::string, QuestFacts::CaseLess>         tried;
			std::deque<std::string>                             todo;
			std::size_t                                         read = 0, failed = 0, skipped = 0;  // scripts read, not read (no file, or refused), past MAX_SCRIPTS
			QuestFacts::ByName<Form>                            byEditorId;

		private:
			static bool IsPlain(std::string_view a_type)
			{
				for (const auto plain : { "Int", "Float", "Bool", "String", "Var", "None", "ScriptObject" }) {
					if (QuestFacts::Same(a_type, plain)) {
						return true;
					}
				}
				return false;
			}

			// (stage, item) of Fragment_Stage_NNNN_Item_MM
			static std::optional<std::pair<int, int>> StageOf(std::string_view a_name)
			{
				constexpr std::string_view head = "Fragment_Stage_", middle = "_Item_";
				if (a_name.size() <= head.size() || !QuestFacts::Same(a_name.substr(0, head.size()), head)) {
					return std::nullopt;
				}
				a_name.remove_prefix(head.size());
				int        stage = 0, item = 0;
				const auto s = std::from_chars(a_name.data(), a_name.data() + a_name.size(), stage);
				if (s.ec != std::errc{}) {
					return std::nullopt;
				}
				std::string_view rest{ s.ptr, static_cast<std::size_t>(a_name.data() + a_name.size() - s.ptr) };
				if (rest.size() <= middle.size() || !QuestFacts::Same(rest.substr(0, middle.size()), middle)) {
					return std::nullopt;
				}
				rest.remove_prefix(middle.size());
				const auto i = std::from_chars(rest.data(), rest.data() + rest.size(), item);
				if (i.ec != std::errc{} || i.ptr != rest.data() + rest.size()) {
					return std::nullopt;
				}
				return std::pair{ stage, item };
			}
		};

		std::string QuestName(const QuestInfo& a_info)
		{
			return std::format("{} {:0{}X} {}", a_info.plugin.empty() ? "?" : a_info.plugin, a_info.local, a_info.light ? 3 : 6, a_info.editorId.empty() ? "-" : a_info.editorId);
		}

		// The masters' file and local ID for a form of theirs (StageRules' keys), or the form as it is.
		Form MasterKey(const Gathered& a_g, Form a_form)
		{
			if ((a_form >> 24) != 0xFE) {
				if (const auto it = a_g.masterOf.find(a_form >> 24); it != a_g.masterOf.end()) {
					return static_cast<Form>(it->second) << 24 | (a_form & 0xFFFFFF);
				}
			}
			return a_form;
		}

		void Work(std::unique_ptr<Gathered> a_g)
		{
			auto&      g = *a_g;
			const auto start = Clock::now();
			Reader     reader{ g };
			for (const auto& [form, quest] : g.world.quests) {
				reader.byEditorId.emplace(quest.editorId, form);
			}
			std::vector<Form> mods, masters;
			std::set<std::string> plugins;
			for (const auto& [form, info] : g.quests) {
				if (!info.shared || info.stages.empty()) {
					continue;
				}
				if (info.master < 0) {
					mods.push_back(form);
					plugins.insert(info.plugin);
				} else if (g.masters) {
					masters.push_back(form);
				}
			}
			for (const auto form : mods) {
				reader.Quest(form);
			}
			for (const auto form : masters) {
				reader.Quest(form);
			}
			reader.Run();
			reader.Fragments();
			g.world.Index();
			const auto readIn = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
			REX::INFO("QuestClassifier: shadow mode, nothing applied: {} shared quests of {} other plugins to judge{}; {} of {} quests have scripts bound; {} scripts read, {} could not be read{}, in {} ms",
				mods.size(), plugins.size(), g.masters ? std::format(", and {} of the masters' to compare", masters.size()) : std::string{}, g.bound, g.quests.size(),
				reader.read, reader.failed, reader.skipped ? std::format(" and {} past the most read", reader.skipped) : std::string{}, readIn);

			std::size_t lines = 0, judged = 0, unknown = 0, found = 0;
			bool        late = false;
			const auto  judge = [&](QuestClassifier::Classifier& a_classifier, Form a_form, bool a_log, QuestClassifierReport::Against* a_against) {
				if (late) {
					return;
				}
				const auto& info = g.quests.at(a_form);
				const auto& facts = g.world.quests.at(a_form);
				// a script of its own that could not be read may hold any stage's fragment: every verdict on it is unknown
				const auto unread = std::ranges::find_if(info.scripts, [&](const std::string& a_name) { return g.world.unread.contains(a_name); });
				std::vector<std::string> block;
				block.push_back(std::format("QuestClassifier: {} '{}' (type {}, {} stages, {} with a fragment)", QuestName(info), info.name, info.type, info.stages.size(),
					facts.fragments.size()));
				for (const auto stage : info.stages) {
					if (stopping.load(std::memory_order_relaxed) || Clock::now() - start > TIME_BUDGET) {
						late = true;
						break;
					}
					auto v = a_classifier.Judge(a_form, stage);
					if (unread != info.scripts.end() && !v.unknown) {
						v.unknown = true;
						v.why = std::format("its script {} could not be read", *unread);
					}
					++judged;
					unknown += v.unknown;
					found += v.moves || v.hostileChain || v.wait;
					block.push_back(std::format("QuestClassifier: {} stage {}: {}", QuestName(info), stage, QuestClassifierReport::Words(v)));
					if (a_against) {
						QuestClassifierReport::Judged j{ MasterKey(g, a_form), stage, v.moves, v.wait };
						j.unknown = v.unknown;
						for (const auto& row : v.hostile) {
							j.hostile.emplace(MasterKey(g, row.faction), static_cast<int>(row.call));
						}
						QuestClassifierReport::Add(*a_against, j);
					}
				}
				for (const auto& line : block) {
					if (a_log && lines++ < MAX_STAGE_LINES) {
						REX::INFO("{}", line);
					}
				}
				std::scoped_lock lock{ resultsLock };
				blocks[a_form] = std::move(block);
			};
			{
				QuestClassifier::Classifier classifier{ g.world };
				for (const auto form : mods) {
					judge(classifier, form, true, nullptr);
				}
			}
			if (lines > MAX_STAGE_LINES) {
				REX::INFO("QuestClassifier: {} more lines not logged (the dev command questverdicts shows any quest's)", lines - MAX_STAGE_LINES);
			}
			const auto modsJudged = judged, modsFound = found, modsUnknown = unknown;
			if (!masters.empty()) {
				QuestClassifierReport::Against against;
				QuestClassifier::Classifier    classifier{ g.world };
				for (const auto form : masters) {
					judge(classifier, form, false, &against);
				}
				REX::INFO("QuestClassifier: the masters against the hand tables: {}", QuestClassifierReport::Summary(against, 20));
			}
			const auto seconds = std::chrono::duration<double>(Clock::now() - start).count();
			REX::INFO("QuestClassifier: {} stages of other plugins judged ({} with an effect found, {} unknown){} in {:.1f} s",
				modsJudged, modsFound, modsUnknown, late ? (stopping ? "; stopped as the game quit" : "; stopped at the time budget, the rest not judged") : "", seconds);
			SetProgress(std::format("done: {} stages judged in {:.1f} s{}", judged, seconds, late ? " (stopped early)" : ""));
		}
	}

	namespace
	{
		std::atomic<bool> deferred{ false };

		// On the main thread: the facts now, judged on a worker. With no quest's script bound yet (the VM binds them as the
		// forms are made; should it be later in some game), once more at the first game loaded.
		void Begin(bool a_atLoad)
		{
			std::unique_ptr<Gathered> g;
			try {
				g = Gather();
			} catch (const std::exception& e) {
				REX::ERROR("QuestClassifier: reading the quests: {}", e.what());
				SetProgress("failed reading the quests");
				return;
			}
			if (g->bound == 0 && !a_atLoad) {
				REX::INFO("QuestClassifier: of {} quests, none has a script bound yet at data load; judged at the first game loaded", g->quests.size());
				SetProgress("waiting for the first game loaded (no quest's scripts bound at data load)");
				deferred = true;
				return;
			}
			SetProgress("judging");
			std::thread([g = std::move(g)]() mutable {
				try {
					Work(std::move(g));
				} catch (const std::exception& e) {
					REX::ERROR("QuestClassifier: {}", e.what());
					SetProgress(std::format("failed: {}", e.what()));
				}
			}).detach();
		}
	}

	void OnDataReady()
	{
		if (begun.exchange(true)) {
			return;
		}
		SetProgress("waiting for the main thread");
		MainThread::Post([] { Begin(false); });
	}

	void OnGameLoaded()
	{
		if (deferred.exchange(false)) {
			Begin(true);
		}
	}

	void Stop() { stopping = true; }

	std::string Describe(std::uint32_t a_quest)
	{
		std::scoped_lock lock{ resultsLock };
		if (const auto it = blocks.find(a_quest); it != blocks.end()) {
			std::string text;
			for (const auto& line : it->second) {
				text += (text.empty() ? "" : " | ") + line;  // one line: the dev channel answers a line
			}
			return text;
		}
		return std::format("{:08X}: no verdicts (judged: shared quests of plugins other than the four masters, and the masters' with the developer channel on); the classifier is {}",
			a_quest, progress);
	}
}
