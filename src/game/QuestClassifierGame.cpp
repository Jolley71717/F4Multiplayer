#include "game/QuestClassifierGame.h"

#include "Config.h"
#include "MainThread.h"
#include "PexReader.h"
#include "QuestClassifier.h"
#include "QuestFacts.h"
#include "SceneClassifier.h"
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
#include <cstring>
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
			// the fragment scripts of each quest's scenes and lines (read with the quest's own scripts); whether the scenes and
			// dialogue were read (a scene or line fragment table that kept growing leaves them unread, as before)
			std::map<Form, std::vector<std::string>> dialogueScripts;
			bool                                     dialogue = false;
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

		// ---- Scenes and dialogue, as the game holds them ------------------------------------------------------------
		//
		// The stages a scene, a phase, a timer action or a line sets are not in the forms: each Load puts them in a table of
		// the game's own keyed by the object, and the game reads them from there as the scene or line plays. Their getters
		// (each "none" is -1, the game's constant at +24D7AC0):
		// - a scene's begin and end (SCQS, BGSScene::Load +634750 ID 2206816 -> +6364B0): +6363F0 (ID 2206834), read as the
		//   scene begins and ends (+636620 ID 2206836);
		// - a phase's begin and end (SCQS in the phase's chunks, +6425C0 ID 2207048 -> +642AB0): +642A00 (ID 2207053), the
		//   same table +642880 (ID 2207052) reads as the phase starts;
		// - a timer action's end (SCQS, BGSSceneActionTimer's Load +6413C0 ID 2207015 -> +641700): +641660 (ID 2207018);
		// - a line's begin and end (TIQS, TESTopicInfo's Load -> +69F320 ID 2208461): +69F260 (ID 2208460), the table
		//   +69F5A0 (ID 2208465) reads as the line begins or ends, posting the stage with the line's event (+52E790 ID
		//   2201722), then the same for its shared info (dataInfo); on its begin it starts its scene (TESTopicInfo::GetScene
		//   +69EBC0 ID 2208453) unless that waits for its end (StartSceneOnEnd, flag 1).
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
		using StagePair = void (*)(const void*, std::int16_t*, std::int16_t*);
		using StageOne = std::int16_t (*)(const void*);

		void AddStage(std::vector<int>& a_stages, std::int16_t a_stage)
		{
			if (a_stage >= 0 && std::ranges::find(a_stages, a_stage) == a_stages.end()) {
				a_stages.push_back(a_stage);
			}
		}

		void PairStages(const REL::Relocation<StagePair>& a_get, const void* a_of, std::vector<int>& a_into)
		{
			std::int16_t begin = -1, end = -1;
			a_get(a_of, &begin, &end);
			AddStage(a_into, begin);
			AddStage(a_into, end);
		}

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

		// each form's fragment script and the functions of it the game runs, from its rows (references let go here)
		std::map<Form, std::pair<std::string, std::vector<std::string>>> FragmentNames(std::vector<FragmentRow> a_rows)
		{
			std::map<Form, std::pair<std::string, std::vector<std::string>>> names;
			for (const auto& row : a_rows) {
				const char* script = row.fragment->objectName.c_str();
				const char* function = row.fragment->functionName.c_str();
				if (!script || !*script || !function || !*function) {
					continue;
				}
				auto& [s, functions] = names[row.form];
				if (s.empty()) {
					s = script;
				}
				if (std::ranges::none_of(functions, [&](const std::string& f) { return QuestFacts::Same(f, function); })) {
					functions.emplace_back(function);
				}
			}
			a_rows.clear();
			return names;
		}

		constexpr Form PLAYER_REF = 0x14;

		// Who an alias of a_quest is, by how it is filled (BGSRefAlias::Load +62C850 ID 2206688: ALFR forced, its reference's
		// handle in fillData's first word; ALUA a unique actor, its TESNPC there after InitItem +62DA60 ID 2206689). The fill is
		// copied under the quest's alias lock, the reference looked up after it is let go (the layout: F4MPTypes.h,
		// BGSRefAliasFill_F4MP).
		QuestFacts::Speaker SpeakerOf(RE::TESQuest* a_quest, std::uint32_t a_alias)
		{
			std::optional<std::uint16_t> fill;
			std::uint64_t                word = 0;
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
				return QuestFacts::Speaker::kUnique;
			case RE::BGSRefAlias::FILL_TYPE::kConditions:
			case RE::BGSRefAlias::FILL_TYPE::kFromEvent:
			case RE::BGSRefAlias::FILL_TYPE::kCreated:
			case RE::BGSRefAlias::FILL_TYPE::kNearAlias:
				return QuestFacts::Speaker::kGeneric;
			default:
				return QuestFacts::Speaker::kUnknown;  // from another alias, or another quest's: not followed
			}
		}

		void AddTopic(const RE::TESTopic* a_topic, std::vector<Form>& a_into)
		{
			if (a_topic && std::ranges::find(a_into, a_topic->GetFormID()) == a_into.end()) {
				a_into.push_back(a_topic->GetFormID());
			}
		}

		// One scene action as the facts hold it.
		std::optional<QuestFacts::SceneAction> ActionOf(RE::BGSSceneAction* a_action, std::vector<int>& a_sceneStages)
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
				AddTopic(static_cast<RE::BGSSceneActionDialogue*>(a_action)->topic, a.lines);
				break;
			case Type::kPlayerDialogue:
				{
					const auto* p = static_cast<RE::BGSSceneActionPlayerDialogue*>(a_action);
					for (std::size_t k = 0; k < 4; ++k) {
						AddTopic(p->responseTopics[k], a.choices);
						AddTopic(p->pNPCResponseTopics[k], a.lines);
					}
					break;
				}
			case Type::kNPCResponse:
				{
					const auto* r = static_cast<RE::BGSSceneActionNPCResponseDialogue*>(a_action);
					for (std::size_t k = 0; k < 4; ++k) {
						AddTopic(r->responseTopics[k], a.lines);
					}
					break;
				}
			case Type::kStartScene:
				{
					a.alias = -1;
					const auto* s = static_cast<RE::BGSSceneActionStartScene*>(a_action);
					const auto  add = [&](const RE::BGSScene* a_scene) {
                        if (a_scene && std::ranges::find(a.scenes, a_scene->GetFormID()) == a.scenes.end()) {
                            a.scenes.push_back(a_scene->GetFormID());
                        }
					};
					for (const auto* data : s->scenesA) {
						if (data) {
							add(data->pScene);
						}
					}
					add(s->scene);
					break;
				}
			case Type::kTimer:
				{
					a.alias = -1;
					static const REL::Relocation<StageOne> get{ REL::ID{ 2207018 } };  // +641660
					AddStage(a.stages, get(a_action));
					for (const int st : a.stages) {
						AddStage(a_sceneStages, static_cast<std::int16_t>(st));
					}
					break;
				}
			default:
				break;
			}
			return a;
		}

		// On the main thread: every scene, topic and line into a_g's facts, with their fragments from the VM's tables and
		// the stages they set from the game's. False: a fragment table kept growing and was not all copied (the scenes are
		// then left unread, as before: a stage that starts one is unknown).
		bool GatherDialogue(Gathered& a_g)
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			const auto game = RE::GameVM::GetSingleton();
			if (!handler || !game) {
				return false;
			}
			auto& system = game->fragmentSystem;
			bool  cut = false;
			auto  sceneNames = FragmentNames(CopyRows(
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
                a_g.tableLocked, cut));
			auto infoNames = FragmentNames(CopyRows(
                system.kTopicInfoFragmentSpinLock, [&](auto&& a_row) {
                    for (const auto& [form, fragments] : system.topicInfoFragments) {
                        if (const auto* f = fragments.get()) {
                            a_row(form, f->beginFragment);
                            a_row(form, f->endFragment);
                        }
                    }
                },
                a_g.tableLocked, cut));
			if (cut) {
				return false;
			}
			const auto scriptOf = [&](Form a_quest, const std::string& a_script) {
				if (a_quest && !a_script.empty()) {
					a_g.dialogueScripts[a_quest].push_back(a_script);
				}
			};
			const REL::Relocation<StagePair> sceneStages{ REL::ID{ 2206834 } };  // +6363F0
			const REL::Relocation<StagePair> phaseStages{ REL::ID{ 2207053 } };  // +642A00
			const REL::Relocation<StagePair> infoStages{ REL::ID{ 2208460 } };   // +69F260
			for (const auto scene : handler->GetFormArray<RE::BGSScene>()) {
				if (!scene) {
					continue;
				}
				QuestFacts::Scene s;
				s.form = scene->GetFormID();
				const char* editorId = scene->GetFormEditorID();
				s.editorId = editorId ? editorId : "";
				s.quest = scene->parentQuest ? scene->parentQuest->GetFormID() : 0;
				PairStages(sceneStages, scene, s.stages);  // as it begins and ends
				for (const auto phase : scene->phases) {
					if (phase) {
						PairStages(phaseStages, phase, s.stages);  // as the phase begins and ends
					}
				}
				s.detailed = true;
				s.beginsOnStart = (scene->flags & 1) != 0;  // FNAM's first bit (BGSScene::FLAG::kBeginOnQuestStart)
				if (const auto it = sceneNames.find(s.form); it != sceneNames.end()) {
					s.script = it->second.first;
					s.functions = std::move(it->second.second);
				}
				for (const auto action : scene->actions) {
					if (action) {
						if (auto a = ActionOf(action, s.stages)) {
							s.actions.push_back(std::move(*a));
						}
					}
				}
				if (scene->parentQuest) {
					for (const auto& action : s.actions) {
						if (action.alias >= 0 && !s.speakers.contains(action.alias)) {
							s.speakers[action.alias] = SpeakerOf(scene->parentQuest, static_cast<std::uint32_t>(action.alias));
						}
					}
				}
				scriptOf(s.quest, s.script);
				a_g.world.scenes[s.form] = std::move(s);
			}
			for (const auto topic : handler->GetFormArray<RE::TESTopic>()) {
				if (!topic) {
					continue;
				}
				QuestFacts::Topic t;
				t.form = topic->GetFormID();
				t.quest = topic->ownerQuest ? topic->ownerQuest->GetFormID() : 0;
				t.type = topic->data.type;
				t.subtype = topic->data.subtype;
				for (std::uint32_t k = 0; topic->topicInfos && k < topic->numTopicInfos; ++k) {
					auto* info = topic->topicInfos[k];
					if (!info) {
						continue;
					}
					QuestFacts::Info i;
					i.form = info->GetFormID();
					i.topic = t.form;
					i.quest = t.quest;
					PairStages(infoStages, info, i.stages);  // as it begins and ends
					if (const auto* scene = info->GetScene()) {
						i.scene = scene->GetFormID();
					}
					if (info->dataInfo && info->dataInfo != info) {
						i.shared = info->dataInfo->GetFormID();
					}
					if (const auto it = infoNames.find(i.form); it != infoNames.end()) {
						i.script = it->second.first;
						i.functions = std::move(it->second.second);
					}
					scriptOf(i.quest, i.script);
					t.infos.push_back(i.form);
					a_g.world.infos[i.form] = std::move(i);
				}
				a_g.world.topics[t.form] = std::move(t);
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
			auto fragments = StageFragments(g->tableLocked, g->tableCut);
			g->dialogue = GatherDialogue(*g);
			if (!g->dialogue) {
				g->world.scenes.clear();
				g->world.topics.clear();
				g->world.infos.clear();
				g->dialogueScripts.clear();
			}
			g->world.scenesRead = g->dialogue;
			g->world.dialogueRead = g->dialogue;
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
				if (const auto it = g.dialogueScripts.find(a_quest); it != g.dialogueScripts.end()) {
					for (const auto& s : it->second) {
						Script(s);  // its scenes' and lines' fragments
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

		// A master's stage's verdict as the hand rows are compared with it
		QuestClassifierReport::Judged JudgedOf(const Gathered& a_g, Form a_form, int a_stage, const QuestClassifier::Verdict& a_verdict)
		{
			QuestClassifierReport::Judged j{ MasterKey(a_g, a_form), a_stage, a_verdict.moves, a_verdict.wait };
			j.unknown = a_verdict.unknown;
			for (const auto& row : a_verdict.hostile) {
				j.hostile.emplace(MasterKey(a_g, row.faction), static_cast<int>(row.call));
			}
			return j;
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
			if (g.dialogue) {
				// a scene's or a line's script the walk could meet that was not read (another quest's, or past a limit) is as
				// one that could not be: a verdict that reaches it is unknown
				for (const auto& [form, scene] : g.world.scenes) {
					if (!scene.script.empty() && !g.world.ScriptOf(scene.script)) {
						g.world.unread.insert(scene.script);
					}
				}
				for (const auto& [form, line] : g.world.infos) {
					if (!line.script.empty() && !g.world.ScriptOf(line.script)) {
						g.world.unread.insert(line.script);
					}
				}
			}
			g.world.Index();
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
				std::size_t talk = 0, watched = 0;         // stages reached by dialogue: talk-advance, watched-advance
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
					facts.fragments.size(), info.scripts.size()));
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
						++(advance ? a_tally.talk : a_tally.watched);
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
						  "(talk-advance {}, watched-advance {}); {} stages known now that were unknown with no scenes read, {} unknown now that were known",
					a_whose, a_talk.Scenes().size(), list, a_talk.lines, a_talk.unknownLines, a_talk.linesInScenes, a_talk.stopped ? " (stopped early)" : "", a_tally.talk + a_tally.watched,
					a_tally.talk, a_tally.watched, a_tally.knownNow, a_tally.unknownNow);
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
