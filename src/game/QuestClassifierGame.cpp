#include "game/QuestClassifierGame.h"

#include "Config.h"
#include "MainThread.h"
#include "Platform.h"
#include "PluginDoors.h"
#include "PluginFills.h"
#include "PluginPicks.h"
#include "PluginPrint.h"
#include "PluginStages.h"
#include "QuestClassifier.h"
#include "QuestFacts.h"
#include "QuestReading.h"
#include "SceneClassifier.h"
#include "StageAuthority.h"
#include "game/ChildWalk.h"
#include "game/ModStories.h"
#include "game/Official.h"
#include "game/Papyrus.h"
#include "game/QuestChildren.h"
#include "game/QuestClassifierReport.h"
#include "game/QuestFilter.h"
#include "game/QuestStageLayout.h"
#include "game/ShareWork.h"
#include "game/Slices.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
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
		constexpr std::size_t   MAX_UNSHARED_LINES = 200;     // other plugins' quests a session doesn't share, named in the log
		constexpr std::size_t   MAX_WARNINGS = 20;            // scripts named in the log that were there but could not be read
		constexpr auto          TIME_BUDGET = std::chrono::minutes(2);  // reading and judging, in all
		constexpr std::size_t   SLICE = 32;                             // forms read between two looks at the frame's time
		constexpr std::size_t   NAMES_SLICE = 256;                      // ... and rows of a fragment table named
		constexpr auto          FRAME_SHARE = std::chrono::milliseconds(2);  // of the main thread, while the plan's facts are read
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
			bool                     story = false;   // not shared, but a story filed under no type (QuestFilter::IsUntypedStory): "would be shared"
			QuestFilter::Untyped     untyped;         // what that is judged by (talks: from the scenes, in Work)
			bool                     fromEvent = false;  // the story manager starts it (TESQuest::eventID)
			std::vector<int>         stages;          // ascending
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
			std::map<Form, QuestReading::Sources> sources;  // each quest's scripts and rows of the game's fragment table
			// by plugin: scenes, topics, lines, and slots of a topic's lines that held none
			std::map<std::string, std::array<std::size_t, 4>> dialogueCounts;
			// whether the scenes and dialogue were read (a scene or line fragment table that kept growing leaves them unread, as before)
			bool dialogue = false;
			// for NoteStages, on the worker: whose record of each scene and line the game took, those files' names, and every loaded
			// plugin's by its load index (a light one's by 0xFE000 and up)
			std::map<Form, const RE::TESFile*>        recordOf;
			std::map<const RE::TESFile*, std::string> fileNames;
			std::map<Form, std::string>               byIndex;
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
					// The variable's copy holds the array itself, not its elements: a script that adds to it or takes from it moves
					// them, under this lock (ArrayAdd's +2148AC0 ID 2315695, ArrayRemoveLast's +2149700 ID 2315697).
					RE::BSAutoLock lock{ array->elementsLock };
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

		// On the main thread: the scripts bound to a quest, and its scripts' object properties' forms into a_facts (one that two of
		// them hold with different forms is none's: QuestReading::Hold). ForEachBoundObject (+211A4A0) calls back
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
						if (!property || !*property || index == static_cast<std::uint32_t>(-1)) {
							continue;
						}
						RE::BSScript::Variable var;
						std::vector<Form>      forms;
						if (Papyrus::detail::GetVariableValue(&a_vm, self, index, var)) {  // by its slot: CommonLibF4 overloads it
							FormsOf(var, forms);
						}
						QuestReading::Hold(a_facts.properties, a_facts.split, property, std::move(forms));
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

		// On the main thread: the forms the properties of a form's unbound fragment script hold (its entry in
		// FragmentSystem::boundScripts, if that is a_script) into a_properties, beside a quest's own scripts' (a_split:
		// QuestReading::Hold). A scene's and a line's are kept in the same table by their form
		// (+10BB670 ID 2250504 and +10BB430 ID 2250503, each through +1095BA0 ID 2249925). True if it was there.
		bool FragmentProperties(Form a_form, std::string_view a_script, QuestFacts::ByName<std::vector<Form>>& a_properties, std::set<std::string, QuestFacts::CaseLess>& a_split)
		{
			const auto game = RE::GameVM::GetSingleton();
			if (!game) {
				return false;
			}
			auto&          system = game->fragmentSystem;
			RE::BSAutoLock lock{ system.kBindInfoSpinLock };
			const auto     it = system.boundScripts.find(a_form);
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
				if (!key || !*key || (property.typeBits >> 16) == 0x3) {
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
				QuestReading::Hold(a_properties, a_split, key, std::move(forms));
			}
			return true;
		}

		// ---- Scenes and dialogue, as the game holds them ------------------------------------------------------------
		//
		// The stages a scene, a phase, a timer action or a line sets are not in the forms: each Load puts them in a table of
		// the game's own keyed by the object, which nothing locks and the loader's thread changes for other quests, so they are
		// read from the plugins' files (NoteStages, PluginStages.h) and never asked of the game. A line's are set as it begins or
		// ends (+69F5A0 ID 2208465, with the line's event, +52E790 ID 2201722), then its shared info's (dataInfo); on its begin
		// it starts its scene (looked up by +69EBC0 ID 2208453; read from the files with the stages, PluginStages.h) unless
		// that waits for its end (StartSceneOnEnd, flag 1).
		// The fragments are the VM's FragmentSystem's, as a quest's stages' are: sceneFragments (begin, end, each action's
		// and each phase's begin and end, read from the scene's VMAD by +10BB670 ID 2250504 into +1093960, +1093AD0,
		// +1093C40, +1093DC0, +1094050, IDs 2249905-2249909, under kSceneFragmentSpinLock, FragmentSystem +A0) and
		// topicInfoFragments (begin, end: +10BB430 ID 2250503 into +1093400 and +1093570, IDs 2249901-2249902, under
		// kTopicInfoFragmentSpinLock, +68).
		// A scene action's topics (BGSSceneActionConversationBase's PTOP/NTOP/NETO/QTOP at +20, +412460 ID 2196780: the player's
		// four picks in a player dialogue action, the NPC's answers in an NPC response action; the player dialogue action's NPC
		// answers NPOT/NNGT/NNUT/NQUT at +98, +414450 ID 2196809; a dialogue action's DATA at +20, +63D7B0 ID 2206961), its alias
		// (ALID, +08: BGSSceneAction::Load +63D150 ID 2206940) and a start-scene action's scenes (STSC, +417E50 ID 2196846) are
		// CommonLibF4's fields, each checked against its Load.
		// A fragment table's rows, as StageFragments copies a quest's: under its lock only references are taken, into room
		// counted first; the names are read once the lock is let go. a_each(row) calls row(form, fragment) for each.
		using Fragment = RE::GameScript::FragmentSystem::Fragment;
		struct FragmentRow
		{
			Form                          form;
			RE::BSTSmartPointer<Fragment> fragment;
		};

		template <class Each>
		std::vector<FragmentRow> CopyRows(RE::BSSpinLock& a_lock, Each&& a_each, Clock::duration& a_locked, bool& a_cut)
		{
			std::size_t count = 0;
			auto        at = Clock::now();
			{
				RE::BSAutoLock lock{ a_lock };
				a_each([&](Form, const RE::BSTSmartPointer<Fragment>& a_fragment) { count += a_fragment != nullptr; });
			}
			a_locked += Clock::now() - at;
			std::vector<FragmentRow> rows;
			for (int tries = 0; tries < 4; ++tries) {
				rows.clear();
				rows.reserve(count + count / 8 + 16);
				count = 0;
				at = Clock::now();
				{
					RE::BSAutoLock lock{ a_lock };
					a_each([&](Form a_form, const RE::BSTSmartPointer<Fragment>& a_fragment) {
						if (!a_fragment) {
							return;
						}
						if (rows.size() < rows.capacity()) {
							rows.push_back({ a_form, a_fragment });
						}
						++count;
					});
				}
				a_locked += Clock::now() - at;
				if (count <= rows.size()) {
					break;
				}
			}
			a_cut = a_cut || count > rows.size();
			return rows;
		}

		using FragmentNamesOf = std::map<Form, std::pair<std::string, std::vector<std::string>>>;

		// each form's fragment script and the functions of it the game runs, from its rows (references let go here), in slices
		Slices::Work FragmentNames(std::vector<FragmentRow> a_rows, FragmentNamesOf& a_names)
		{
			std::size_t since = 0;
			for (const auto& row : a_rows) {
				if (++since % NAMES_SLICE == 0) {
					co_yield Slices::Next{};
				}
				const char* script = row.fragment->objectName.c_str();
				const char* function = row.fragment->functionName.c_str();
				if (!script || !*script || !function || !*function) {
					continue;
				}
				auto& [s, functions] = a_names[row.form];
				if (s.empty()) {
					s = script;
				}
				if (std::ranges::none_of(functions, [&](const std::string& f) { return QuestFacts::Same(f, function); })) {
					functions.emplace_back(function);
				}
			}
		}

		constexpr Form PLAYER_REF = 0x14;
		constexpr Form PLAYER_BASE = 0x7;

		// Who an alias of a_quest is, by how it is filled (BGSRefAlias::Load +62C850 ID 2206688: ALFR forced, its reference's
		// handle in fillData's first word; ALUA a unique actor, its TESNPC there after InitItem +62DA60 ID 2206689). The fill is
		// copied under the quest's alias lock, the reference looked up after it is let go (the layout: F4MPTypes.h,
		// BGSRefAliasFill_F4MP).
		QuestFacts::Speaker SpeakerOf(RE::TESQuest* a_quest, std::uint32_t a_alias, int a_hops = 0)
		{
			std::optional<std::uint16_t> fill;
			std::uint64_t                word = 0;
			std::uint64_t                second = 0;
			bool                         collection = false;
			{
				const RE::BSAutoReadLock lock{ a_quest->aliasAccessLock };
				for (const auto alias : a_quest->aliases) {
					if (!alias || alias->aliasID != a_alias) {
						continue;
					}
					const char*            type = alias->QType().c_str();
					const std::string_view kind = type ? type : "";
					if (kind == RE::BGSRefAlias::TYPE) {
						const auto* ref = static_cast<const RE::BGSRefAlias*>(alias);
						fill = ref->fillType;
						word = ref->fillData.data[0];
						second = ref->fillData.data[1];
					} else {
						collection = kind == "RefColl";
					}
					break;
				}
			}
			if (collection) {
				return QuestFacts::Speaker::kGeneric;
			}
			if (!fill) {
				return QuestFacts::Speaker::kUnknown;
			}
			switch (static_cast<RE::BGSRefAlias::FILL_TYPE>(*fill)) {
			case RE::BGSRefAlias::FILL_TYPE::kForced:
				{
					RE::ObjectRefHandle handle;
					const auto          native = static_cast<std::uint32_t>(word);
					std::memcpy(&handle, &native, sizeof(native));
					const auto ref = handle.get();
					if (!ref) {
						return QuestFacts::Speaker::kUnknown;
					}
					if (ref->GetFormID() == PLAYER_REF) {
						return QuestFacts::Speaker::kPlayer;
					}
					const auto* base = ref->GetObjectReference();
					const auto* npc = base ? base->As<RE::TESNPC>() : nullptr;
					return npc && npc->IsUnique() ? QuestFacts::Speaker::kUnique : QuestFacts::Speaker::kPlaced;
				}
			case RE::BGSRefAlias::FILL_TYPE::kUniqueActor:
				{
					// the player is a unique actor too (50 of the installed game's scene speakers are filled so)
					const auto* npc = reinterpret_cast<const RE::TESNPC*>(word);
					return !npc ? QuestFacts::Speaker::kUnknown : npc->GetFormID() == PLAYER_BASE ? QuestFacts::Speaker::kPlayer : QuestFacts::Speaker::kUnique;
				}
			case RE::BGSRefAlias::FILL_TYPE::kConditions:
			case RE::BGSRefAlias::FILL_TYPE::kFromEvent:
			case RE::BGSRefAlias::FILL_TYPE::kCreated:
			case RE::BGSRefAlias::FILL_TYPE::kNearAlias:
				return QuestFacts::Speaker::kGeneric;
			case RE::BGSRefAlias::FILL_TYPE::kFromAlias:
				// ALFA and ALRT: the reference tagged so (the second word, a BGSLocationRefType once InitItem looked it up) in a
				// location alias's place: someone placed there, never the player. Without a tag, not followed.
				return second ? QuestFacts::Speaker::kGeneric : QuestFacts::Speaker::kUnknown;
			case RE::BGSRefAlias::FILL_TYPE::kFromExternal:
				// ALEQ and ALEA: another quest's alias (the quest, then the alias's ID)
				return word && a_hops < 4 ? SpeakerOf(reinterpret_cast<RE::TESQuest*>(word), static_cast<std::uint32_t>(second), a_hops + 1) : QuestFacts::Speaker::kUnknown;
			default:
				return QuestFacts::Speaker::kUnknown;
			}
		}

		// In place of a scene's, topic's or line's ID: there is one, but which can't be told. The facts lack it, so what is judged by
		// it is unknown.
		constexpr Form NOT_TOLD = 0xFFFFFFFF;

		void AddForm(Form a_form, std::vector<Form>& a_into)
		{
			if (std::ranges::find(a_into, a_form) == a_into.end()) {
				a_into.push_back(a_form);
			}
		}

		void AddTopic(const RE::TESTopic* a_topic, std::vector<Form>& a_into, QuestChildren::Held& a_held)
		{
			if (a_topic) {
				AddForm(a_held.Has(a_topic) ? a_topic->GetFormID() : NOT_TOLD, a_into);
			}
		}

		// The scene a start-scene action starts, in its own quest or in a_of. The action's Init (+417D30 ID 2196845) looks it up as
		// its quest is loaded and leaves nothing if it isn't in memory then, and nothing puts the link right when it is freed
		// after: only an address that is in its quest's list now is read.
		Form StartedScene(const RE::BGSScene* a_scene, RE::TESQuest* a_of, const RE::TESQuest* a_quest, const QuestChildren::Held& a_held)
		{
			if (a_held.Has(a_scene)) {
				return a_scene->GetFormID();
			}
			if (a_scene && a_of && a_of != a_quest) {
				const QuestChildren::Held other{ a_of };
				if (other.Has(a_scene)) {
					return a_scene->GetFormID();
				}
			}
			return NOT_TOLD;
		}

		// One scene action as the facts hold it. With its quest held.
		std::optional<QuestFacts::SceneAction> ActionOf(RE::BGSSceneAction* a_action, const RE::TESQuest* a_quest, QuestChildren::Held& a_held)
		{
			using Type = RE::SCENE_ACTION_TYPE;
			const auto type = a_action->GetActionType();
			if (static_cast<std::uint32_t>(type) > static_cast<std::uint32_t>(Type::kRadio)) {
				return std::nullopt;
			}
			QuestFacts::SceneAction a;
			a.kind = static_cast<QuestFacts::ActionKind>(type);
			a.alias = a_action->actorID < 0x7FFFFFFF ? static_cast<int>(a_action->actorID) : -1;
			switch (type) {
			case Type::kDialogue:
				AddTopic(static_cast<RE::BGSSceneActionDialogue*>(a_action)->topic, a.lines, a_held);
				break;
			case Type::kPlayerDialogue:
				{
					const auto* p = static_cast<RE::BGSSceneActionPlayerDialogue*>(a_action);
					for (std::size_t k = 0; k < 4; ++k) {
						AddTopic(p->responseTopics[k], a.choices, a_held);
						AddTopic(p->pNPCResponseTopics[k], a.lines, a_held);
					}
					break;
				}
			case Type::kNPCResponse:
				{
					const auto* r = static_cast<RE::BGSSceneActionNPCResponseDialogue*>(a_action);
					for (std::size_t k = 0; k < 4; ++k) {
						AddTopic(r->responseTopics[k], a.lines, a_held);
					}
					break;
				}
			case Type::kStartScene:
				{
					a.alias = -1;
					const auto* s = static_cast<RE::BGSSceneActionStartScene*>(a_action);
					for (const auto* data : s->scenesA) {
						if (data) {
							AddForm(StartedScene(data->pScene, data->parentQuest, a_quest, a_held), a.scenes);
						}
					}
					if (s->scene) {
						AddForm(StartedScene(s->scene, nullptr, a_quest, a_held), a.scenes);
					}
					break;
				}
			case Type::kTimer:
				a.alias = -1;  // the stage it sets: NoteStages
				break;
			default:
				break;
			}
			return a;
		}

		// The IDs of the forms as they are now. Not the forms: the game may add one between two slices, or free it (ChildWalk.h).
		template <class T>
		std::vector<Form> IdsOf(const RE::BSTArray<T*>& a_forms)
		{
			std::vector<Form> ids;
			ids.reserve(a_forms.size());
			for (const auto* form : a_forms) {
				if (form) {
					ids.push_back(form->GetFormID());
				}
			}
			return ids;
		}

		std::array<std::size_t, 4>& CountsOf(Gathered& a_g, Form a_form)
		{
			const auto* file = FileOfId(a_form);
			return a_g.dialogueCounts[file ? std::string{ file->GetFilename() } : std::string{ "?" }];
		}

		// The quests whose scenes and lines are in memory now.
		std::set<Form> WithChildren()
		{
			std::set<Form> quests;
			if (const auto handler = RE::TESDataHandler::GetSingleton()) {
				for (const auto quest : handler->GetFormArray<RE::TESQuest>()) {
					if (quest && QuestChildren::Held{ quest }.State() == ChildWalk::State::kHere) {
						quests.insert(quest->GetFormID());
					}
				}
			}
			return quests;
		}

		// A quest's scenes, topics and lines, into a_g's facts, for ChildWalk::Walk. What the game may free is read while it is
		// held and copied, the rest (a scene's fragment script, who speaks) after it is let go, by ID or from the quest itself,
		// which stays: this never asks for another lock of the game's with the location's in hand but the form map's.
		class Dialogue
		{
		public:
			using Names = FragmentNamesOf;

			Dialogue(Gathered& a_g, Names a_scenes, Names a_lines) :
				g(a_g), sceneNames(std::move(a_scenes)), infoNames(std::move(a_lines))
			{}

			ChildWalk::State List(Form a_quest, std::vector<Form>& a_children)
			{
				const auto          quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
				QuestChildren::Held held{ quest };
				if (held.State() != ChildWalk::State::kHere) {
					return held.State();
				}
				a_children = IdsOf(quest->scenes);
				for (const auto* topic : held.Topics()) {
					a_children.push_back(topic->GetFormID());
				}
				return ChildWalk::State::kHere;
			}

			ChildWalk::State Read(Form a_quest, std::span<const Form> a_children, std::size_t& a_gone)
			{
				const auto                quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
				std::vector<QuestFacts::Scene> scenes;
				std::vector<TopicRead>         topics;
				{
					QuestChildren::Held held{ quest };
					if (held.State() != ChildWalk::State::kHere) {
						return held.State();
					}
					for (const Form id : a_children) {
						const auto form = RE::TESForm::GetFormByID(id);
						if (const auto scene = form ? form->As<RE::BGSScene>() : nullptr; held.Has(scene) && scene->IsInitialized()) {
							scenes.push_back(SceneOf(*scene, quest, held));
							NoteFile(*scene);
						} else if (const auto topic = form ? form->As<RE::TESTopic>() : nullptr; held.Has(topic) && topic->IsInitialized()) {
							topics.push_back(TopicOf(*topic, a_quest, held));
							for (std::uint32_t k = 0; topic->topicInfos && k < topic->numTopicInfos; ++k) {
								if (const auto* info = topic->topicInfos[k]) {
									NoteFile(*info);
								}
							}
						} else {
							++a_gone;
						}
					}
				}
				std::set<std::string, QuestFacts::CaseLess> split;  // stays empty: a scene and a line have one script
				for (auto& s : scenes) {
					if (const auto it = sceneNames.find(s.form); it != sceneNames.end()) {
						s.script = it->second.first;
						s.functions = it->second.second;
						FragmentProperties(s.form, s.script, s.properties, split);
					}
					for (const auto& action : s.actions) {
						if (action.alias >= 0 && !s.speakers.contains(action.alias)) {
							s.speakers[action.alias] = SpeakerOf(quest, static_cast<std::uint32_t>(action.alias));
						}
					}
					if (!g.world.scenes.contains(s.form)) {  // else read again, after the quest was busy
						++CountsOf(g, s.form)[0];
						NoteScript(a_quest, s.script);
					}
					g.world.scenes[s.form] = std::move(s);
				}
				for (auto& t : topics) {
					const bool first = !g.world.topics.contains(t.topic.form);
					if (first) {
						auto& counts = CountsOf(g, t.topic.form);
						++counts[1];
						counts[2] += t.lines.size();
						counts[3] += t.empty;
					}
					for (auto& i : t.lines) {
						if (const auto it = infoNames.find(i.form); it != infoNames.end()) {
							i.script = it->second.first;
							i.functions = it->second.second;
							FragmentProperties(i.form, i.script, i.properties, split);
						}
						if (first) {
							NoteScript(a_quest, i.script);
						}
						g.world.infos[i.form] = std::move(i);
					}
					g.world.topics[t.topic.form] = std::move(t.topic);
				}
				return ChildWalk::State::kHere;
			}

		private:
			struct TopicRead
			{
				QuestFacts::Topic             topic;
				std::vector<QuestFacts::Info> lines;
				std::size_t                   empty = 0;
			};

			// Whose record of it the game took: the last of its files (+3123D0 ID 2193103), as each file that has
			// one loads it over the one before (+6736B0 ID 2207831). A file is passed over only where a plugin's ONAM list names
			// another file for the form (+2FA560 ID 2192572). With the quest held.
			void NoteFile(const RE::TESForm& a_form)
			{
				const auto* file = a_form.GetFile(-1);
				if (!file) {
					g.recordOf.erase(a_form.GetFormID());
					return;
				}
				g.recordOf[a_form.GetFormID()] = file;
				if (!g.fileNames.contains(file)) {
					g.fileNames.emplace(file, std::string{ file->filename });
				}
			}

			// With the quest held. The stages it sets: NoteStages.
			static QuestFacts::Scene SceneOf(RE::BGSScene& a_scene, RE::TESQuest* a_quest, QuestChildren::Held& a_held)
			{
				QuestFacts::Scene s;
				s.form = a_scene.GetFormID();
				const char* editorId = a_scene.GetFormEditorID();
				s.editorId = editorId ? editorId : "";
				s.quest = a_quest->GetFormID();
				s.detailed = true;
				s.beginsOnStart = (a_scene.flags & 1) != 0;  // FNAM's first bit (BGSScene::FLAG::kBeginOnQuestStart)
				for (const auto action : a_scene.actions) {
					if (action) {
						if (auto a = ActionOf(action, a_quest, a_held)) {
							s.actions.push_back(std::move(*a));
						}
					}
				}
				return s;
			}

			// With the quest held.
			static TopicRead TopicOf(RE::TESTopic& a_topic, Form a_quest, QuestChildren::Held& a_held)
			{
				TopicRead read;
				auto&     t = read.topic;
				t.form = a_topic.GetFormID();
				t.quest = a_quest;
				t.type = a_topic.data.type;
				t.subtype = a_topic.data.subtype;
				for (std::uint32_t k = 0; a_topic.topicInfos && k < a_topic.numTopicInfos; ++k) {
					auto* info = a_topic.topicInfos[k];
					if (!info) {
						++read.empty;
						continue;
					}
					QuestFacts::Info i;
					i.form = info->GetFormID();
					i.topic = t.form;
					i.quest = a_quest;
					if (const auto* shared = info->dataInfo; shared && shared != info) {
						i.shared = a_held.Has(shared) ? shared->GetFormID() : NOT_TOLD;
					}
					t.infos.push_back(i.form);
					read.lines.push_back(std::move(i));
				}
				return read;
			}

			void NoteScript(Form a_quest, const std::string& a_script)
			{
				if (!a_script.empty()) {
					g.sources[a_quest].dialogueScripts.push_back(a_script);
				}
			}

			Gathered& g;
			Names     sceneNames;
			Names     infoNames;
		};

		// On the main thread: the scenes, topics and lines in memory into a_g's facts, with their fragments from the VM's tables. The
		// stages they set come after, from the files (NoteStages). False: a fragment table kept growing and was not all copied (the
		// scenes are then left unread, as before: a stage that starts one is unknown).
		// In slices, as Gather: a_read is what it returned. A quest whose scenes and lines aren't in memory, or weren't all read, is
		// in the facts' scenesAway.
		Slices::Work GatherDialogue(Gathered& a_g, bool& a_read)
		{
			a_read = false;
			const auto handler = RE::TESDataHandler::GetSingleton();
			const auto game = RE::GameVM::GetSingleton();
			if (!handler || !game) {
				co_return;
			}
			auto& system = game->fragmentSystem;
			bool  cut = false;
			// A scene's fragments are in the tables from its load on. One loaded after the copy would look as if it had none, so only
			// the quests whose scenes were there both before the copy and after it are read: the two looks and the copy in one frame,
			// or a quest could go and come back between them. The names are made of the copy after.
			auto here = WithChildren();
			auto sceneRows = CopyRows(
                system.kSceneFragmentSpinLock, [&](auto&& a_row) {
                    for (const auto& [form, fragments] : system.sceneFragments) {
                        if (const auto* s = fragments.get()) {
                            a_row(form, s->beginFragment);
                            a_row(form, s->endFragment);
                            for (const auto& action : s->actionFragments) {
                                a_row(form, action.second);
                            }
                            for (const auto& phase : s->phaseFragments) {
                                if (const auto* p = phase.second.get()) {
                                    a_row(form, p->beginFragment);
                                    a_row(form, p->endFragment);
                                }
                            }
                        }
                    }
                },
                a_g.tableLocked, cut);
			auto infoRows = CopyRows(
                system.kTopicInfoFragmentSpinLock, [&](auto&& a_row) {
                    for (const auto& [form, fragments] : system.topicInfoFragments) {
                        if (const auto* f = fragments.get()) {
                            a_row(form, f->beginFragment);
                            a_row(form, f->endFragment);
                        }
                    }
                },
                a_g.tableLocked, cut);
			if (cut) {
				co_return;
			}
			const auto still = WithChildren();
			std::erase_if(here, [&](Form a_quest) { return !still.contains(a_quest); });
			auto& away = a_g.world.scenesAway;
			for (const Form quest : IdsOf(handler->GetFormArray<RE::TESQuest>())) {
				if (!here.contains(quest)) {
					away.insert(quest);
				}
			}
			co_yield Slices::Next{};
			FragmentNamesOf sceneNames, infoNames;
			for (auto names = FragmentNames(std::move(sceneRows), sceneNames); names.Step();) {
				co_yield Slices::Next{};
			}
			for (auto names = FragmentNames(std::move(infoRows), infoNames); names.Step();) {
				co_yield Slices::Next{};
			}
			Dialogue          dialogue{ a_g, std::move(sceneNames), std::move(infoNames) };
			ChildWalk::Result result;
			for (auto walk = ChildWalk::Walk(dialogue, std::vector<Form>{ here.begin(), here.end() }, SLICE, result); walk.Step();) {
				co_yield Slices::Next{ walk.Resting() };
			}
			away.insert(result.away.begin(), result.away.end());
			REX::INFO("QuestClassifier: the scenes and lines of {} quests read; those of {} aren't in memory now ({} stayed busy, {} scenes and topics went away while they were read)",
				here.size() - result.away.size(), away.size(), result.busy, result.gone);
			a_read = true;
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

		// Every loaded plugin's name by its load index, a light one's by 0xFE000 and up.
		std::map<Form, std::string> PluginsByIndex()
		{
			std::map<Form, std::string> files;
			if (const auto handler = RE::TESDataHandler::GetSingleton()) {
				for (const auto* file : handler->compiledFileCollection.files) {
					if (file) {
						files.emplace(file->GetCompileIndex(), std::string{ file->filename });
					}
				}
				for (const auto* file : handler->compiledFileCollection.smallFiles) {
					if (file) {
						files.emplace(0xFE000u | file->GetSmallFileCompileIndex(), std::string{ file->filename });
					}
				}
			}
			return files;
		}

		// On the main thread: every quest's facts, the factions, and which quests are to be judged.
		// In slices, and only IDs are kept from one to the next. Quests and factions come from the files and stay, their scenes,
		// topics and lines come and go as the game is played (QuestChildren.h). The VM's own state is another after a load, so it
		// is begun again then (MakePlan).
		Slices::Work Gather(Gathered& a_into)
		{
			const auto g = &a_into;
			const auto handler = RE::TESDataHandler::GetSingleton();
			const auto vm = VM();
			if (!handler || !vm) {
				co_return;
			}
			for (std::size_t k = 0; k < MASTERS.size(); ++k) {
				if (const auto* file = handler->LookupLoadedModByName(MASTERS[k])) {
					g->masterOf[file->compileIndex] = static_cast<std::uint8_t>(k);
				}
			}
			g->dev = Config::Get().devChannel;
			g->byIndex = PluginsByIndex();
			auto fragments = StageFragments(g->tableLocked, g->tableCut);
			co_yield Slices::Next{};
			for (auto dialogue = GatherDialogue(*g, g->dialogue); dialogue.Step();) {
				co_yield Slices::Next{ dialogue.Resting() };
			}
			co_yield Slices::Next{};
			std::size_t since = 0;
			if (!g->dialogue) {
				g->world.scenes.clear();
				g->world.topics.clear();
				g->world.infos.clear();
				g->world.scenesAway.clear();
				g->sources.clear();
			}
			g->world.scenesRead = g->dialogue;
			g->world.dialogueRead = g->dialogue;
			g->world.scenesComeLate = true;
			std::map<std::string, std::set<Form>, QuestFacts::CaseLess> attached;  // script -> the quests it is bound to
			for (const Form form : IdsOf(handler->GetFormArray<RE::TESQuest>())) {
				if (++since % SLICE == 0) {
					co_yield Slices::Next{};
				}
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(form);
				if (!quest) {
					continue;
				}
				auto&       facts = g->world.quests[form];
				const char* editorId = quest->formEditorID.c_str();
				facts.form = form;
				facts.editorId = editorId ? editorId : "";
				facts.type = quest->data.questType;
				facts.flags = QuestFilter::RecordFlags(quest->data.flags);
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
				info.untyped = { quest->data.questType, facts.flags, quest->objectives.size() };
				info.fromEvent = quest->eventID != 0xFFFFFFFF;
				for (const auto stage : quest->stages) {
					if (stage) {
						for (const void* item : QuestStageLayout::Of(stage)->items) {
							info.untyped.journal = info.untyped.journal || (item && static_cast<const QuestStageLayout::Item*>(item)->hasText);
						}
					}
				}
				std::ranges::sort(info.stages);
				info.stages.erase(std::ranges::unique(info.stages).begin(), info.stages.end());
				auto& sources = g->sources[form];
				sources.bound = BoundTo(*vm, quest, facts);
				g->bound += !sources.bound.empty();
				if (g->tableCut) {
					// named as a script that could not be read: a stage of the quest, or a verdict that reaches it, is unknown
					constexpr std::string_view cut = "(the game's stage fragments, not all copied)";
					facts.scripts.emplace_back(cut);
					g->world.unread.emplace(cut);
				}
				for (const auto& s : sources.bound) {
					attached[s].insert(form);  // its own scripts only, as questscan's NoteScripts: a fragment script names no quest
				}
				if (const auto it = fragments.find(form); it != fragments.end()) {
					sources.fragments = std::move(it->second);
					++g->withFragments;
				}
				// a fragment script that could not be read makes a verdict that reaches the quest unknown, as one of its own does
				QuestReading::Note(sources, facts);
				bool read = false;
				for (const auto& s : sources.fragmentScripts) {
					read = FragmentProperties(form, s, facts.properties, facts.split) || read;
				}
				g->fragmentProperties += read;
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
		}

		std::unique_ptr<std::istream> OpenPlugin(const std::string& a_name)
		{
			auto file = std::make_unique<std::ifstream>(Platform::GamePath("Data/" + a_name), std::ios::binary);
			return *file ? std::move(file) : nullptr;
		}

		// On a worker: which quests have the player answer in a scene. From the scenes the game holds, and, for a quest
		// of another plugin that only this makes a story, from the plugin's file: its scenes may come with its start
		// (common/PluginTalks.h), and what is shared must not hang on the player's other mods.
		void NoteTalks(Gathered& a_g)
		{
			for (const auto& [form, scene] : a_g.world.scenes) {
				if (const auto it = a_g.quests.find(scene.quest); it != a_g.quests.end() && std::ranges::any_of(scene.actions, [](const QuestFacts::SceneAction& a) { return a.kind == QuestFacts::ActionKind::kPlayerDialogue; })) {
					it->second.untyped.talks = true;
				}
			}
			std::vector<ModStories::Asked> asked;
			for (auto& [form, info] : a_g.quests) {
				if (info.master < 0) {
					asked.push_back({ info.plugin, info.local, &info.untyped });
				}
			}
			ModStories::NoteTalks(
				asked, OpenPlugin,
				[](const ModStories::Asked& a) { REX::INFO("QuestClassifier: {} {:06X}: the player answers in its scenes, which the game hasn't loaded yet", a.plugin, a.local); },
				[](const std::string& a_plugin) {
					REX::WARN("QuestClassifier: {} couldn't be read for its conversations: a quest of it with no journal, whose scenes aren't loaded yet, isn't taken for a story", a_plugin);
				});
		}

		// On a worker, after NoteTalks: the stages the scenes and lines read set, from the files the game took them from
		// (PluginStages.h).
		void NoteStages(Gathered& a_g)
		{
			if (!a_g.dialogue) {
				return;
			}
			const auto                               start = Clock::now();
			std::map<std::string, std::vector<Form>> records;
			for (const auto& [form, file] : a_g.recordOf) {
				records[a_g.fileNames.at(file)].push_back(form);
			}
			const auto result = PluginStages::Note(
				a_g.world, records,
				[&](Form a_form) -> std::optional<PluginDoors::Key> {
					const bool light = (a_form >> 24) == 0xFE;
					const auto it = a_g.byIndex.find(light ? a_form >> 12 : a_form >> 24);
					if (it == a_g.byIndex.end()) {
						return std::nullopt;
					}
					return PluginDoors::Key{ PluginDoors::Detail::Lower(it->second), light ? a_form & 0xFFF : a_form & 0xFFFFFF };
				},
				OpenPlugin, [](const std::string& a_plugin) { REX::WARN("QuestClassifier: {} couldn't be read to its end for the stages its scenes and lines set", a_plugin); });
			REX::INFO("QuestClassifier: the stages of {} scenes and lines read from {} plugins' files, {} can't be told, in {} ms", result.told, records.size(), result.untold,
				std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
		}

		// On a worker: of the quests whose scenes aren't in memory, those of these plugins that have none that begins as the quest
		// starts, by the plugin's file, are no longer unsure (World::scenesAway). One that another loaded plugin adds scenes or
		// lines to stays so.
		void NoteStarts(Gathered& a_g, const std::set<std::string>& a_plugins)
		{
			std::map<std::string, std::vector<std::pair<std::uint32_t, Form>>> asked;
			for (const Form form : a_g.world.scenesAway) {
				if (const auto it = a_g.quests.find(form); it != a_g.quests.end() && it->second.master < 0 && a_plugins.contains(it->second.plugin)) {
					asked[it->second.plugin].emplace_back(it->second.local, form);
				}
			}
			std::map<Form, PluginDoors::Key> keys;
			for (const auto& [plugin, quests] : asked) {
				for (const auto& [local, form] : quests) {
					keys.emplace(form, PluginDoors::Key{ PluginDoors::Detail::Lower(plugin), local });
				}
			}
			std::vector<std::string> others;
			for (const auto& [index, name] : a_g.byIndex) {
				if (!StageAuthority::IsOfficialFile(name)) {
					others.push_back(name);
				}
			}
			const auto added = PluginTalks::AddedTo(keys, others, OpenPlugin);
			if (!added.empty()) {
				REX::INFO("QuestClassifier: {} quests whose scenes aren't loaded have more from another plugin: what a start of theirs does stays unsure", added.size());
			}
			for (const auto& [plugin, quests] : asked) {
				if (stopping) {
					return;
				}
				const auto file = OpenPlugin(plugin);
				const auto found = file ? PluginTalks::Read(*file) : PluginTalks::Found{};
				if (!found.whole) {
					continue;  // each stays unsure
				}
				for (const auto& [local, form] : quests) {
					if (!found.starts.contains(local) && !added.contains(form)) {
						a_g.world.scenesAway.erase(form);
					}
				}
			}
		}

		// On a worker, before the scripts are read: what the door properties of these plugins' quests hold, from the files.
		void NoteDoors(Gathered& a_g, const std::set<std::string>& a_plugins)
		{
			const auto  start = Clock::now();
			std::size_t doors = 0, told = 0;
			for (const auto& plugin : a_plugins) {
				if (stopping) {
					return;
				}
				for (auto& door : PluginDoors::Find(plugin, OpenPlugin)) {
					++doors;
					told += door.told;
					a_g.world.doors[door.script + "." + door.property].push_back({ door.told, door.teleports, std::move(door.scripts) });
				}
			}
			REX::INFO("QuestClassifier: {} properties in {} plugins' files hold a door or something else to activate, {} of them told, in {} ms", doors, a_plugins.size(), told,
				std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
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

		// A master's stage's verdict as the hand rows are compared with it
		QuestClassifierReport::Judged JudgedOf(const Gathered& a_g, Form a_form, int a_stage, const QuestClassifier::Verdict& a_verdict)
		{
			QuestClassifierReport::Judged j{ MasterKey(a_g, a_form), a_stage, a_verdict.moves, a_verdict.wait };
			j.unknown = a_verdict.unknown;
			for (const auto& row : a_verdict.hostile) {
				j.hostile.emplace(MasterKey(a_g, row.faction), static_cast<int>(row.call));
				if (row.sure) {
					j.sure.emplace(MasterKey(a_g, row.faction), static_cast<int>(row.call));
				}
			}
			return j;
		}

		void Work(std::unique_ptr<Gathered> a_g)
		{
			auto&      g = *a_g;
			const auto start = Clock::now();
			const auto deadline = start + TIME_BUDGET;
			QuestReading::Reader reader{ g.world, g.sources, { MAX_SCRIPTS, MAX_HELD } };
			NoteTalks(g);
			NoteStages(g);
			for (auto& [form, info] : g.quests) {
				info.story = !info.shared && QuestFilter::IsUntypedStory(info.untyped);
			}
			std::vector<Form>     mods, masters;
			std::set<std::string> plugins, doorsOf;
			for (const auto& [form, info] : g.quests) {
				if ((!info.shared && !(info.story && info.master < 0)) || info.stages.empty()) {
					continue;  // another plugin's story filed under no type is judged as if it were shared
				}
				if (info.master < 0) {
					mods.push_back(form);
					plugins.insert(info.plugin);
				} else if (g.dev) {
					masters.push_back(form);
					doorsOf.insert(info.plugin);
				}
			}
			doorsOf.insert(plugins.begin(), plugins.end());
			NoteDoors(g, doorsOf);
			NoteStarts(g, doorsOf);
			for (const auto form : mods) {
				reader.Quest(form);
			}
			for (const auto form : masters) {
				reader.Quest(form);
			}
			std::size_t refused = 0;
			reader.Run(ReadScript, [] { return stopping.load(std::memory_order_relaxed); }, [&] { return Clock::now() > deadline; }, [&](std::string_view a_name, std::string_view a_why) {
				if (++refused <= MAX_WARNINGS) {
					REX::WARN("QuestClassifier: {}.pex: {}", a_name, a_why);
				}
			});
			reader.Finish();
			const auto readIn = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
			REX::INFO("QuestClassifier: shadow mode, nothing applied: {} shared quests of {} other plugins to judge{}; {} scripts read ({} MB of facts), {} named with no file, {} not read{}{}, in {} ms",
				mods.size(), plugins.size(), g.dev ? std::format(", and {} of the masters' to compare", masters.size()) : std::string{}, reader.read, reader.held >> 20,
				reader.missing, reader.failed, reader.failed > MAX_WARNINGS ? std::format(" (the first {} named above)", MAX_WARNINGS) : std::string{},
				reader.skipped ? std::format(", {} past a limit{}", reader.skipped, reader.late ? " (the time)" : "") : std::string{}, readIn);

			bool       late = reader.late;
			const auto stopNow = [&] { return stopping.load(std::memory_order_relaxed) || Clock::now() > deadline; };

			// Before the scenes were read, a stage that starts one was unknown: judged once more as then, to count the stages
			// the scenes and dialogue make known (and the masters' comparison with the hand rows as it stood)
			std::set<std::pair<Form, int>> before;  // unknown with no scenes read
			QuestClassifierReport::Against againstBefore;
			if (g.dialogue && !late) {
				g.world.scenesRead = false;
				g.world.dialogueRead = false;
				QuestClassifier::Classifier old{ g.world };
				for (const auto* list : { &mods, &masters }) {
					for (const auto form : *list) {
						for (const auto stage : g.quests.at(form).stages) {
							if (stopNow()) {
								late = true;
								break;
							}
							const auto v = old.Judge(form, stage);
							if (v.unknown) {
								before.emplace(form, stage);
							}
							if (list == &masters) {
								QuestClassifierReport::Add(againstBefore, JudgedOf(g, form, stage, v));
							}
						}
					}
				}
				g.world.scenesRead = true;
				g.world.dialogueRead = true;
			}

			struct Tally
			{
				std::size_t judged = 0, unknown = 0, found = 0;
				std::size_t knownNow = 0, unknownNow = 0;  // unknown with no scenes read and known now; the other way
				std::size_t talk = 0, watched = 0, talkUnknown = 0;  // stages reached by dialogue: talk-advance, watched-advance, unknown
			};
			std::size_t lines = 0;
			const auto  judge = [&](QuestClassifier::Classifier& a_classifier, Form a_form, bool a_log, Tally& a_tally, const SceneClassifier::Reader* a_talk,
                                   const std::map<Form, std::vector<const SceneClassifier::SceneVerdict*>>& a_scenes, QuestClassifierReport::Against* a_against,
                                   QuestClassifierReport::TalkAgainst* a_talkAgainst) {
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
					facts.fragments.size(), g.sources.at(a_form).bound.size()));
				for (const auto stage : info.stages) {
					if (stopNow()) {
						late = true;
						break;
					}
					const auto v = a_classifier.Judge(a_form, stage);  // unknown when a script of the quest could not be read
					++a_tally.judged;
					a_tally.unknown += v.unknown;
					a_tally.found += v.moves || v.hostileChain || v.wait;
					if (g.dialogue) {
						const bool was = before.contains({ a_form, stage });
						a_tally.knownNow += was && !v.unknown;
						a_tally.unknownNow += !was && v.unknown;
					}
					auto line = std::format("QuestClassifier: {} stage {}: {}", QuestName(info), stage, QuestClassifierReport::Words(v));
					if (const auto talk = a_talk ? a_talk->Stage(a_form, stage) : std::nullopt) {
						line += "; dialogue: " + SceneClassifier::Words(*talk);
						const bool advance = talk->kind == SceneClassifier::Kind::kTalkAdvance;
						++(advance ? a_tally.talk : talk->kind == SceneClassifier::Kind::kUnknown ? a_tally.talkUnknown : a_tally.watched);
						if (a_talkAgainst) {
							QuestClassifierReport::AddTalk(*a_talkAgainst, MasterKey(g, a_form), stage, advance);
						}
					}
					put(std::move(line));
					if (a_against) {
						QuestClassifierReport::Add(*a_against, JudgedOf(g, a_form, stage, v));
					}
				}
				if (const auto it = a_scenes.find(a_form); it != a_scenes.end()) {
					for (const auto* scene : it->second) {
						const auto& edid = g.world.scenes.at(scene->scene).editorId;
						put(std::format("QuestClassifier: {} scene {:08X}{}: {}", QuestName(info), scene->scene, edid.empty() ? std::string{} : " " + edid, SceneClassifier::Words(*scene)));
					}
				}
				if (g.dev) {
					std::scoped_lock lock{ resultsLock };
					blocks[a_form] = std::move(block);
				}
			};
			// each quest's scenes, for its block
			const auto byQuest = [](const SceneClassifier::Reader* a_talk) {
				std::map<Form, std::vector<const SceneClassifier::SceneVerdict*>> scenes;
				if (a_talk) {
					for (const auto& [form, v] : a_talk->Scenes()) {
						scenes[v.quest].push_back(&v);
					}
				}
				return scenes;
			};
			// the scenes and dialogue in one line
			const auto talkLine = [&](std::string_view a_whose, const SceneClassifier::Reader& a_talk, const Tally& a_tally) {
				std::map<SceneClassifier::Kind, std::size_t> kinds;
				for (const auto& [form, v] : a_talk.Scenes()) {
					++kinds[v.kind];
				}
				std::string list;
				for (const auto kind : { SceneClassifier::Kind::kTalkAdvance, SceneClassifier::Kind::kPlayerTalk, SceneClassifier::Kind::kWatchedAdvance, SceneClassifier::Kind::kAmbient,
						 SceneClassifier::Kind::kUnknown }) {
					list += std::format("{}{} {}", list.empty() ? "" : ", ", SceneClassifier::KindName(kind), kinds[kind]);
				}
				REX::INFO("QuestClassifier: the scenes and dialogue of {}: {} scenes judged ({}), {} lines ({} unknown, {} said in a scene){}; {} stages reached by dialogue "
						  "(talk-advance {}, watched-advance {}, unknown {}); {} stages known now that were unknown with no scenes read, {} unknown now that were known",
					a_whose, a_talk.Scenes().size(), list, a_talk.lines, a_talk.unknownLines, a_talk.linesInScenes, a_talk.stopped ? " (stopped early)" : "", a_tally.talk + a_tally.watched + a_tally.talkUnknown,
					a_tally.talk, a_tally.watched, a_tally.talkUnknown, a_tally.knownNow, a_tally.unknownNow);
			};
			Tally modsTally;
			{
				const std::set<Form>                   ours(mods.begin(), mods.end());
				QuestClassifier::Classifier            classifier{ g.world };
				std::optional<SceneClassifier::Reader> talk;
				if (g.dialogue && !late) {
					talk.emplace(g.world, classifier, &ours, stopNow);
				}
				const auto scenes = byQuest(talk ? &*talk : nullptr);
				for (const auto form : mods) {
					judge(classifier, form, true, modsTally, talk ? &*talk : nullptr, scenes, nullptr, nullptr);
				}
				if (talk) {
					talkLine("other plugins", *talk, modsTally);
				}
			}
			// The other plugins' quests the session doesn't share, for their type: a player who must do one alone is told why here.
			{
				std::map<Form, std::set<int>> said;  // the stages of each that a scene or a line sets
				for (const auto& [form, scene] : g.world.scenes) {
					said[scene.quest].insert(scene.stages.begin(), scene.stages.end());
				}
				for (const auto& [form, line] : g.world.infos) {
					said[line.quest].insert(line.stages.begin(), line.stages.end());
				}
				std::size_t count = 0;
				std::size_t stories = 0;
				for (const auto& [form, info] : g.quests) {
					if (info.master >= 0 || info.shared || info.stages.empty()) {
						continue;
					}
					if (info.story) {
						++stories;
						REX::INFO("QuestClassifier: would be shared: {} (type 0, {} stages, {} objectives{}{}, {} stages set by a scene or a line)", QuestName(info), info.stages.size(),
							info.untyped.objectives, info.untyped.journal ? ", a journal" : "", info.untyped.talks ? ", the player answers in its scenes" : "", said[form].size());
						continue;
					}
					if (++count > MAX_UNSHARED_LINES) {
						continue;
					}
					REX::INFO("QuestClassifier: not shared by its type: {} (type {}, {} stages, {} of them set by a scene or a line, {} with a fragment)", QuestName(info), info.type,
						info.stages.size(), said[form].size(), g.world.quests.at(form).fragments.size());
				}
				REX::INFO("QuestClassifier: of the other plugins' quests with stages that aren't shared by their type, {} would be shared as a story and {} would not", stories, count);
				for (const auto& [plugin, n] : g.dialogueCounts) {
					REX::INFO("QuestClassifier: conversations read of {}: {} scenes, {} topics, {} lines, {} empty line slots", plugin, n[0], n[1], n[2], n[3]);
				}
			}
			if (lines > MAX_STAGE_LINES) {
				REX::INFO("QuestClassifier: {} more lines not logged{}", lines - MAX_STAGE_LINES, g.dev ? " (the dev command questverdicts shows any quest's)" : "");
			}
			Tally mastersTally;
			if (!masters.empty()) {
				const std::set<Form>                   ours(masters.begin(), masters.end());
				QuestClassifierReport::Against         against;
				QuestClassifierReport::TalkAgainst     talkAgainst;
				QuestClassifier::Classifier            classifier{ g.world };
				std::optional<SceneClassifier::Reader> talk;
				if (g.dialogue && !late) {
					talk.emplace(g.world, classifier, &ours, stopNow);
				}
				const auto scenes = byQuest(talk ? &*talk : nullptr);
				for (const auto form : masters) {
					judge(classifier, form, false, mastersTally, talk ? &*talk : nullptr, scenes, &against, &talkAgainst);
				}
				if (g.dialogue) {
					REX::INFO("QuestClassifier: the masters against the hand tables with no scenes read: {}", QuestClassifierReport::Summary(againstBefore));
				}
				REX::INFO("QuestClassifier: the masters against the hand tables: {}", QuestClassifierReport::Summary(against, 20));
				if (talk) {
					talkLine("the masters", *talk, mastersTally);
					REX::INFO("QuestClassifier: the masters' dialogue against the hand tables: {}", QuestClassifierReport::TalkSummary(talkAgainst, 20));
				}
			}
			const auto seconds = std::chrono::duration<double>(Clock::now() - start).count();
			REX::INFO("QuestClassifier: {} stages of other plugins judged ({} with an effect found, {} unknown){} in {:.1f} s",
				modsTally.judged, modsTally.found, modsTally.unknown, late ? (stopping ? "; stopped as the game quit" : "; stopped at the time budget, the rest not judged") : "", seconds);
			SetProgress(std::format("done: {} stages judged in {:.1f} s{}", modsTally.judged + mastersTally.judged, seconds, late ? " (stopped early)" : ""));
		}


		// On the main thread, at the first game loaded: the facts now, judged on a worker.
		void Begin()
		{
			std::unique_ptr<Gathered> g;
			const auto                start = Clock::now();  // Gather runs on the main thread: the frame waits for it
			try {
				g = std::make_unique<Gathered>();
				for (auto work = Gather(*g); work.Step();) {}
			} catch (const std::exception& e) {
				REX::ERROR("QuestClassifier: reading the quests: {}", e.what());
				SetProgress("failed reading the quests");
				std::scoped_lock lock{ workerLock };
				finished = true;  // Run may try again
				return;
			}
			const auto took = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
			const auto locked = std::chrono::duration_cast<std::chrono::microseconds>(g->tableLocked).count();
			REX::INFO("QuestClassifier: {} of {} quests have scripts bound{}; {} have stage fragments in the game's table{}, {} with their fragment script's properties; read on the main thread in {} us, the fragment table locked for {} us of it",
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
			SetProgress("off (bQuestClassifierShadow = false: the menu's [beta] Quest classifier, or the ini; turned on, it judges at the next game loaded)");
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

	std::string Run()
	{
		if (!On()) {
			return "error: off (bQuestClassifierShadow = false)";
		}
		{
			std::scoped_lock lock{ workerLock };
			if (stopping) {
				return "error: the game is quitting";
			}
			if (begun && !finished) {
				return "already judging";
			}
			if (worker) {
				worker->join();  // finished: it has only to return
				delete worker;
				worker = nullptr;
			}
			finished = false;
			begun = true;
		}
		SetProgress("waiting for the main thread");
		MainThread::Post([] { Begin(); });
		return "judging: the log says what it finds";
	}

	namespace
	{
		// ---- for sharing them (StoryShare.cpp) ---------------------------------------------------------------------------

		// The one worker that makes a plan or the fingerprints of one, beside the shadow mode's own.
		std::thread*      shareWorker = nullptr;
		std::atomic<bool> shareBusy{ false };

		bool StartShare(std::function<void()> a_work, std::function<void()> a_failed)
		{
			if (stopping || shareBusy.exchange(true)) {
				return false;
			}
			if (shareWorker) {
				shareWorker->join();  // finished: it has only to return
				delete shareWorker;
			}
			shareWorker = new std::thread([work = std::move(a_work), failed = std::move(a_failed)] {
				const bool went = ShareWork::Guarded(work, [](const char* a_what) { REX::ERROR("StoryShare: {}", a_what); });
				shareBusy = false;
				if (!went) {
					MainThread::Post(failed);  // whoever waits for it may ask again
				}
			});
			return true;
		}

		// A co-op rules file: the mod's own before ours. Read on the worker; its lines at fault go to the log.
		std::optional<CoopRules::File> RulesAt(const std::string& a_path, const std::string& a_plugin)
		{
			std::error_code error;
			const auto      path = Platform::GamePath(a_path);
			const auto      size = std::filesystem::file_size(path, error);
			if (error) {
				return std::nullopt;
			}
			std::string text;
			if (size <= CoopRules::MAX_FILE) {
				std::ifstream in{ path, std::ios::binary };
				text.resize(static_cast<std::size_t>(size));
				in.read(text.data(), static_cast<std::streamsize>(text.size()));
				text.resize(static_cast<std::size_t>(in.gcount()));
			} else {
				text.assign(CoopRules::MAX_FILE + 1, ' ');  // refused by the parser for its size, unread
			}
			auto file = CoopRules::Parse(text, "fallout4", a_plugin, StoryPlanner::SUPPORTED);
			for (const auto& mistake : file.mistakes) {
				REX::WARN("StoryShare: {} line {}: {}; the line is left out", a_path, mistake.line, mistake.text);
			}
			if (file.mistakeCount > file.mistakes.size()) {
				REX::WARN("StoryShare: {}: {} more lines left out", a_path, file.mistakeCount - file.mistakes.size());
			}
			if (file.refused) {
				REX::WARN("StoryShare: {} is not used: {}", a_path, file.why);
				return std::nullopt;
			}
			REX::INFO("StoryShare: {}: {} rules{}", a_path, file.rules.size(), file.version > CoopRules::VERSION ? " (written for a newer version of the format)" : "");
			return file;
		}

		std::vector<PluginPrint::Loaded> LoadedPlugins()
		{
			std::vector<PluginPrint::Loaded> plugins;
			const auto                       handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return plugins;
			}
			const auto add = [&](const auto& a_files) {
				for (const auto* file : a_files) {
					if (!file) {
						continue;
					}
					PluginPrint::Loaded plugin{ std::string{ file->filename }, {} };
					for (std::uint32_t k = 0; file->masterPtrs && k < file->masterCount; ++k) {
						if (file->masterPtrs[k]) {
							plugin.masters.emplace_back(file->masterPtrs[k]->filename);
						}
					}
					plugins.push_back(std::move(plugin));
				}
			};
			add(handler->compiledFileCollection.files);
			add(handler->compiledFileCollection.smallFiles);
			return plugins;
		}

		// On the main thread: a quest by its plugin and its ID there, as its files have it.
		std::optional<PluginDoors::Key> KeyOf(Form a_form)
		{
			const auto* file = FileOfId(a_form);
			if (!file) {
				return std::nullopt;
			}
			return PluginDoors::Key{ PluginDoors::Detail::Lower(std::string_view{ file->filename }), (a_form >> 24) == 0xFE ? a_form & 0xFFF : a_form & 0xFFFFFF };
		}

		// On a worker: the quests' fingerprints, from the files alone (common/PluginPrint.h). One that can't be told is missing, and
		// differs from any.
		std::map<Form, std::uint64_t> PrintsOf(const std::map<Form, PluginDoors::Key>& a_quests, const std::vector<PluginPrint::Loaded>& a_plugins)
		{
			std::set<PluginDoors::Key> keys;
			for (const auto& [form, key] : a_quests) {
				keys.insert(key);
			}
			const auto prints = PluginPrint::Read(keys, a_plugins, OpenPlugin, [](const std::string& a_plugin) {
				REX::WARN("StoryShare: {} couldn't be read to its end: the quests it has or changes can't be compared", a_plugin);
			});
			std::map<std::string, std::uint64_t> scripts;
			const auto                           scriptOf = [&](const std::string& a_name) {
				auto it = scripts.find(a_name);
				if (it == scripts.end()) {
					StoryPlanner::Hash hash;
					std::string        why;
					if (const auto bytes = ReadScript(a_name, why)) {
						hash.Bytes(bytes->data(), bytes->size());
					}
					it = scripts.emplace(a_name, hash.Value()).first;
				}
				return it->second;
			};
			std::map<Form, std::uint64_t> all;
			for (const auto& [form, key] : a_quests) {
				if (stopping) {
					break;
				}
				if (const auto it = prints.find(key); it != prints.end()) {
					all.emplace(form, PluginPrint::Value(it->second, scriptOf));
				} else {
					REX::WARN("StoryShare: {:08X} of {} has no record that can be read: it is the same in no other game", form, key.plugin);
				}
			}
			return all;
		}

		std::vector<StoryPlanner::Rules> ReadRules(const std::vector<PluginPrint::Loaded>& a_plugins)
		{
			std::vector<StoryPlanner::Rules> all;
			std::size_t                      count = 0;
			for (const auto& plugin : a_plugins) {
				const auto& of = plugin.name;
				if (!CoopRules::IsPluginName(of)) {
					continue;
				}
				const auto theirs = RulesAt(std::format("Data/CoopRules/{}.txt", plugin.name), plugin.name);
				const auto ours = RulesAt(std::format("Data/F4SE/Plugins/F4Multiplayer/CoopRules/{}.txt", plugin.name), plugin.name);
				if (theirs && ours) {
					for (const auto& rule : ours->rules) {
						const auto& word = CoopRules::InfoOf(rule.word).name;
						REX::INFO("StoryShare: {}: our rule {} (line {}) is left out: the mod has its own file", of, word, rule.line);
					}
				}
				const auto& used = theirs ? theirs : ours;
				if (!used) {
					continue;
				}
				if (count + used->rules.size() > CoopRules::MAX_SESSION_RULES) {
					REX::WARN("StoryShare: {}'s rules are left out: more than {} in all", of, CoopRules::MAX_SESSION_RULES);
					continue;
				}
				count += used->rules.size();
				all.push_back({ plugin.name, plugin.masters, theirs ? "the mod's own file" : "F4Multiplayer's file", used->rules });
			}
			return all;
		}

		std::string PluginId(const Gathered& a_g, const std::map<Form, std::string>& a_files, Form a_form)
		{
			const bool light = (a_form >> 24) == 0xFE;
			const auto it = a_files.find(light ? a_form >> 12 : a_form >> 24);
			(void)a_g;
			return std::format("{} {:06X}", it == a_files.end() ? std::string{ "?" } : it->second, light ? a_form & 0xFFF : a_form & 0xFFFFFF);
		}
	}

	namespace
	{
		// While the game loads a save its VM holds the bindings back in a queue, and binds them all in one go as the load ends
		// (GameVM::saveLoad, cleared by +10EBD60, ID 2251329, just before EndSaveLoad +10B8E30): a script read before is half
		// the story.
		bool StillBinding()
		{
			const auto game = RE::GameVM::GetSingleton();
			return !game || game->saveLoad;
		}

		// A plan being made on the main thread, a slice a frame, before the worker has it.
		struct Making
		{
			std::shared_ptr<Gathered>                    g = std::make_shared<Gathered>();
			std::shared_ptr<std::set<Form>>              today = std::make_shared<std::set<Form>>();
			std::shared_ptr<std::map<Form, std::string>> files = std::make_shared<std::map<Form, std::string>>();  // a form's plugin, by its load index
			std::function<void(StoryPlanner::Plan)>      done;
			std::function<void()>                        failed;
			Slices::Work                                 work;
			Clock::duration                              took{}, longest{};
			int                                          frames = 0;
		};
		std::unique_ptr<Making> makingPlan;

		Slices::Work ReadForPlan(Gathered& a_g, std::set<Form>& a_today)
		{
			for (auto gather = Gather(a_g); gather.Step();) {
				co_yield Slices::Next{ gather.Resting() };
			}
			std::size_t since = 0;
			for (const auto& [form, info] : a_g.quests) {
				if (++since % SLICE == 0) {
					co_yield Slices::Next{};
				}
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(form);
				if (quest && info.shared && Official::IsOfficialForm(quest)) {
					a_today.insert(form);
				}
			}
		}

		bool Launch(Making& a_making);
	}

	bool MakePlan(std::function<void(StoryPlanner::Plan)> a_done, std::function<void()> a_failed)
	{
		if (shareBusy || stopping || makingPlan || StillBinding()) {
			return false;
		}
		makingPlan = std::make_unique<Making>();
		makingPlan->done = std::move(a_done);
		makingPlan->failed = std::move(a_failed);
		makingPlan->work = ReadForPlan(*makingPlan->g, *makingPlan->today);
		return true;
	}

	void Frame()
	{
		if (!makingPlan) {
			return;
		}
		bool ready = false, lost = stopping || StillBinding();  // a load came between: what was read of the VM is another world's
		if (!lost) {
			const auto start = Clock::now();
			lost = !ShareWork::Guarded([&] { ready = makingPlan->work.Run(FRAME_SHARE); }, [](const char* a_what) { REX::ERROR("StoryShare: reading the quests: {}", a_what); });
			const auto took = Clock::now() - start;
			makingPlan->took += took;
			makingPlan->longest = (std::max)(makingPlan->longest, took);
			++makingPlan->frames;
		}
		if (!lost && !ready) {
			return;
		}
		const auto making = std::move(makingPlan);
		if (lost || !making->g->bound || !Launch(*making)) {
			making->failed();
		}
	}

	namespace
	{
	bool Launch(Making& a_making)
	{
		const auto g = a_making.g;
		const auto today = a_making.today;
		const auto files = a_making.files;
		auto plugins = LoadedPlugins();
		*files = g->byIndex;
		const auto us = [](Clock::duration a_time) { return std::chrono::duration_cast<std::chrono::microseconds>(a_time).count() / 1000.0; };
		REX::INFO("StoryShare: read {} quests on the main thread in {:.1f} ms over {} frames, {:.1f} ms in the longest; making the plan", g->quests.size(), us(a_making.took), a_making.frames,
			us(a_making.longest));
		return StartShare([g, today, files, plugins = std::move(plugins), done = std::move(a_making.done)] {
			const auto begin = Clock::now();
			const auto deadline = begin + TIME_BUDGET;
			const auto rules = ReadRules(plugins);
			NoteTalks(*g);
			NoteStages(*g);
			// A story by its own content, whatever type its author filed it under: the same test, the type aside.
			std::vector<StoryPlanner::Quest>    quests;
			std::set<Form>                      judged;
			std::set<std::string>               doorsOf;
			std::map<Form, PluginDoors::Key>    compared;
			std::map<std::string, std::optional<std::map<std::uint32_t, PluginFills::Quest>>>             fills;
			std::map<std::string, std::optional<std::map<std::uint32_t, std::vector<PluginPicks::Pick>>>> picks;
			std::vector<std::string>                                                                     order;
			for (const auto& [index, name] : *files) {
				order.push_back(name);
			}
			for (auto& [form, info] : g->quests) {
				const bool named = std::ranges::any_of(rules, [&](const StoryPlanner::Rules& r) {
					return std::ranges::any_of(r.list, [&](const CoopRules::Rule& rule) { return StoryPlanner::Detail::Names(rule.quest, r.plugin, info.plugin, info.local, info.editorId); });
				});
				if (info.master >= 0) {
					// only for what a mod's rules file lays over our rows, or to say why it does nothing
					StoryPlanner::Quest ours{ form, info.plugin, info.local, info.editorId, false, today->contains(form), {}, 0 };
					for (const auto stage : info.stages) {
						if (stage >= 0 && stage <= 0xFFFF) {
							ours.stages.push_back(static_cast<std::uint16_t>(stage));
						}
					}
					if (named && ours.today) {
						judged.insert(form);  // its scenes, for a rule that names one
					}
					quests.push_back(std::move(ours));
					continue;
				}
				const bool taken = QuestFilter::InPlan(info.untyped);
				StoryPlanner::Quest quest{ form, info.plugin, info.local, info.editorId, taken, today->contains(form), {}, 0 };
				quest.eachGames = QuestFilter::RunsByRuns(info.untyped.flags, false, info.fromEvent);
				if (!taken) {
					quest.why = QuestFilter::WhyNoStory(info.untyped);
				}
				for (const auto stage : info.stages) {
					if (stage >= 0 && stage <= 0xFFFF) {
						quest.stages.push_back(static_cast<std::uint16_t>(stage));
					}
				}
				if (quest.today && named) {
					judged.insert(form);  // its scenes, for a rule that names one
				}
				if (!quest.today && (quest.story || named)) {
					judged.insert(form);
					doorsOf.insert(info.plugin);
					compared.emplace(form, PluginDoors::Key{ PluginDoors::Detail::Lower(info.plugin), info.local });
				}
				if (quest.story || named || info.shared) {
					auto [it, fresh] = fills.try_emplace(info.plugin);
					if (fresh) {
						if (const auto file = OpenPlugin(info.plugin)) {
							it->second = PluginFills::Read(*file, info.plugin);
						}
						if (!it->second) {
							REX::WARN("StoryShare: {} couldn't be read for how its quests are filled", info.plugin);
						}
					}
					quest.unread = !it->second;
					if (it->second) {
						if (const auto of = it->second->find(info.local); of != it->second->end()) {
							quest.eachGames = quest.eachGames || of->second.EachGames();
							auto [at, first] = picks.try_emplace(info.plugin);
							if (first) {
								at->second = PluginPicks::Find(info.plugin, order, OpenPlugin);
							}
							quest.unread = !at->second;
							if (at->second) {
								if (const auto mine = at->second->find(info.local); mine != at->second->end()) {
									for (const auto& pick : mine->second) {
										quest.picks.push_back({ pick.alias, pick.place });
									}
									quest.eachGames = quest.eachGames || QuestFilter::RunsByRuns(of->second.flags, !mine->second.empty(), info.fromEvent);
								}
							}
						}
					}
				}
				quests.push_back(std::move(quest));
			}
			const auto prints = PrintsOf(compared, plugins);
			for (auto& quest : quests) {
				if (const auto it = prints.find(quest.form); it != prints.end()) {
					quest.fingerprint = it->second;
				}
			}
			QuestReading::Reader reader{ g->world, g->sources, { MAX_SCRIPTS, MAX_HELD } };
			for (const auto form : judged) {
				reader.Quest(form);
			}
			NoteDoors(*g, doorsOf);
			NoteStarts(*g, doorsOf);
			reader.Run(ReadScript, [] { return stopping.load(std::memory_order_relaxed); }, [&] { return Clock::now() > deadline; });
			reader.Finish();
			QuestClassifier::Classifier     classifier{ g->world };
			// The stages first: out of time, a stage without its verdict is a move nobody is warned of, and a scene without one is
			// told as it plays.
			const auto                                                          late = [&] { return stopping || Clock::now() > deadline; };
			std::map<std::pair<Form, std::uint16_t>, QuestClassifier::Verdict> verdicts;
			std::size_t                                                         unjudged = 0;
			for (const auto& quest : quests) {
				if (!judged.contains(quest.form)) {
					continue;
				}
				for (const auto stage : quest.stages) {
					if (late()) {
						++unjudged;
						continue;
					}
					verdicts.emplace(std::pair{ quest.form, stage }, classifier.Judge(quest.form, stage));
				}
			}
			std::vector<StoryPlanner::Talk> talks;
			std::map<Form, std::set<Form>>  saidIn;  // a line -> the scenes that say it
			for (const auto& [form, scene] : g->world.scenes) {
				if (!judged.contains(scene.quest) || stopping) {
					continue;
				}
				talks.push_back({ form, scene.quest, {}, false, scene.editorId, late() ? std::nullopt : classifier.JudgeScene(form).travels });
				for (const auto& action : scene.actions) {
					for (const auto* topics : { &action.lines, &action.choices }) {
						for (const auto topic : *topics) {
							if (const auto it = g->world.topics.find(topic); it != g->world.topics.end()) {
								for (const auto line : it->second.infos) {
									saidIn[line].insert(form);
								}
							}
						}
					}
				}
			}
			for (const auto& [form, line] : g->world.infos) {
				if (!judged.contains(line.quest) || stopping) {
					continue;
				}
				const auto in = saidIn.find(form);
				talks.push_back({ form, line.quest, in == saidIn.end() ? std::vector<Form>{} : std::vector<Form>{ in->second.begin(), in->second.end() }, true, {}, late() ? std::nullopt : classifier.JudgeLine(form).travels });
			}
			if (stopping) {
				return;
			}
			auto plan = StoryPlanner::Make({ &quests, &talks, &rules,
				[&](Form a_quest, std::uint16_t a_stage) {
					const auto it = verdicts.find({ a_quest, a_stage });
					return it != verdicts.end() ? it->second : StoryPlanner::OutOfTime();
				},
				[&](const CoopRules::Record& a_record, std::string_view a_plugin) -> std::optional<Form> {
					if (!a_record.local) {
						return std::nullopt;  // the game keeps no editor ID of a faction
					}
					const auto wanted = std::format("{} {:06X}", a_record.plugin.empty() ? a_plugin : std::string_view{ a_record.plugin }, *a_record.local);
					for (const auto faction : g->world.factionForms) {
						if (CoopRules::Detail::Same(PluginId(*g, *files, faction), wanted)) {
							return faction;
						}
					}
					return std::nullopt;
				},
				[&](Form a_form) { return PluginId(*g, *files, a_form); },
				[&](std::string_view a_plugin, std::uint32_t a_local) -> std::optional<Form> {
					for (const auto& [index, file] : *files) {
						if (CoopRules::Detail::Same(file, a_plugin)) {
							return index >= 0xFE000 ? (a_local <= 0xFFF ? std::optional<Form>{ index << 12 | a_local } : std::nullopt) : std::optional<Form>{ index << 24 | (a_local & 0xFFFFFF) };
						}
					}
					return std::nullopt;
				},
				[&](Form a_quest, std::uint16_t a_stage) { return classifier.Starts(a_quest, a_stage); },
				[&](Form a_quest, const std::vector<int>& a_stages, std::vector<QuestClassifier::NoGoal>& a_dropped, std::vector<QuestClassifier::NoGoal>& a_harms) {
					return classifier.Goals(a_quest, a_stages, &a_dropped, &a_harms);
				} });
			if (unjudged) {
				REX::WARN("StoryShare: out of time: {} stages weren't read, and each is shared as one that moves the players", unjudged);
			}
			for (const auto& note : plan.notes) {
				REX::INFO("StoryShare: {}", note);
			}
			std::size_t moves = 0, takes = 0, hostile = 0, unread = 0, lines = 0;
			for (const auto& quest : plan.quests) {
				lines += quest.talks.size();
				for (const auto& stage : quest.stages) {
					moves += (stage.flags & Protocol::StoryStage::kMoves) != 0;
					takes += (stage.flags & Protocol::StoryStage::kTakes) != 0;
					hostile += (stage.flags & Protocol::StoryStage::kHostile) != 0;
					unread += (stage.flags & Protocol::StoryStage::kUnreadable) != 0;
				}
				REX::INFO("StoryShare: shares {:08X} {} '{}' (fingerprint {:016X}, {} stages with care, {} scenes and lines that move)", quest.quest, PluginId(*g, *files, quest.quest), g->quests.at(quest.quest).editorId,
					quest.fingerprint, quest.stages.size(), quest.talks.size());
			}
			REX::INFO("StoryShare: the plan: {} quests, {} stages that move the players, {} that take the controls or the screen, {} that turn a faction on them, {} that can't be read, {} scenes and lines "
					  "that move the players; made in {} ms on a worker",
				plan.quests.size(), moves, takes, hostile, unread, lines, std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count());
			MainThread::Post([done, plan = std::move(plan)]() mutable { done(std::move(plan)); });
		}, a_making.failed);
	}
	}

	bool Fingerprints(const std::vector<std::uint32_t>& a_quests, std::function<void(std::map<std::uint32_t, std::uint64_t>)> a_done, std::function<void()> a_failed)
	{
		if (shareBusy || stopping) {
			return false;
		}
		std::map<Form, PluginDoors::Key> quests;
		for (const auto form : a_quests) {
			if (auto key = KeyOf(form)) {
				quests.emplace(form, std::move(*key));
			}
		}
		return StartShare([quests = std::move(quests), plugins = LoadedPlugins(), done = std::move(a_done)] {
			auto all = PrintsOf(quests, plugins);
			if (stopping) {
				return;
			}
			MainThread::Post([done, all = std::move(all)]() mutable { done(std::move(all)); });
		}, std::move(a_failed));
	}

	void Stop()
	{
		stopping = true;
		makingPlan.reset();
		if (shareWorker) {
			for (int k = 0; shareBusy && k < 200; ++k) {
				std::this_thread::sleep_for(std::chrono::milliseconds(50));  // it stops at its next script
			}
			if (shareBusy) {
				shareWorker->detach();
			} else {
				shareWorker->join();
			}
			shareWorker = nullptr;  // left to the game's exit
		}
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
