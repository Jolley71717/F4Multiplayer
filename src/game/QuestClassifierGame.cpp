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
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <map>
#include <memory>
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

		constexpr std::size_t   MAX_SCRIPTS = 8000;           // read for one load order; past it, a script is as one that could not be read
		constexpr std::uint64_t MAX_SCRIPT_BYTES = 8 << 20;   // a .pex bigger than this is not read (the base game's biggest is under 300 KB)
		constexpr std::size_t   MAX_HELD = 256 << 20;         // the facts of all the scripts read, as AddScript counts them
		constexpr std::size_t   MAX_STAGE_LINES = 5000;       // logged; the rest are counted
		constexpr std::size_t   MAX_WARNINGS = 20;            // scripts named in the log that were there but could not be read
		constexpr auto          TIME_BUDGET = std::chrono::minutes(2);  // reading and judging, in all
		constexpr auto          STOP_WAIT = std::chrono::seconds(10);   // at quit, for the worker to leave its script or stage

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
			// its stage fragments as the game runs them (StageFragments), and the scripts they are in
			std::vector<QuestFacts::StageFragment> fragments;
			std::vector<std::string>               fragmentScripts;
		};

		struct Gathered
		{
			QuestFacts::World                     world;
			std::map<Form, QuestInfo>             quests;
			std::map<std::uint32_t, std::uint8_t> masterOf;  // a master's load index -> StageRules::File
			std::size_t                           bound = 0;  // quests with a script bound
			std::size_t                           withFragments = 0;       // quests with stage fragments in the game's table
			std::size_t                           fragmentProperties = 0;  // of them, whose fragment script's properties were read
			Clock::duration                       tableLocked{};           // the game's table of stage fragments held locked, in all
			bool                                  tableCut = false;        // that table outgrew the copy: every quest's verdict is unknown
			bool                                  dev = false;  // the developer channel: the masters judged, the lines kept
		};

		std::atomic<bool> stopping{ false };
		std::atomic<bool> begun{ false };

		std::mutex                               resultsLock;
		std::map<Form, std::vector<std::string>> blocks;  // each judged quest's lines, with the developer channel on
		std::string                              progress = "not started (it starts at the first game loaded)";

		// the worker, and whether it has finished (Stop waits for it)
		std::mutex              workerLock;
		std::condition_variable workerDone;
		std::thread*            worker = nullptr;  // never destroyed while joinable: Stop joins or detaches it, and one never stopped is left
		bool                    finished = false;

		void SetProgress(std::string a_text)
		{
			std::scoped_lock lock{ resultsLock };
			progress = std::move(a_text);
		}

		bool On() { return Config::Get().questClassifierShadow; }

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

		RE::BSTSmartPointer<RE::BSScript::IVirtualMachine> VM()
		{
			const auto game = RE::GameVM::GetSingleton();
			return game ? game->GetVM() : nullptr;
		}

		// The VM's handle of a quest, or none (no VM, or the empty handle).
		std::optional<std::uint64_t> HandleOf(RE::BSScript::IVirtualMachine& a_vm, RE::TESQuest* a_quest)
		{
			const auto& handles = a_vm.GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), a_quest);
			if (handle == handles.EmptyHandle()) {
				return std::nullopt;
			}
			return handle;
		}

		// On the main thread: the scripts bound to a quest, and its scripts' object properties' forms into a_facts (the first
		// with forms of each name stays, as questscan keeps the first of a VMAD's). ForEachBoundObject (+211A4A0) calls back
		// under the VM's lock of the bound scripts; each property's variable is copied by the VM's GetVariableValue
		// (+211BDC0), as the game reads one, and read from the copy (which holds what it points to).
		std::vector<std::string> BoundTo(RE::BSScript::IVirtualMachine& a_vm, RE::TESQuest* a_quest, QuestFacts::Quest& a_facts)
		{
			std::vector<std::string> names;
			const auto               handle = HandleOf(a_vm, a_quest);
			if (!handle) {
				return names;
			}
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto  type = a_object ? a_object->type.get() : nullptr;
				const char* name = type ? type->GetName() : nullptr;
				if (!name || !*name) {
					return Papyrus::BOUND_NEXT;
				}
				names.emplace_back(name);
				const RE::BSTSmartPointer<RE::BSScript::Object> self{ a_object };
				for (const RE::BSScript::ObjectTypeInfo* cls = type; cls; cls = cls->GetParent()) {
					const auto* properties = cls->GetPropertyIter();
					for (std::uint32_t p = 0; properties && p < cls->GetNumProperties(); ++p) {
						const char*         property = properties[p].name.c_str();
						const std::uint32_t index = properties[p].info.autoVarIndex;
						if (!property || !*property || index == static_cast<std::uint32_t>(-1) || a_facts.properties.contains(property)) {
							continue;
						}
						RE::BSScript::Variable var;
						std::vector<Form>      forms;
						if (Papyrus::detail::GetVariableValue(&a_vm, self, index, var)) {  // by its slot: CommonLibF4 overloads it
							FormsOf(var, forms);
						}
						if (!forms.empty()) {
							a_facts.properties.emplace(property, std::move(forms));
						}
					}
				}
				return Papyrus::BOUND_NEXT;
			} };
			a_vm.ForEachBoundObject(*handle, visit);
			return names;
		}

		// How the game runs a quest's stage fragment: its event handler (GameScript::FragmentEventHandler +10AF860, ID
		// 2250272) looks the quest's (stage, item) up in the VM's FragmentSystem (GameVM +368: questFragments, under
		// kQuestFragmentSpinLock, +10931F0 ID 2249900) for the script and function names, then +10ED9E0 (ID 2251346) takes
		// the quest's entry in FragmentSystem::boundScripts (+1095D00 ID 2249926, under kBindInfoSpinLock): if it is that
		// script, the call goes through IVirtualMachine::DispatchUnboundMethodCall (vfunc 0x2F) on a fresh object made from
		// it, else DispatchMethodCall (0x2E) on a script bound to the quest. The fragment script is that unbound one, not
		// among the scripts ForEachBoundObject shows (the first shadow runs found no fragment in any bound script), so a
		// stage's fragments are found in that table, and its script's properties in that entry. Both are filled as the
		// quest's VMAD is read (ObjectBindPolicy::ReadExtraInfo +10B9E10, ID 2250494 -> +10BB120, ID 2250501, which adds
		// each row by +1092E70, ID 2249899, and the fragment script by +1095BA0, ID 2249925).

		// FragmentSystem::boundScripts' value (BSScript::BoundScript, which CommonLibF4 only declares): the script, then
		// its properties held inline, each its name and its value packed as the VMAD gave it. +20F7470 (ID 2314644) walks
		// them (count = +10 >> 3, 0x20 each from +18); ConvertProperties (+10BA4F0, ID 2250498) turns each into a
		// Variable (+10BD240, +10BDC90: an object's value is a VM handle, +20F5C70; an array's count and elements,
		// +20F5D30, 8 bytes an object).
		struct BoundScriptView
		{
			std::uint32_t     refCount;   // 00
			std::uint32_t     pad04;      // 04
			RE::BSFixedString script;     // 08: compared with the fragment's script name by +10ED9E0
			std::uint32_t     countBits;  // 10: the properties' count << 3, and 3 bits of flags
			std::uint32_t     pad14;      // 14
		};
		static_assert(offsetof(BoundScriptView, script) == 0x08);
		static_assert(offsetof(BoundScriptView, countBits) == 0x10);
		static_assert(sizeof(BoundScriptView) == 0x18);  // the properties follow

		struct BoundPropertyView
		{
			RE::BSFixedString    name;      // 00
			std::uint32_t        typeBits;  // 08: the type in the low 16 bits (1 an object, 0x0B an array of them); 0x3 in the high 16 is one ConvertProperties skips (+10BD240)
			std::uint32_t        pad0C;     // 0C
			std::uint64_t        value;     // 10: an object's VM handle; an array's count in its low 32 bits
			const std::uint64_t* elements;  // 18: an array's elements
		};
		static_assert(offsetof(BoundPropertyView, typeBits) == 0x08);
		static_assert(offsetof(BoundPropertyView, value) == 0x10);
		static_assert(offsetof(BoundPropertyView, elements) == 0x18);
		static_assert(sizeof(BoundPropertyView) == 0x20);

		constexpr std::uint32_t MOST_PROPERTIES = 4096;  // of one fragment script: past it, the rest are not read
		constexpr std::uint32_t MOST_ELEMENTS = 4096;    // of one array property

		// On the main thread: every quest's stage fragments as the game runs them, by quest. Under the table's own lock
		// (the VM's threads take it to run a fragment) only references are copied: each row's Fragment, held by its
		// reference count (an atomic add, as the game's own BSTSmartPointer copies do), into room counted beforehand; its
		// names are made into strings once the lock is let go. a_locked: how long the lock was held, in all; a_cut: the
		// table kept growing past the room made for it, and some rows were left out.
		std::map<Form, std::vector<QuestFacts::StageFragment>> StageFragments(Clock::duration& a_locked, bool& a_cut)
		{
			using Fragment = RE::GameScript::FragmentSystem::Fragment;
			struct Row
			{
				Form                          quest;
				std::uint32_t                 stage;
				std::uint32_t                 item;
				RE::BSTSmartPointer<Fragment> fragment;
			};
			std::map<Form, std::vector<QuestFacts::StageFragment>> table;
			const auto game = RE::GameVM::GetSingleton();
			if (!game) {
				return table;
			}
			auto&      system = game->fragmentSystem;
			const auto each = [&](auto&& a_row) {
				for (const auto& quest : system.questFragments) {
					if (const auto* stages = quest.second.get()) {
						for (const auto& stage : stages->stageFragments) {
							if (const auto* items = stage.second.get()) {
								for (const auto& item : items->itemFragments) {
									if (item.second) {
										a_row(quest.first, stage.first, item.first, item.second);
									}
								}
							}
						}
					}
				}
			};
			std::size_t count = 0;
			auto        at = Clock::now();
			{
				RE::BSAutoLock lock{ system.kQuestFragmentSpinLock };
				each([&](auto, auto, auto, const auto&) { ++count; });
			}
			a_locked += Clock::now() - at;
			std::vector<Row> rows;
			// with room for rows added in between; a table that grew past it is copied again into room for all it had
			// (the game adds rows only as a form's script data is read, +10B9E10 ID 2250494, so a second copy is rare)
			for (int tries = 0; tries < 4; ++tries) {
				rows.clear();
				rows.reserve(count + count / 8 + 16);
				count = 0;
				at = Clock::now();
				{
					RE::BSAutoLock lock{ system.kQuestFragmentSpinLock };
					each([&](Form a_quest, std::uint32_t a_stage, std::uint32_t a_item, const RE::BSTSmartPointer<Fragment>& a_fragment) {
						if (rows.size() < rows.capacity()) {
							rows.push_back({ a_quest, a_stage, a_item, a_fragment });
						}
						++count;
					});
				}
				a_locked += Clock::now() - at;
				if (count <= rows.size()) {
					break;
				}
			}
			if (count > rows.size()) {
				a_cut = true;  // the stages of the rows left out are unknown (Gather)
			}
			for (const auto& row : rows) {
				const char* script = row.fragment->objectName.c_str();
				const char* function = row.fragment->functionName.c_str();
				if (script && *script && function && *function) {
					table[row.quest].push_back({ static_cast<int>(row.stage), static_cast<int>(row.item), script, function });
				}
			}
			rows.clear();  // the Fragments' references let go here, out of the lock
			for (auto& [form, list] : table) {
				std::ranges::sort(list, {}, [](const QuestFacts::StageFragment& r) { return std::pair{ r.stage, r.item }; });
			}
			return table;
		}

		// On the main thread: the forms the properties of a_quest's unbound fragment script hold (its entry in
		// FragmentSystem::boundScripts, if that is a_script) into a_facts, after its own scripts' (questscan keeps the first
		// of a name in the VMAD's order: the quest's own scripts, then its fragment script). True if it was there.
		bool FragmentProperties(Form a_quest, std::string_view a_script, QuestFacts::Quest& a_facts)
		{
			const auto game = RE::GameVM::GetSingleton();
			if (!game) {
				return false;
			}
			auto&          system = game->fragmentSystem;
			RE::BSAutoLock lock{ system.kBindInfoSpinLock };
			const auto     it = system.boundScripts.find(a_quest);
			if (it == system.boundScripts.end() || !it->second) {
				return false;
			}
			const auto* bound = reinterpret_cast<const BoundScriptView*>(it->second.get());
			const char* name = bound->script.c_str();
			if (!name || !QuestFacts::Same(name, a_script)) {
				return false;
			}
			const auto* properties = reinterpret_cast<const BoundPropertyView*>(reinterpret_cast<const std::byte*>(bound) + sizeof(BoundScriptView));
			const auto  count = std::min(bound->countBits >> 3, MOST_PROPERTIES);
			for (std::uint32_t p = 0; p < count; ++p) {
				const auto& property = properties[p];
				const char* key = property.name.c_str();
				if (!key || !*key || (property.typeBits >> 16) == 0x3 || a_facts.properties.contains(key)) {
					continue;
				}
				std::vector<Form> forms;
				const auto        type = property.typeBits & 0xFFFF;
				if (type == 1) {
					if (const auto form = FormOfHandle(property.value)) {
						forms.push_back(*form);
					}
				} else if (type == 0x0B && property.elements) {
					const auto elements = std::min(static_cast<std::uint32_t>(property.value), MOST_ELEMENTS);
					for (std::uint32_t k = 0; k < elements; ++k) {
						if (const auto form = FormOfHandle(property.elements[k])) {
							forms.push_back(*form);
						}
					}
				}
				if (!forms.empty()) {
					a_facts.properties.emplace(key, std::move(forms));
				}
			}
			return true;
		}

		// On the main thread: how many quests have a script bound, of how many.
		std::pair<std::size_t, std::size_t> BoundCount()
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			const auto vm = VM();
			if (!handler || !vm) {
				return {};
			}
			std::size_t bound = 0, quests = 0;
			for (const auto quest : handler->GetFormArray<RE::TESQuest>()) {
				if (!quest) {
					continue;
				}
				++quests;
				const auto handle = HandleOf(*vm, quest);
				if (!handle) {
					continue;
				}
				bool any = false;
				const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object*) {
					any = true;
					return RE::BSContainer::ForEachResult::kStop;
				} };
				vm->ForEachBoundObject(*handle, visit);
				bound += any;
			}
			return { bound, quests };
		}

		// On the main thread: every quest's facts, the factions, and which quests are to be judged.
		std::unique_ptr<Gathered> Gather()
		{
			auto       g = std::make_unique<Gathered>();
			const auto handler = RE::TESDataHandler::GetSingleton();
			const auto vm = VM();
			if (!handler || !vm) {
				return g;
			}
			for (std::size_t k = 0; k < MASTERS.size(); ++k) {
				if (const auto* file = handler->LookupLoadedModByName(MASTERS[k])) {
					g->masterOf[file->compileIndex] = static_cast<std::uint8_t>(k);
				}
			}
			g->dev = Config::Get().devChannel;
			g->world.scenesRead = false;
			auto fragments = StageFragments(g->tableLocked, g->tableCut);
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
				info.scripts = BoundTo(*vm, quest, facts);
				facts.scripts = info.scripts;
				g->bound += !info.scripts.empty();
				if (g->tableCut) {
					// named as a script that could not be read: a stage of the quest, or a verdict that reaches it, is unknown
					constexpr std::string_view cut = "(the game's stage fragments, not all copied)";
					facts.scripts.emplace_back(cut);
					g->world.unread.emplace(cut);
				}
				for (const auto& s : info.scripts) {
					attached[s].insert(form);  // its own scripts only, as questscan's NoteScripts: a fragment script names no quest
				}
				if (const auto it = fragments.find(form); it != fragments.end()) {
					info.fragments = std::move(it->second);
					++g->withFragments;
					for (const auto& row : info.fragments) {
						if (std::ranges::none_of(info.fragmentScripts, [&](const std::string& s) { return QuestFacts::Same(s, row.script); })) {
							info.fragmentScripts.push_back(row.script);
						}
					}
					bool read = false;
					for (const auto& s : info.fragmentScripts) {
						read = FragmentProperties(form, s, facts) || read;
						// a fragment script that could not be read makes a verdict that reaches the quest unknown, as one of
						// its own does
						if (std::ranges::none_of(facts.scripts, [&](const std::string& b) { return QuestFacts::Same(b, s); })) {
							facts.scripts.push_back(s);
						}
					}
					g->fragmentProperties += read;
				}
				g->quests.emplace(form, std::move(info));
			}
			g->world.scriptsBound = g->bound > 0;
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

		// A script's .pex as the game's script loader opens it (+10DCEB0): "Scripts/<name>.pex", ':' made '\'. None with
		// a_why empty: no such file; with a_why: there, but not read.
		std::optional<std::vector<std::byte>> ReadScript(std::string_view a_name, std::string& a_why)
		{
			a_why.clear();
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
			if (size == 0 || size > MAX_SCRIPT_BYTES) {
				a_why = size ? std::format("{} bytes, over the most read ({})", size, MAX_SCRIPT_BYTES) : "empty";
			} else {
				bytes.emplace(static_cast<std::size_t>(size));
				std::uint64_t have = 0;
				while (have < size && !stopping.load(std::memory_order_relaxed)) {
					std::uint64_t read = 0;
					if (stream->DoRead(bytes->data() + have, size - have, read) != RE::BSResource::ErrorCode::kNone || read == 0) {
						break;
					}
					have += read;
				}
				if (have != size) {
					a_why = std::format("read {} of its {} bytes", have, size);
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
					for (const auto& s : it->second.fragmentScripts) {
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

			// Reads until nothing is left, the game quits or a_deadline passes; a script not read for a limit (the count,
			// the bytes held, the time) is as one that could not be read.
			void Run(Clock::time_point a_deadline)
			{
				while (!todo.empty() && !stopping.load(std::memory_order_relaxed)) {
					if (Clock::now() > a_deadline) {
						late = true;
						for (auto& name : todo) {
							g.world.unread.insert(std::move(name));
						}
						skipped += todo.size();
						todo.clear();
						break;
					}
					const auto name = std::move(todo.front());
					todo.pop_front();
					if (read + missing + failed >= MAX_SCRIPTS || held >= MAX_HELD) {
						g.world.unread.insert(name);
						++skipped;
						continue;
					}
					std::string why;
					const auto  bytes = ReadScript(name, why);
					if (!bytes && why.empty()) {
						g.world.unread.insert(name);  // a script the game names with no file: the game's natives, mostly
						++missing;
						continue;
					}
					std::optional<Pex::Script> script;
					std::size_t                added = 0;
					if (bytes) {
						script = Pex::Read(*bytes, &why);
					}
					if (!script || !QuestFacts::AddScript(g.world, *script, why, &added, MAX_HELD - held)) {
						g.world.unread.insert(name);
						if (++failed <= MAX_WARNINGS) {
							REX::WARN("QuestClassifier: {}.pex: {}", name, why);
						}
						continue;
					}
					held += added;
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

			// each quest read's fragments, from the game's own table of them (StageFragments): what the game runs for a
			// stage, whatever the function is named
			void Fragments()
			{
				for (const auto form : quests) {
					if (const auto info = g.quests.find(form); info != g.quests.end()) {
						QuestFacts::AddFragments(g.world, form, info->second.fragments);
					}
				}
			}

			Gathered&                                   g;
			std::set<Form>                              quests;  // whose scripts were asked for
			std::set<std::string, QuestFacts::CaseLess> tried;
			std::deque<std::string>                     todo;
			// scripts read; with no file; there but refused (too big, not a .pex, or past the bytes held); not tried for a
			// limit (MAX_SCRIPTS, MAX_HELD, the time)
			std::size_t              read = 0, missing = 0, failed = 0, skipped = 0;
			std::size_t              held = 0;  // bytes of facts, as AddScript counts them
			bool                     late = false;  // stopped at the time budget
			QuestFacts::ByName<Form> byEditorId;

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
			const auto deadline = start + TIME_BUDGET;
			Reader     reader{ g };
			for (const auto& [form, quest] : g.world.quests) {
				reader.byEditorId.emplace(quest.editorId, form);
			}
			std::vector<Form>     mods, masters;
			std::set<std::string> plugins;
			for (const auto& [form, info] : g.quests) {
				if (!info.shared || info.stages.empty()) {
					continue;
				}
				if (info.master < 0) {
					mods.push_back(form);
					plugins.insert(info.plugin);
				} else if (g.dev) {
					masters.push_back(form);
				}
			}
			for (const auto form : mods) {
				reader.Quest(form);
			}
			for (const auto form : masters) {
				reader.Quest(form);
			}
			reader.Run(deadline);
			reader.Fragments();
			g.world.Index();
			const auto readIn = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
			REX::INFO("QuestClassifier: shadow mode, nothing applied: {} shared quests of {} other plugins to judge{}; {} scripts read ({} MB of facts), {} named with no file, {} not read{}{}, in {} ms",
				mods.size(), plugins.size(), g.dev ? std::format(", and {} of the masters' to compare", masters.size()) : std::string{}, reader.read, reader.held >> 20,
				reader.missing, reader.failed, reader.failed > MAX_WARNINGS ? std::format(" (the first {} named above)", MAX_WARNINGS) : std::string{},
				reader.skipped ? std::format(", {} past a limit{}", reader.skipped, reader.late ? " (the time)" : "") : std::string{}, readIn);

			std::size_t lines = 0, judged = 0, unknown = 0, found = 0;
			bool        late = reader.late;
			const auto  judge = [&](QuestClassifier::Classifier& a_classifier, Form a_form, bool a_log, QuestClassifierReport::Against* a_against) {
				if (late) {
					return;
				}
				const auto&              info = g.quests.at(a_form);
				const auto&              facts = g.world.quests.at(a_form);
				std::vector<std::string> block;
				const auto               put = [&](std::string a_line) {
					if (a_log && lines++ < MAX_STAGE_LINES) {
						REX::INFO("{}", a_line);
					}
					if (g.dev) {
						block.push_back(std::move(a_line));
					}
				};
				put(std::format("QuestClassifier: {} '{}' (type {}, {} stages, {} with a fragment, {} scripts bound)", QuestName(info), info.name, info.type, info.stages.size(),
					facts.fragments.size(), info.scripts.size()));
				for (const auto stage : info.stages) {
					if (stopping.load(std::memory_order_relaxed) || Clock::now() > deadline) {
						late = true;
						break;
					}
					const auto v = a_classifier.Judge(a_form, stage);  // unknown when a script of the quest could not be read
					++judged;
					unknown += v.unknown;
					found += v.moves || v.hostileChain || v.wait;
					put(std::format("QuestClassifier: {} stage {}: {}", QuestName(info), stage, QuestClassifierReport::Words(v)));
					if (a_against) {
						QuestClassifierReport::Judged j{ MasterKey(g, a_form), stage, v.moves, v.wait };
						j.unknown = v.unknown;
						for (const auto& row : v.hostile) {
							j.hostile.emplace(MasterKey(g, row.faction), static_cast<int>(row.call));
						}
						QuestClassifierReport::Add(*a_against, j);
					}
				}
				if (g.dev) {
					std::scoped_lock lock{ resultsLock };
					blocks[a_form] = std::move(block);
				}
			};
			{
				QuestClassifier::Classifier classifier{ g.world };
				for (const auto form : mods) {
					judge(classifier, form, true, nullptr);
				}
			}
			if (lines > MAX_STAGE_LINES) {
				REX::INFO("QuestClassifier: {} more lines not logged{}", lines - MAX_STAGE_LINES, g.dev ? " (the dev command questverdicts shows any quest's)" : "");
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

		// On the main thread, at the first game loaded: the facts now, judged on a worker.
		void Begin()
		{
			std::unique_ptr<Gathered> g;
			const auto                start = Clock::now();  // Gather runs on the main thread: the frame waits for it
			try {
				g = Gather();
			} catch (const std::exception& e) {
				REX::ERROR("QuestClassifier: reading the quests: {}", e.what());
				SetProgress("failed reading the quests");
				return;
			}
			const auto took = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
			const auto locked = std::chrono::duration_cast<std::chrono::microseconds>(g->tableLocked).count();
			REX::INFO("QuestClassifier: at the first game loaded, {} of {} quests have scripts bound{}; {} have stage fragments in the game's table{}, {} with their fragment script's properties; read on the main thread in {} us, the fragment table locked for {} us of it",
				g->bound, g->quests.size(), g->bound ? "" : " (none: every verdict is unknown)", g->withFragments,
				g->tableCut ? " (it kept growing and was not all copied: every verdict is unknown)" : "", g->fragmentProperties, took, locked);
			SetProgress("judging");
			std::scoped_lock lock{ workerLock };
			if (stopping) {
				return;
			}
			worker = new std::thread([g = std::move(g)]() mutable {
				try {
					Work(std::move(g));
				} catch (const std::exception& e) {
					REX::ERROR("QuestClassifier: {}", e.what());
					SetProgress(std::format("failed: {}", e.what()));
				}
				{
					std::scoped_lock done{ workerLock };
					finished = true;
				}
				workerDone.notify_all();
			});
		}
	}

	void OnDataReady()
	{
		if (!On()) {
			SetProgress("off (bQuestClassifierShadow = false in the ini)");
			return;
		}
		SetProgress("waiting for the first game loaded");
		MainThread::Post([] {
			const auto [bound, quests] = BoundCount();
			REX::INFO("QuestClassifier: shadow mode on; at data load {} of {} quests have scripts bound; judged at the first game loaded, once the engine has bound them",
				bound, quests);
		});
	}

	void OnGameLoaded()
	{
		if (!On() || begun.exchange(true)) {
			return;
		}
		SetProgress("waiting for the main thread");
		MainThread::Post([] { Begin(); });
	}

	void Stop()
	{
		stopping = true;
		std::unique_lock lock{ workerLock };
		if (!worker || !worker->joinable()) {
			return;
		}
		if (workerDone.wait_for(lock, STOP_WAIT, [] { return finished; })) {
			worker->join();  // past its last use of the lock: it has only to return
		} else {
			REX::WARN("QuestClassifier: the worker did not stop in {} s; left to the game's exit", STOP_WAIT.count());
			worker->detach();
		}
	}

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
		return std::format("{:08X}: no verdicts (judged with bQuestClassifierShadow on: shared quests of plugins other than the four masters, and the masters' with the developer channel on); the classifier is {}",
			a_quest, progress);
	}
}
