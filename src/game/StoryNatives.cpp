#include "game/StoryNatives.h"

#include "MainThread.h"
#include "game/ChoiceAsk.h"
#include "game/ChildWalk.h"
#include "game/InputLayers.h"
#include "game/Papyrus.h"
#include "game/QuestChildren.h"
#include "game/Rides.h"
#include "game/SaveGuard.h"
#include "game/SceneHang.h"
#include "game/StoryRuns.h"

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

		using PlayerCalls::Kind;

		constexpr auto&         NATIVES = PlayerCalls::CALLS;
		// ... and the two starts of a quest: held for a friend's picks, and told of when a script kept off our player makes them.
		constexpr std::array STARTS{ PlayerCalls::Call{ "Quest", "Start" }, PlayerCalls::Call{ "Quest", "SetCurrentStageID" } };
		constexpr std::size_t   START = NATIVES.size(), SET_STAGE = START + 1;
		constexpr std::size_t   CALLS = NATIVES.size() + STARTS.size();
		constexpr const PlayerCalls::Call& NativeAt(std::size_t a_k) { return a_k < START ? NATIVES[a_k] : STARTS[a_k - START]; }
		constexpr bool                     Needed(std::size_t a_k) { return a_k < PlayerCalls::NEEDED || a_k >= START; }

		constexpr std::size_t   FUNCTION_AT = 0x50;  // the C++ function a native stands for (NativeFunction's own field)
		constexpr REL::ID       QUEST_START{ 2254381 }, QUEST_SET_STAGE{ 2254380 };  // +11864E0, +11862C0
		constexpr auto          FRIENDS_STAGE = std::chrono::seconds(20);  // its fragment begins within this, and its script may run on
		constexpr auto          SET_OFF = std::chrono::seconds(5);         // and what it sets off by a script of its own
		constexpr std::size_t   SLOTS = 0x17;           // those NativeFunctionBase declares, 0x00 to 0x16
		constexpr std::size_t   MARSHALL_SLOT = 0x16;   // MarshallAndDispatch
		constexpr std::size_t   FRAMES = 32;            // a stack deeper than this isn't told
		constexpr std::size_t   MAX_SEEN = 64;
		constexpr auto          LOOK_EVERY = std::chrono::seconds(10);
		constexpr auto          SCENES_EVERY = std::chrono::seconds(1);
		constexpr std::uint32_t PLAYER = 0x14;
		constexpr std::uint32_t CAPS = 0xF;  // Caps001, Fallout4.esm

		struct Watch
		{
			const RE::BSScript::IFunction*          function = nullptr;
			Marshall                                original = nullptr;
			std::array<std::uintptr_t, SLOTS + 1>   vtable{};  // [0]: the RTTI locator, then the slots
		};
		std::array<Watch, CALLS> watches;
		std::atomic<bool>        watching{ false };
		Clock::time_point        nextLook{}, nextScenes{};
		bool                     said = false;

		// Read on the script VM's threads.
		std::mutex                                                              lock;
		StoryRuns::Book                                                         runs;
		StoryRuns::Bound                                                        bound;
		SceneHang::Takes                                                        takes;  // the controls the plan's players' scripts took, for a scene that hangs
		std::atomic<bool>                                                       active{ false };  // runs.Active(), asked by every call
		std::atomic<bool>                                                       planned{ false };  // quests isn't empty
		std::set<std::uint32_t>                                                 quests;
		std::function<bool(std::uint32_t, std::uint32_t)>                       stays;
		std::function<bool(std::uint32_t, std::uint16_t)>                       moves;
		std::mutex                                                              playingLock;  // taken last, and nothing is asked with it held
		StoryRuns::LastPlaying                                                  lastPlaying;
		StageMoves::Doer                                                        doer;
		std::atomic<bool>                                                       doing{ false };  // doer.Any()
		std::vector<Seen>                                                       seen;
		std::atomic<std::uint32_t>                                              sessionScene{ 0 };
		std::uint32_t                                                           leftOutCalls = 0;
		std::map<std::uint32_t, bool>                                           gate;  // true: at every start; false: at a friend's stage's
		std::map<std::pair<std::uint32_t, std::uint16_t>, Clock::time_point>    friendStages;  // until when
		Clock::time_point                                                       friendsUntil{};
		std::vector<Held>                                                       held;
		StoryRuns::HostsStages                                                  hostsStages;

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
		std::uint32_t FormIdOf(const RE::BSScript::Variable& a_var)
		{
			if (!a_var.is<RE::BSScript::Object>()) {
				return 0;
			}
			const auto object = RE::BSScript::get<RE::BSScript::Object>(a_var);
			const auto handle = object ? object->GetHandle() : 0;
			const auto tag = handle >> 32;
			return tag == 0 || tag == 0xFFFF ? static_cast<std::uint32_t>(handle) : 0;
		}

		using StoryRuns::Caller;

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
			Caller     caller{ StoryRules::RootOf(base, name), FormIdOf(bottom->self) };
			if (caller.root == StoryRules::Root::kStage) {
				caller.stage = StageOf(name);
				caller.quest = caller.form;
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
			if (caller.root == StoryRules::Root::kOther) {
				const auto whom = StoryRuns::ByWhom(name);
				caller.byPlayer = whom && *whom < bottom->size && FormIdOf(bottom->GetStackFrameVariable(*whom, bottom->GetPageForFrame())) == PLAYER;
			}
			return caller;
		}

		// With the lock held.
		bool Planned(const Caller& a_caller)
		{
			const bool talk = a_caller.root == StoryRules::Root::kScene || a_caller.root == StoryRules::Root::kLine;
			return quests.contains(a_caller.quest) && (!talk || !(stays && stays(a_caller.quest, a_caller.form)));
		}

		// What becomes of a call on this player: true, leave it out.
		bool Judge(const PlayerCalls::Call& a_call, const Caller& a_caller)
		{
			using StoryRules::Root;
			const std::lock_guard l{ lock };
			const bool            plan = Planned(a_caller);
			if (runs.Leaves(a_call.kind, a_caller, plan, Clock::now())) {
				++leftOutCalls;
				return true;
			}
			if (a_call.kind == Kind::kMoves && (a_call.travels || a_caller.root == Root::kStage)) {
				doer.Moves(a_caller);
			}
			if (a_call.travels && !quests.empty() && seen.size() < MAX_SEEN) {
				if (plan && a_caller.root != Root::kStage) {
					// The player hasn't gone yet on any thread: MoveTo only queues the travel for after the frame's drawing
					// (+1158DC0, ID 2253492).
					const auto player = RE::PlayerCharacter::GetSingleton();
					seen.push_back({ a_caller.form, a_caller.quest, a_caller.root == Root::kLine, true, a_caller.form == sessionScene.load(std::memory_order_relaxed),
						player ? PlaceOf(player) : StoryRules::Own::Place{}, Clock::now() });
				} else if (a_caller.root == Root::kOther) {
					seen.push_back({});  // nobody is moved by it: said in the log
				}
			}
			return false;
		}

		const RE::BSScript::Variable* FirstOf(const RE::BSScript::StackFrame& a_frame)
		{
			return a_frame.size > 0 ? &a_frame.GetStackFrameVariable(0, a_frame.GetPageForFrame()) : nullptr;
		}

		// Whether the call is one that does to this player what its row says.
		bool Counts(const PlayerCalls::Call& a_call, const RE::BSScript::Variable& a_self, const RE::BSScript::StackFrame& a_frame)
		{
			const auto* first = FirstOf(a_frame);
			if (a_call.on == PlayerCalls::On::kSelf && FormIdOf(a_self) != PLAYER) {
				return false;
			}
			if (a_call.on == PlayerCalls::On::kFirst) {
				if (!first || FormIdOf(*first) != PLAYER) {
					return false;
				}
				// an item picked up by a script is the player's to have
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(FormIdOf(a_self));
				const auto base = ref ? ref->GetObjectReference() : nullptr;
				if (!base) {
					return false;
				}
				switch (base->GetFormType()) {
				case RE::ENUM_FORM_ID::kWEAP:
				case RE::ENUM_FORM_ID::kARMO:
				case RE::ENUM_FORM_ID::kAMMO:
				case RE::ENUM_FORM_ID::kMISC:
				case RE::ENUM_FORM_ID::kALCH:
				case RE::ENUM_FORM_ID::kBOOK:
				case RE::ENUM_FORM_ID::kKEYM:
				case RE::ENUM_FORM_ID::kNOTE:
				case RE::ENUM_FORM_ID::kINGR:
				case RE::ENUM_FORM_ID::kFLOR:
					return false;
				default:
					return true;
				}
			}
			if (a_call.kind == Kind::kGives) {
				return first && FormIdOf(*first) == CAPS;
			}
			if (a_call.when == PlayerCalls::When::kAlways) {
				return true;
			}
			std::vector<std::optional<bool>> args;
			for (std::uint32_t k = 0; k < a_frame.size; ++k) {
				const auto& arg = a_frame.GetStackFrameVariable(k, a_frame.GetPageForFrame());
				if (arg.is<bool>()) {
					args.push_back(RE::BSScript::get<bool>(arg));
				}
			}
			return !args.empty() && PlayerCalls::Counts(a_call, args);
		}

		// A call left out that takes something off the screen as it puts something else on: that half is done.
		void GiveBack(const PlayerCalls::Call& a_call, const RE::BSScript::Variable& a_self)
		{
			if (a_call.back == PlayerCalls::GivesBack::kItself) {
				if (const auto form = RE::TESForm::GetFormByID(FormIdOf(a_self)); form && form->GetFormType() == RE::ENUM_FORM_ID::kIMAD) {
					RE::ImageSpaceModifierInstanceForm::Stop(reinterpret_cast<RE::TESImageSpaceModifier*>(form));  // as PopTo's own first call
				}
			} else if (a_call.back == PlayerCalls::GivesBack::kCrossFade) {
				static REL::Relocation<void (*)(float)> removeCrossFade{ REL::ID{ 2199915 } };  // +4AD6C0, what ImageSpaceModifier.RemoveCrossFade calls
				removeCrossFade(0.0f);
			}
		}

		struct Flags
		{
			std::uint32_t user = 0, other = 0;
			bool          held = false;  // by a script or the game: not a free slot
		};

		// What each layer of the controls lets through now.
		std::vector<Flags> Layers()
		{
			std::vector<Flags> all;
			InputLayers::Each([&](const InputLayers::Layer& a_layer) { all.push_back({ a_layer.user, a_layer.other, a_layer.held }); });
			return all;
		}

		// What a layer lets through now, for Takes; none: it is gone.
		auto LetsOf(const std::vector<Flags>& a_layers)
		{
			return [&a_layers](std::uint32_t a_layer) {
				return a_layer < a_layers.size() && a_layers[a_layer].held ? std::optional{ std::pair{ a_layers[a_layer].user, a_layers[a_layer].other } } : std::nullopt;
			};
		}

		// As InputEnableLayer's own natives do (+112D330, ID 2252674, for a script).
		void Enable(std::uint32_t a_layer, std::uint32_t a_user, std::uint32_t a_other)
		{
			const auto manager = RE::BSInputEnableManager::GetSingleton();
			manager->EnableUserEvent(a_layer, static_cast<RE::UserEvents::USER_EVENT_FLAG>(a_user), true, RE::UserEvents::SENDER_ID::kScript);
			manager->EnableOtherEvent(a_layer, static_cast<RE::OtherInputEvents::OTHER_EVENT_FLAG>(a_other), true, RE::UserEvents::SENDER_ID::kScript);
		}

		// The script goes on with this. A latent call's stack sleeps already: it is woken here, as the game's own do when they
		// can't begin (see the header).
		bool Answer(const NativeFunctionBase* a_this, RE::BSScript::Internal::VirtualMachine& a_vm, std::uint32_t a_stackId, RE::BSScript::Variable& a_ret)
		{
			const auto set = [](RE::BSScript::Variable& a_var, bool a_true) {
				if (a_true) {
					a_var = true;
				} else {
					a_var = nullptr;
				}
			};
			const auto answer = StoryRuns::LeftOut(a_this->isLatent, a_this->retType.GetRawType() == RE::BSScript::TypeInfo::RawType::kBool, [&](bool a_true) {
				RE::BSScript::Variable wakes;
				set(wakes, a_true);
				a_vm.ReturnFromLatent(a_stackId, wakes);
			});
			set(a_ret, answer == StoryRuns::Answer::kTrue);
			return true;
		}

		// Whether a script's start of a quest is held. It sleeps from before this call on.
		bool HoldStart(const RE::BSScript::Variable& a_self, std::uint32_t a_stackId, int a_stage, const RE::BSScript::StackFrame& a_frame)
		{
			const auto form = FormIdOf(a_self);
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
				const bool theirs = caller.root == StoryRules::Root::kStage ?
				                        friends != friendStages.end() && (now < friends->second || runs.Running({ caller.form, caller.stage })) :
				                        caller.root == StoryRules::Root::kOther && now < friendsUntil;
				if (!theirs) {
					return false;
				}
			}
			held.push_back({ form, a_stackId, a_stage });
			return true;
		}

		// The quest's scenes that play now, or the last known: while the loader adds or frees them (QuestChildren::Held), and off
		// the main thread. Never with the lock held: it has one of its own.
		//
		// Quest.Start and Quest.SetCurrentStageID run with the VM's own update, not in a script's tasklet: neither is registered as
		// callable from one (+11866B0 ID 2254384 registers them, and NativeFunctionBase's +41 stays 0 from +2101810 ID 2314782), and
		// the VM then leaves the call (+2124780 ID 2315231) to its update (+2125ED0 ID 2315237). That one isn't the main thread's
		// alone: it runs on the game's job threads as well (the rig, 2027-01-01). So the thread is asked each time, as it is for a
		// stage's events, which come from whoever sets the stage.
		StoryRuns::Playing Playing(std::uint32_t a_quest)
		{
			if (!MainThread::IsMain()) {
				const std::lock_guard l{ playingLock };
				return lastPlaying.Last(a_quest);
			}
			std::vector<std::uint32_t> playing;
			if (const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest)) {
				QuestChildren::Held children{ quest };
				if (children.State() == ChildWalk::State::kBusy) {
					const std::lock_guard l{ playingLock };
					return lastPlaying.Last(a_quest);
				}
				playing = children.ScenesPlaying();
			}
			const std::lock_guard l{ playingLock };
			return lastPlaying.Read(a_quest, std::move(playing));
		}

		// A stage's script or a scene that is kept off our player sets a stage of a quest (a_stage), or starts one (-1): what that
		// does is kept off them too. Said before the call: a running quest's stage begins inside it (+11862C0, ID 2254380), a
		// stopped one starts first, with its own first stages (+11864E0, ID 2254381).
		void NoteSets(const RE::BSScript::Variable& a_self, int a_stage, const RE::BSScript::StackFrame& a_frame)
		{
			if (!active.load(std::memory_order_relaxed) && !doing.load(std::memory_order_relaxed)) {
				return;
			}
			const auto form = FormIdOf(a_self);
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(form);
			if (!quest) {
				return;
			}
			const auto            caller = CallerOf(a_frame);
			const auto            playing = Playing(form).scenes;
			const auto            now = Clock::now();
			const std::lock_guard l{ lock };
			if ((quest->data.flags & 1) == 0) {
				runs.Sets(caller, { form, StoryRuns::Book::ANY }, now, playing);
				doer.Sets(caller, { form, StoryRuns::Book::ANY });
			}
			if (a_stage >= 0 && a_stage < StoryRuns::Book::ANY) {
				runs.Sets(caller, { form, static_cast<std::uint16_t>(a_stage) }, now, playing);
				doer.Sets(caller, { form, static_cast<std::uint16_t>(a_stage) });
			}
		}

		// The timer whose event makes this call, started again (StoryRuns::AgainFor). Queued to the VM from here as the stage's
		// own script would have been by the call. False: no timer's event made it, or the VM didn't take it.
		bool TimerAgain(const RE::BSScript::StackFrame& a_frame)
		{
			const RE::BSScript::StackFrame* bottom = &a_frame;
			for (std::size_t depth = 0; bottom->previousFrame && depth < FRAMES; ++depth) {
				bottom = bottom->previousFrame;
			}
			const auto function = bottom->owningFunction.get();
			if (bottom->previousFrame || bottom == &a_frame || !function || bottom->size == 0 || !bottom->self.is<RE::BSScript::Object>()) {
				return false;
			}
			const auto  again = StoryRuns::AgainFor(Text(function->GetName()));
			const auto& timer = bottom->GetStackFrameVariable(0, bottom->GetPageForFrame());
			if (!again || !timer.is<std::int32_t>()) {
				return false;
			}
			const auto id = RE::BSScript::get<std::int32_t>(timer);
			return Papyrus::CallOn(RE::BSScript::get<RE::BSScript::Object>(bottom->self), again->function, [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 2 };
				a_out[0] = again->after;
				a_out[1] = id;
			});
		}

		// Whether a script's own call for a stage is left out, as only the host's game runs that one.
		bool LeftToHost(const RE::BSScript::Variable& a_self, int a_stage, const RE::BSScript::StackFrame& a_frame)
		{
			if (a_stage < 0 || a_stage > 0xFFFF) {
				return false;
			}
			const StoryRuns::Stage stage{ FormIdOf(a_self), static_cast<std::uint16_t>(a_stage) };
			bool                   say = false;
			{
				const std::lock_guard l{ lock };
				if (!hostsStages.Has(stage)) {
					return false;
				}
				say = hostsStages.SayIt(stage);
			}
			const bool again = TimerAgain(a_frame);
			if (say) {
				REX::INFO("StoryNatives: a script here sets stage {} of {:08X}, which damages a workbench's own pieces: left to the host's game{}", stage.stage, stage.quest,
					again ? ", and its timer runs again" : "");
			}
			return true;
		}

		template <std::size_t I>
			requires(I >= START)
		bool Dispatched(const NativeFunctionBase* a_this, RE::BSScript::Variable& a_self, RE::BSScript::Internal::VirtualMachine& a_vm, std::uint32_t a_stackId, RE::BSScript::Variable& a_ret,
			const RE::BSScript::StackFrame& a_frame)
		{
			int stage = -1;
			if constexpr (I == SET_STAGE) {
				if (a_frame.size > 0) {
					const auto& argument = a_frame.GetStackFrameVariable(0, a_frame.GetPageForFrame());
					stage = argument.is<std::int32_t>() ? (std::max)(RE::BSScript::get<std::int32_t>(argument), 0) : 0;
				}
				if (LeftToHost(a_self, stage, a_frame)) {
					return Answer(a_this, a_vm, a_stackId, a_ret);
				}
			}
			NoteSets(a_self, stage, a_frame);
			if constexpr (I == SET_STAGE) {
				if (const auto quest = FormIdOf(a_self); stage <= 0xFFFF && StoryChoices::Find(quest, static_cast<std::uint32_t>(stage))) {
					switch (ChoiceAsk::StageCalled(quest, static_cast<std::uint16_t>(stage), a_stackId, ScriptCalling(a_frame))) {
					case ChoiceAsk::Verdict::kCall:
						break;
					case ChoiceAsk::Verdict::kRefused:
						{
							RE::BSScript::Variable unset;
							unset = false;
							a_vm.ReturnFromLatent(a_stackId, unset);
							a_ret = true;  // the wake has been given
							return true;
						}
					case ChoiceAsk::Verdict::kHeld:
						a_ret = true;  // the wake will come
						return true;
					}
				}
			}
			if (HoldStart(a_self, a_stackId, stage, a_frame)) {
				a_ret = true;  // the wake will come (LetGo)
				return true;
			}
			return watches[I].original(a_this, a_self, a_vm, a_stackId, a_ret, a_frame);
		}

		template <std::size_t I>
			requires(I < START)
		bool Dispatched(const NativeFunctionBase* a_this, RE::BSScript::Variable& a_self, RE::BSScript::Internal::VirtualMachine& a_vm, std::uint32_t a_stackId, RE::BSScript::Variable& a_ret,
			const RE::BSScript::StackFrame& a_frame)
		{
			constexpr const auto& CALL = NATIVES[I];
			const auto            call = [&] { return watches[I].original(a_this, a_self, a_vm, a_stackId, a_ret, a_frame); };
			if constexpr (CALL.kind == Kind::kAsks) {
				if (!active.load(std::memory_order_relaxed)) {
					return call();
				}
				const auto form = FormIdOf(a_self);
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(form);
				if (!ref || ref->Get3D()) {
					return call();
				}
				const auto caller = CallerOf(a_frame);
				bool       told = false;
				{
					const std::lock_guard l{ lock };
					told = runs.Asked(a_stackId, form, caller, Planned(caller), Clock::now());
				}
				return told ? Answer(a_this, a_vm, a_stackId, a_ret) : call();
			} else {
				constexpr bool LAYER = CALL.type == "InputEnableLayer";
				if (!(active.load(std::memory_order_relaxed) || ((CALL.travels || LAYER) && planned.load(std::memory_order_relaxed)) || (CALL.kind == Kind::kMoves && doing.load(std::memory_order_relaxed))) || !Counts(CALL, a_self, a_frame)) {
					return call();
				}
				const auto caller = CallerOf(a_frame);
				if (Judge(CALL, caller)) {
					GiveBack(CALL, a_self);
					return Answer(a_this, a_vm, a_stackId, a_ret);
				}
				if constexpr (CALL.kind == Kind::kMoves && CALL.travels) {
					bool plan = false, friends = false;
					{
						const std::lock_guard l{ lock };
						plan = Planned(caller);
						friends = runs.Friends(caller.quest) || caller.form == sessionScene.load(std::memory_order_relaxed);
					}
					if (plan) {
						Rides::ScriptMoves(caller.quest, friends);
					}
				}
				if constexpr (LAYER) {
					bool friends = false;
					{
						const std::lock_guard l{ lock };
						friends = caller.quest != 0 && runs.Friends(caller.quest);
					}
					if (caller.quest != 0) {
						const auto was = Layers();
						const bool done = call();
						const auto is = Layers();
						const std::lock_guard l{ lock };
						for (std::size_t k = 0; k < (std::min)(was.size(), is.size()); ++k) {
							if (const Flags took{ was[k].user & ~is[k].user, was[k].other & ~is[k].other }; took.user || took.other) {
								if (friends) {
									bound.Take({ caller.quest, static_cast<std::uint32_t>(k), took.user, took.other });
								}
								if (planned) {
									takes.Took(caller.quest, { static_cast<std::uint32_t>(k), took.user, took.other, caller.root == StoryRules::Root::kScene ? caller.form : 0u });
								}
							}
						}
						return done;
					}
				}
				return call();
			}
		}

		// The game's two events of a stage's script (StoryRuns.h). CommonLibF4 has neither.
		struct ItemRunEvent
		{
			void*         callback;  // 00
			std::uint32_t quest;     // 08
			std::uint16_t stage;     // 0C
			std::uint8_t  item;      // 0E
		};
		static_assert(sizeof(ItemRunEvent) == 0x10);

		struct ItemDoneEvent
		{
			std::uint32_t quest;  // 00
			std::uint16_t stage;  // 04
			std::uint8_t  item;   // 06
		};
		static_assert(sizeof(ItemDoneEvent) == 0x08);

		// A stage of ours that moves begins: its script does, or it is told done with none begun (its conditions failed).
		void NoteOurs(const StoryRuns::Stage& a_stage)
		{
			if (!planned.load(std::memory_order_relaxed)) {
				return;
			}
			const auto now = Clock::now();
			{
				const std::lock_guard l{ lock };
				if (!moves || !moves(a_stage.quest, a_stage.stage) || runs.Running(a_stage) || runs.ForFriend(a_stage, now)) {
					return;
				}
			}
			const auto            playing = Playing(a_stage.quest).scenes;
			const std::lock_guard l{ lock };
			doer.Began(a_stage, now, playing);
			doing = doer.Any();
		}

		void Note(const StoryRuns::Entry& a_entry, bool a_began)
		{
			NoteOurs(a_entry.stage);
			const std::lock_guard l{ lock };
			if (a_began) {
				runs.Began(a_entry, Clock::now());
				return;
			}
			const bool ran = runs.Running(a_entry.stage);
			runs.Ended(a_entry, Clock::now());
			if (ran && runs.Stays(a_entry.stage)) {
				if (runs.Running(a_entry.stage)) {
					REX::INFO("StoryShare: entry {} of {:08X} stage {} is done, and another's script still runs, kept off our player", a_entry.index, a_entry.stage.quest, a_entry.stage.stage);
				} else {
					REX::INFO("StoryShare: the script of {:08X} stage {} came to its end, kept off our player until now", a_entry.stage.quest, a_entry.stage.stage);
				}
			}
		}

		class RunSink : public RE::BSTEventSink<ItemRunEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const ItemRunEvent& a_event, RE::BSTEventSource<ItemRunEvent>*) override
			{
				Note({ { a_event.quest, a_event.stage }, a_event.item }, true);
				return RE::BSEventNotifyControl::kContinue;
			}
		} runSink;

		class DoneSink : public RE::BSTEventSink<ItemDoneEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const ItemDoneEvent& a_event, RE::BSTEventSource<ItemDoneEvent>*) override
			{
				Note({ { a_event.quest, a_event.stage }, a_event.item }, false);
				return RE::BSEventNotifyControl::kContinue;
			}
		} doneSink;

		bool listening = false;

		void Listen()
		{
			if (std::exchange(listening, true)) {
				return;
			}
			static REL::Relocation<RE::BSTEventSource<ItemRunEvent>* (*)()>  runSource{ REL::ID{ 2201862 } };   // +532C20
			static REL::Relocation<RE::BSTEventSource<ItemDoneEvent>* (*)()> doneSource{ REL::ID{ 2201863 } };  // +532CF0
			doneSource()->RegisterSink(&doneSink);
			runSource()->RegisterSink(&runSink);
		}

		template <std::size_t... I>
		constexpr std::array<Marshall, CALLS> HooksOf(std::index_sequence<I...>)
		{
			return { &Dispatched<I>... };
		}
		const auto HOOKS = HooksOf(std::make_index_sequence<CALLS>{});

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

		RE::BSScript::IFunction* Find(const PlayerCalls::Call& a_native)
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

	std::optional<Stage> StageCalling(const RE::BSScript::StackFrame& a_frame)
	{
		const auto caller = CallerOf(a_frame);
		return caller.root == StoryRules::Root::kStage ? std::optional{ Stage{ caller.quest, caller.stage } } : std::nullopt;
	}

	std::string ScriptCalling(const RE::BSScript::StackFrame& a_frame)
	{
		const RE::BSScript::StackFrame* bottom = &a_frame;
		for (std::size_t depth = 0; bottom->previousFrame && depth < FRAMES; ++depth) {
			bottom = bottom->previousFrame;
		}
		const auto type = bottom->owningObjectType.get();
		const auto function = bottom->owningFunction.get();
		if (bottom->previousFrame || !type || !function || !type->GetName()) {
			return {};
		}
		return std::string{ type->GetName() } + "." + std::string{ Text(function->GetName()) };
	}

	std::uint32_t FormOf(const RE::BSScript::Variable& a_var) { return FormIdOf(a_var); }

	RE::BSScript::IFunction* FindNative(std::string_view a_type, std::string_view a_name) { return Find(PlayerCalls::Call{ a_type, a_name }); }

	StoryRules::Own::Place PlaceOf(const RE::PlayerCharacter* a_player)
	{
		StoryRules::Own::Place place{ 0, 0, a_player->data.location.x, a_player->data.location.y, a_player->data.location.z };
		if (const auto cell = a_player->GetParentCell()) {
			if (cell->IsInterior()) {
				place.cell = cell->GetFormID();
			} else if (const auto world = cell->worldSpace) {
				place.worldspace = world->GetFormID();
			}
		}
		return place;
	}

	void SetSessionScene(std::uint32_t a_scene) { sessionScene.store(a_scene, std::memory_order_relaxed); }

	// a_tries: as a save loads, when the scripts may not be linked yet. Nothing is said then, and the next look isn't put off.
	void Put(bool a_tries)
	{
		std::array<RE::BSScript::IFunction*, CALLS> functions{};
		for (std::size_t k = 0; k < CALLS; ++k) {
			functions[k] = Find(NativeAt(k));
			if (!functions[k] && Needed(k)) {
				if (a_tries) {
					return;
				}
				if ((watching.exchange(false) || !said) && listening) {
					said = true;
					const auto script = NativeAt(k).type, function = NativeAt(k).name;
					REX::WARN("StoryShare: {}.{} isn't there to watch; a mod story's stage caught up here moves the player as a live one", script, function);
				}
				return;
			}
		}
		// LetGo calls these two by what was read of them.
		if (*reinterpret_cast<std::uintptr_t*>(reinterpret_cast<std::uintptr_t>(functions[START]) + FUNCTION_AT) != QUEST_START.address() ||
			*reinterpret_cast<std::uintptr_t*>(reinterpret_cast<std::uintptr_t>(functions[SET_STAGE]) + FUNCTION_AT) != QUEST_SET_STAGE.address()) {
			if (!std::exchange(said, true)) {
				REX::WARN("StoryShare: Quest.Start isn't the game's own; the scripts of a mod story aren't watched");
			}
			return;
		}
		std::size_t made = 0;
		for (std::size_t k = 0; k < CALLS; ++k) {
			if (!functions[k]) {
				continue;  // no script that calls it is loaded yet
			}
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
				if (Needed(k)) {
					watching = false;  // another plugin's since: left to it
					return;
				}
				continue;
			}
			watch.function = functions[k];
			std::atomic_ref<std::uintptr_t*>{ slot }.store(&watch.vtable[1]);
			++made;
		}
		if (made) {
			REX::INFO("StoryShare: the scripts' moves, fades and control locks of the player are watched ({} more of {} natives)", made, CALLS);
		}
		watching = true;
	}

	void Look(bool a_tries)
	{
		Listen();
		Put(a_tries);
	}

	void Keep()
	{
		const auto now = Clock::now();
		if (now < nextLook && listening) {
			return;
		}
		nextLook = now + LOOK_EVERY;
		Look(false);
	}

	bool KeepStages()
	{
		if (const auto now = Clock::now(); now >= nextLook) {
			nextLook = now + LOOK_EVERY;
			Put(false);
		}
		return watching;
	}

	bool Active() { return active.load(); }

	bool Watching() { return watching.load() && listening; }

	void SetHere(const RE::TESQuest* a_quest, std::uint16_t a_stage, bool a_stays, bool a_moves, Clock::duration a_for)
	{
		const auto            playing = Playing(a_quest->GetFormID()).scenes;
		const std::lock_guard l{ lock };
		runs.Set({ a_quest->GetFormID(), a_stage }, a_stays, a_moves, a_for, Clock::now(), playing);
		active = true;
	}

	bool Running(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const std::lock_guard l{ lock };
		return runs.Running({ a_quest, a_stage });
	}

	bool Poll(Clock::duration a_played, const std::function<bool(std::uint32_t)>& a_waits)
	{
		const auto now = Clock::now();
		if (now >= nextScenes) {  // so that there is a last known one for each quest of the plan that runs, whenever it can't be read
			nextScenes = now + SCENES_EVERY;
			std::vector<std::uint32_t> all;
			{
				const std::lock_guard l{ lock };
				all = { quests.begin(), quests.end() };
			}
			for (const auto id : all) {
				if (const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id); quest && (quest->data.flags & 1) != 0) {
					Playing(id);
				}
			}
		}
		bool any = false;
		{
			const std::lock_guard l{ lock };
			any = takes.Any();
		}
		if (any) {
			const auto            layers = Layers();
			const std::lock_guard l{ lock };
			takes.Tidy(LetsOf(layers));
		}
		if (!active) {
			return false;
		}
		const auto                 player = RE::PlayerCharacter::GetSingleton();
		const bool                 inScene = player && player->GetCurrentScene();
		std::vector<std::uint32_t> wanted;
		{
			const std::lock_guard l{ lock };
			runs.Tidy(now);
			wanted = runs.WantsScenes();
		}
		for (const auto id : wanted) {
			const auto            playing = Playing(id);
			const std::lock_guard l{ lock };
			runs.Scenes(id, playing, now);
		}
		std::vector<StoryRuns::Bound::Layer> back;
		std::set<std::uint32_t>              holders;
		{
			const std::lock_guard l{ lock };
			holders = bound.Quests();
		}
		std::erase_if(holders, [](std::uint32_t q) {
			const auto playing = Playing(q);
			return playing.now && playing.scenes.empty();
		});  // left: those with a scene that plays, or may
		{
			const auto            layers = Layers();
			const std::lock_guard l{ lock };
			back = bound.Poll(
				a_played, inScene, [&](const StoryRuns::Bound::Layer& t) { return t.layer < layers.size() && ((t.user & ~layers[t.layer].user) || (t.other & ~layers[t.layer].other)); },
				[&](std::uint32_t q) { return runs.AnyRunning(q) || a_waits(q) || holders.contains(q); });
			active = runs.Active() || bound.Any();
		}
		for (const auto& t : back) {
			REX::WARN("StoryShare: a script of {:08X} took the player's controls (layer {}, {:X} and {:X}), and nothing has given them back in {} s of play; giving them back", t.quest, t.layer, t.user, t.other,
				StoryRuns::Bound::HOLDS.count());
			Enable(t.layer, t.user, t.other);
		}
		return !back.empty();
	}

	bool GiveBackOf(std::uint32_t a_quest, std::uint32_t a_scene)
	{
		{
			const std::lock_guard l{ lock };
			if (!takes.Any()) {
				return false;
			}
		}
		const auto                         layers = Layers();
		std::vector<SceneHang::Takes::Take> back;
		{
			const std::lock_guard l{ lock };
			back = takes.Of(a_quest, a_scene, LetsOf(layers));
		}
		for (const auto& t : back) {
			REX::INFO("StoryShare: the scene {:08X} of {:08X} took the player's controls (layer {}, {:X} and {:X}): giving them back", a_scene, a_quest, t.layer, t.user, t.other);
			Enable(t.layer, t.user, t.other);
		}
		return !back.empty();
	}

	std::vector<std::uint8_t> SaveRecord()
	{
		const std::lock_guard l{ lock };
		return StoryRuns::Pack(runs.Kept());
	}

	void LoadRecord(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve)
	{
		{
			const std::lock_guard l{ lock };
			for (const auto& [of, index] : StoryRuns::Unpack(a_version, a_bytes)) {
				if (const auto here = a_resolve(of.quest)) {
					runs.Restore({ { *here, of.stage }, index }, Clock::now());
					active = true;
				}
			}
		}
		// The scripts the save kept run again as the load ends (+10EB780, ID 2251320), before the first frame in the world: in a
		// game just started nothing would watch them yet, and their ends would go unheard.
		if (active) {
			Look(true);
		}
	}

	void RevertRecord()
	{
		const std::lock_guard l{ lock };
		runs.Clear();
		bound.Clear();
		takes.Clear();
		active = false;
		const std::lock_guard p{ playingLock };
		lastPlaying.Clear();
	}

	void SetPlan(std::vector<std::uint32_t> a_quests, std::function<bool(std::uint32_t, std::uint32_t)> a_stays, std::function<bool(std::uint32_t, std::uint16_t)> a_moves)
	{
		const std::lock_guard l{ lock };
		quests = { a_quests.begin(), a_quests.end() };
		planned = !quests.empty();
		stays = std::move(a_stays);
		moves = std::move(a_moves);
	}

	bool ReportsMove(std::uint32_t a_quest, std::uint16_t a_stage, Clock::duration a_waits)
	{
		if (!Watching()) {
			return false;  // a move couldn't be seen
		}
		const std::lock_guard l{ lock };
		return doer.Reports({ a_quest, a_stage }, a_waits);
	}

	std::vector<StageMoves::Doer::Told> PollMoves(Clock::duration a_played, bool a_dead, std::optional<StoryRules::Own::Place> a_at)
	{
		if (!doing) {
			return {};
		}
		std::vector<std::uint32_t> of;
		{
			const std::lock_guard l{ lock };
			of = doer.Quests();
		}
		std::map<std::uint32_t, StoryRuns::Playing> scenes;
		for (const auto id : of) {
			scenes[id] = Playing(id);
		}
		const std::lock_guard l{ lock };
		auto                  told = doer.Poll(
            a_played, a_dead, a_at, [](const StoryRuns::Stage& s) { return s.stage == StoryRuns::Book::ANY ? runs.RunningAny(s.quest) : runs.Running(s); },
            [&](std::uint32_t q) { return scenes[q]; });
		doing = doer.Any();
		return told;
	}

	std::vector<StageMoves::Doer::Told> LoadedMoves()
	{
		if (active) {
			Look(true);  // the scripts are linked anew: what the save left running is watched at once
		}
		nextLook = {};
		const std::lock_guard l{ lock };
		doing = false;
		return doer.Loaded();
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

	void SetHostsStages(std::span<const Protocol::StoryQuest> a_quests, bool a_otherHosts, bool a_checking)
	{
		const std::lock_guard l{ lock };
		hostsStages.Set(a_quests, a_otherHosts, a_checking);
	}

	void FriendStage(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		ChoiceAsk::FriendStage(a_quest, a_stage);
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
		quests.clear();
		planned = false;
		stays = nullptr;
		moves = nullptr;  // but not what our own stages are at (doer): a link that fails comes back, and the others still wait; nor the host's (hostsStages)
		seen.clear();
		takes.Clear();
	}
}
