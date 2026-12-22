#include "game/StoryNatives.h"

#include "game/StoryRules.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace StoryNatives
{
	namespace
	{
		using RE::BSScript::NF_util::NativeFunctionBase;
		using Marshall = bool (*)(const NativeFunctionBase*, RE::BSScript::Variable&, RE::BSScript::Internal::VirtualMachine&, std::uint32_t, RE::BSScript::Variable&, const RE::BSScript::StackFrame&);

		constexpr std::size_t   CALLS = static_cast<std::size_t>(Call::kCount);
		constexpr std::size_t   SLOTS = 0x17;           // those NativeFunctionBase declares, 0x00 to 0x16
		constexpr std::size_t   MARSHALL_SLOT = 0x16;   // MarshallAndDispatch
		constexpr std::size_t   FRAMES = 32;            // a stack deeper than this isn't told
		constexpr std::size_t   MAX_SEEN = 64;
		constexpr auto          LOOK_EVERY = std::chrono::seconds(10);
		constexpr std::uint32_t PLAYER = 0x14;

		struct Native
		{
			std::string_view type, name;
			bool             global;
		};
		constexpr std::array<Native, CALLS> NATIVES{ { { "ObjectReference", "MoveTo", false }, { "Game", "FastTravel", true }, { "Game", "FadeOutGame", true },
			{ "InputEnableLayer", "DisablePlayerControls", false }, { "Quest", "Start", false }, { "Quest", "SetCurrentStageID", false } } };

		constexpr std::size_t   FUNCTION_AT = 0x50;  // the C++ function a native stands for (NativeFunction's own field)
		constexpr REL::ID       QUEST_START{ 2254381 }, QUEST_SET_STAGE{ 2254380 };  // +11864E0, +11862C0
		constexpr auto          FRIENDS_STAGE = std::chrono::seconds(20);  // its fragment runs within this
		constexpr auto          SET_OFF = std::chrono::seconds(5);         // and what it sets off by a script of its own

		struct Watch
		{
			const RE::BSScript::IFunction*          function = nullptr;
			Marshall                                original = nullptr;
			std::array<std::uintptr_t, SLOTS + 1>   vtable{};  // [0]: the RTTI locator, then the slots
		};
		std::array<Watch, CALLS> watches;
		std::atomic<bool>        watching{ false };
		Clock::time_point        nextLook{};
		bool                     said = false;

		// Read on the script VM's threads.
		std::mutex                                                              lock;
		std::map<std::pair<std::uint32_t, std::uint16_t>, Clock::time_point>    leftOut;  // a stage -> until when
		Clock::time_point                                                       setOffUntil{}, movesUntil{};  // for what those stages set off; its moves too
		std::set<std::uint32_t>                                                 quests;
		std::function<bool(std::uint32_t, std::uint32_t)>                       stays;
		std::vector<Seen>                                                       seen;
		std::uint32_t                                                           leftOutCalls = 0;
		std::map<std::uint32_t, bool>                                           gate;
		std::map<std::pair<std::uint32_t, std::uint16_t>, Clock::time_point>    friendStages;  // until when
		Clock::time_point                                                       friendsUntil{};
		std::vector<Held>                                                       held;

		std::string_view Text(const RE::BSFixedString& a_text)
		{
			const auto text = a_text.c_str();
			return text ? std::string_view{ text } : std::string_view{};
		}

		bool Same(std::string_view a_a, std::string_view a_b)
		{
			return a_a.size() == a_b.size() && std::ranges::equal(a_a, a_b, [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
		}

		// The form a script object stands for (its handle's low half; an alias's or an item's handle has a tag above), or 0.
		std::uint32_t FormOf(const RE::BSScript::Variable& a_var)
		{
			if (!a_var.is<RE::BSScript::Object>()) {
				return 0;
			}
			const auto object = RE::BSScript::get<RE::BSScript::Object>(a_var);
			const auto handle = object ? object->GetHandle() : 0;
			const auto tag = handle >> 32;
			return tag == 0 || tag == 0xFFFF ? static_cast<std::uint32_t>(handle) : 0;
		}

		struct Caller
		{
			StoryRules::Root root = StoryRules::Root::kOther;
			std::uint32_t    form = 0;
			std::uint32_t    quest = 0;  // a scene's or a line's
			std::uint16_t    stage = 0;
		};

		std::uint16_t StageOf(std::string_view a_function)
		{
			constexpr std::size_t AT = std::string_view{ "Fragment_Stage_" }.size();
			unsigned              stage = 0;
			for (std::size_t k = AT; k < a_function.size() && a_function[k] >= '0' && a_function[k] <= '9' && stage < 100000; ++k) {
				stage = stage * 10 + static_cast<unsigned>(a_function[k] - '0');
			}
			return static_cast<std::uint16_t>((std::min)(stage, 65535u));
		}

		// The frame at the bottom of the stack that makes this call. The stack is this thread's while the call runs.
		Caller CallerOf(const RE::BSScript::StackFrame& a_frame)
		{
			const RE::BSScript::StackFrame* bottom = &a_frame;
			std::size_t                     depth = 0;
			for (; bottom->previousFrame && depth < FRAMES; ++depth) {
				bottom = bottom->previousFrame;
			}
			const auto function = bottom->owningFunction.get();
			if (bottom->previousFrame || bottom == &a_frame || !function) {
				return {};
			}
			std::string_view base;
			auto             type = bottom->owningObjectType.get();
			for (std::size_t n = 0; type && n < FRAMES; ++n, type = type->parentTypeInfo.get()) {
				const std::string_view name = type->GetName() ? type->GetName() : "";
				if (Same(name, "Scene") || Same(name, "TopicInfo") || Same(name, "Quest")) {
					base = name;
					break;
				}
			}
			const auto name = Text(function->GetName());
			Caller     caller{ StoryRules::RootOf(base, name), FormOf(bottom->self) };
			if (caller.root == StoryRules::Root::kStage) {
				caller.stage = StageOf(name);
			}
			// It runs, so the game holds it now, whenever it was loaded.
			if (caller.form != 0 && caller.root == StoryRules::Root::kScene) {
				const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(caller.form);
				caller.quest = scene && scene->parentQuest ? scene->parentQuest->GetFormID() : 0;
			} else if (caller.form != 0 && caller.root == StoryRules::Root::kLine) {
				const auto line = RE::TESForm::GetFormByID<RE::TESTopicInfo>(caller.form);
				caller.quest = line && line->parentTopic && line->parentTopic->ownerQuest ? line->parentTopic->ownerQuest->GetFormID() : 0;
			}
			if (caller.form == 0) {
				caller.root = StoryRules::Root::kOther;
			}
			return caller;
		}

		// What becomes of a call: true, leave it out.
		bool Judge(Call a_call, const Caller& a_caller)
		{
			const auto            now = Clock::now();
			const std::lock_guard l{ lock };
			if (quests.empty()) {
				return false;
			}
			const bool talk = (a_caller.root == StoryRules::Root::kScene || a_caller.root == StoryRules::Root::kLine) && quests.contains(a_caller.quest) &&
							  !(stays && stays(a_caller.quest, a_caller.form));
			const bool moves = a_call == Call::kMoveTo || a_call == Call::kFastTravel;
			const auto offUntil = moves ? movesUntil : setOffUntil;
			bool       leave = false;
			if (a_caller.root == StoryRules::Root::kStage) {
				const auto it = leftOut.find({ a_caller.form, a_caller.stage });
				leave = (!moves && it != leftOut.end() && now < it->second) || (now < offUntil && quests.contains(a_caller.form));
			} else if (talk) {
				leave = now < offUntil;
			}
			if (leave) {
				++leftOutCalls;
				return true;
			}
			if (moves && seen.size() < MAX_SEEN) {
				if (talk) {
					seen.push_back({ a_caller.form, a_caller.quest, a_caller.root == StoryRules::Root::kLine, true });
				} else if (a_caller.root == StoryRules::Root::kOther) {
					seen.push_back({});  // nobody is moved by it: said in the log
				}
			}
			return false;
		}

		// Whether a script's start of a quest is held. It sleeps from before this call on.
		bool HoldStart(const RE::BSScript::Variable& a_self, std::uint32_t a_stackId, int a_stage, const RE::BSScript::StackFrame& a_frame)
		{
			const auto form = FormOf(a_self);
			{
				const std::lock_guard l{ lock };
				if (!gate.contains(form)) {
					return false;
				}
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(form);
			if (!quest || (quest->data.flags & 1) != 0 || (quest->alreadyRun && (quest->data.flags & 0x100) != 0)) {  // runs, or ran and runs only once
				return false;
			}
			const auto            caller = CallerOf(a_frame);
			const auto            now = Clock::now();
			const std::lock_guard l{ lock };
			const auto            it = gate.find(form);
			if (it == gate.end()) {
				return false;
			}
			if (!it->second) {
				const auto friends = friendStages.find({ caller.form, caller.stage });
				const bool theirs = caller.root == StoryRules::Root::kStage ? friends != friendStages.end() && now < friends->second :
																			  caller.root == StoryRules::Root::kOther && now < friendsUntil;
				if (!theirs) {
					return false;
				}
			}
			held.push_back({ form, a_stackId, a_stage });
			return true;
		}

		template <std::size_t I>
		bool Dispatched(const NativeFunctionBase* a_this, RE::BSScript::Variable& a_self, RE::BSScript::Internal::VirtualMachine& a_vm, std::uint32_t a_stackId, RE::BSScript::Variable& a_ret,
			const RE::BSScript::StackFrame& a_frame)
		{
			constexpr auto CALL = static_cast<Call>(I);
			if constexpr (CALL == Call::kQuestStart || CALL == Call::kQuestSetStage) {
				int stage = -1;
				if constexpr (CALL == Call::kQuestSetStage) {
					if (a_frame.size > 0) {
						const auto& argument = a_frame.GetStackFrameVariable(0, a_frame.GetPageForFrame());
						stage = argument.is<std::int32_t>() ? (std::max)(RE::BSScript::get<std::int32_t>(argument), 0) : 0;
					}
				}
				if (HoldStart(a_self, a_stackId, stage, a_frame)) {
					a_ret = true;
					return true;
				}
				return watches[I].original(a_this, a_self, a_vm, a_stackId, a_ret, a_frame);
			}
			// MoveTo is every reference's: only our player's counts
			if ((CALL != Call::kMoveTo || FormOf(a_self) == PLAYER) && Judge(CALL, CallerOf(a_frame))) {
				if constexpr (CALL == Call::kMoveTo) {
					a_ret = true;  // it returns whether the reference was moved
				} else {
					a_ret = nullptr;
				}
				return true;
			}
			return watches[I].original(a_this, a_self, a_vm, a_stackId, a_ret, a_frame);
		}

		constexpr std::array<Marshall, CALLS> HOOKS{ &Dispatched<0>, &Dispatched<1>, &Dispatched<2>, &Dispatched<3>, &Dispatched<4>, &Dispatched<5> };

		RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> LinkedType(std::string_view a_name)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return {};
			}
			const auto              impl = static_cast<RE::BSScript::Internal::VirtualMachine*>(vm.get());
			const RE::BSFixedString name{ a_name.data() };  // interned before the type lock is taken
			RE::BSAutoLock          l{ impl->typeInfoLock };
			const auto              it = impl->objectTypeMap.find(name);
			return it != impl->objectTypeMap.end() && it->second && it->second->IsLinked() ? it->second : RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo>{};
		}

		RE::BSScript::IFunction* Find(const Native& a_native)
		{
			const auto type = LinkedType(a_native.type);
			if (!type) {
				return nullptr;
			}
			const auto look = [&](auto a_functions, std::uint32_t a_count) -> RE::BSScript::IFunction* {
				for (std::uint32_t k = 0; a_functions && k < a_count; ++k) {
					const auto function = a_functions[k].func.get();
					if (function && function->GetIsNative() && Same(Text(function->GetName()), a_native.name)) {
						return function;
					}
				}
				return nullptr;
			};
			return a_native.global ? look(type->GetGlobalFuncIter(), type->GetNumGlobalFuncs()) : look(type->GetMemberFuncIter(), type->GetNumMemberFuncs());
		}
	}

	void Keep()
	{
		const auto now = Clock::now();
		if (now < nextLook) {
			return;
		}
		nextLook = now + LOOK_EVERY;
		std::array<RE::BSScript::IFunction*, CALLS> functions{};
		for (std::size_t k = 0; k < CALLS; ++k) {
			functions[k] = Find(NATIVES[k]);
			if (!functions[k]) {
				if (watching.exchange(false) || !std::exchange(said, true)) {
					const auto& function = NATIVES[k].name;
					REX::WARN("StoryShare: {}.{} isn't there to watch; a mod story's stage caught up here moves the player as a live one", NATIVES[k].type, function);
				}
				return;
			}
		}
		// LetGo calls these two by what was read of them.
		if (*reinterpret_cast<std::uintptr_t*>(reinterpret_cast<std::uintptr_t>(functions[4]) + FUNCTION_AT) != QUEST_START.address() ||
			*reinterpret_cast<std::uintptr_t*>(reinterpret_cast<std::uintptr_t>(functions[5]) + FUNCTION_AT) != QUEST_SET_STAGE.address()) {
			if (!std::exchange(said, true)) {
				REX::WARN("StoryShare: Quest.Start isn't the game's own; the scripts of a mod story aren't watched");
			}
			return;
		}
		std::size_t made = 0;
		for (std::size_t k = 0; k < CALLS; ++k) {
			auto&      watch = watches[k];
			auto&      slot = *reinterpret_cast<std::uintptr_t**>(functions[k]);
			const auto vtable = std::atomic_ref<std::uintptr_t*>{ slot }.load();
			if (vtable == &watch.vtable[1]) {
				continue;
			}
			// Read whole before the function object is pointed at it; a call under way keeps the vtable it read. A copy is made
			// once: a function object bound anew has the engine's vtable, which is the one copied.
			if (!watch.original) {
				watch.vtable[0] = vtable[-1];
				std::memcpy(&watch.vtable[1], vtable, sizeof(std::uintptr_t) * SLOTS);
				watch.original = reinterpret_cast<Marshall>(vtable[MARSHALL_SLOT]);
				watch.vtable[1 + MARSHALL_SLOT] = reinterpret_cast<std::uintptr_t>(HOOKS[k]);
			} else if (vtable[MARSHALL_SLOT] != reinterpret_cast<std::uintptr_t>(watch.original)) {
				watching = false;  // another plugin's since: left to it
				return;
			}
			watch.function = functions[k];
			std::atomic_ref<std::uintptr_t*>{ slot }.store(&watch.vtable[1]);
			++made;
		}
		if (made) {
			REX::INFO("StoryShare: the scripts' moves, fades and control locks of the player are watched ({} natives)", CALLS);
		}
		watching = true;
	}

	bool Watching() { return watching.load(); }

	void LeaveOut(std::uint32_t a_quest, std::uint16_t a_stage, Clock::time_point a_until, bool a_moves)
	{
		const std::lock_guard l{ lock };
		std::erase_if(leftOut, [now = Clock::now()](const auto& a_entry) { return a_entry.second < now; });
		leftOut[{ a_quest, a_stage }] = a_until;
		setOffUntil = (std::max)(setOffUntil, a_until);
		if (a_moves) {
			movesUntil = (std::max)(movesUntil, a_until);
		}
	}

	void SetPlan(std::vector<std::uint32_t> a_quests, std::function<bool(std::uint32_t, std::uint32_t)> a_stays)
	{
		const std::lock_guard l{ lock };
		quests = { a_quests.begin(), a_quests.end() };
		stays = std::move(a_stays);
	}

	std::vector<Seen> Take()
	{
		const std::lock_guard l{ lock };
		return std::exchange(seen, {});
	}

	void SetGate(std::map<std::uint32_t, bool> a_gate)
	{
		const std::lock_guard l{ lock };
		gate = std::move(a_gate);
	}

	void FriendStage(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const std::lock_guard l{ lock };
		if (gate.empty()) {
			return;
		}
		const auto now = Clock::now();
		std::erase_if(friendStages, [now](const auto& a_entry) { return a_entry.second < now; });
		friendStages[{ a_quest, a_stage }] = now + FRIENDS_STAGE;
		friendsUntil = now + SET_OFF;
	}

	std::vector<Held> TakeHeld()
	{
		const std::lock_guard l{ lock };
		return std::exchange(held, {});
	}

	void LetGo(const Held& a_held, bool a_call)
	{
		const auto game = RE::GameVM::GetSingleton();
		const auto vm = game ? game->GetVM() : nullptr;
		if (!vm) {
			return;
		}
		const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_held.quest);
		if (a_call && quest) {
			if (a_held.stage < 0) {
				static REL::Relocation<bool (*)(RE::BSScript::IVirtualMachine*, std::uint32_t, RE::TESQuest*)> start{ QUEST_START };
				start(vm.get(), a_held.stack, quest);
			} else {
				static REL::Relocation<bool (*)(RE::BSScript::IVirtualMachine*, std::uint32_t, RE::TESQuest*, std::uint32_t)> set{ QUEST_SET_STAGE };
				set(vm.get(), a_held.stack, quest, static_cast<std::uint32_t>(a_held.stage));
			}
			return;
		}
		RE::BSScript::Variable answer;
		answer = a_held.stage >= 0;
		vm->ReturnFromLatent(a_held.stack, answer);
	}

	std::uint32_t TakeLeftOut()
	{
		const std::lock_guard l{ lock };
		return std::exchange(leftOutCalls, 0);
	}

	void Clear()
	{
		const std::lock_guard l{ lock };
		leftOut.clear();
		setOffUntil = {};
		movesUntil = {};
		quests.clear();
		stays = nullptr;
		seen.clear();
	}
}
