#include "game/WorkshopParts.h"

#include "game/BaseScripts.h"
#include "game/LinkedTargets.h"
#include "game/Papyrus.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/SwitchLook.h"
#include "game/WorkshopSync.h"
#include "MainThread.h"
#include "Runtime.h"

// WorkshopSync's part for using what someone built: presses, open states and machines' animations. What it shares with the
// rest is in WorkshopParts.h.
namespace WorkshopSync
{
	// ---- Using what someone built (BuiltUse.h) --------------------------------------------------------------------------
	//
	// Our player's E on a copy reaches the copy's builder's game, which presses its own piece, and our own switches' and
	// built doors' open state reaches the others' copies. The game's own functions, read in 1.11.240's code:
	namespace Parts
	{
		// The switch test (+45B320): the base is an ACTI or a FURN whose keywords hold the form of the default object
		// ActivatorIsSwitch (the default object at +30FA9A0, ID 4797868; its form at +20, ID 4797869). The grid's own
		// readers ask it (+38D300 "breaks power", the propagation +3A6050, the event sink +37CE00).
		constexpr REL::ID IS_SWITCH{ 2198378 };
		// The open-close forms' activation handler (+304B40), what TESObjectACTI::Activate (+45B600, ID 2198384) calls
		// after its sound. With no 3D, or one without the Open/Close sequences, it toggles the open flag (the extra flag
		// bit 4) and, for a workshop item, sends TESOpenCloseEvent (+52DA30, ID 2201671) with the workbench's sink
		// (+37CE00, ID 2194871) recomputing the grid for a switch (task +C4C280, ID 2229304). With them, it plays them and
		// toggles the flag the same. Called with no activator, it runs no actor's part and no script's OnActivate.
		constexpr REL::ID OPEN_CLOSE_ACTIVATE{ 2192791 };
		// A press is taken from a friend standing at the piece (WorldSync's ACTIVATION_REACH): a report naming a piece far
		// away would use it on their say-so.
		constexpr float   PRESS_REACH = 1500.0f;
		constexpr std::size_t MAX_PRESSES_QUEUED = 64;
		constexpr auto    USE_TRACK_EVERY = std::chrono::seconds(5);
		constexpr std::uint32_t USE_LOG_MAX = 40;

		MachineShare::AnimReporter animReporter;  // what our machines' scripts last played on them (MachineShare.h)
		constexpr std::size_t      MAX_ANIMS_QUEUED = 512;
		std::mutex                                         animLock;
		std::vector<std::pair<std::uint32_t, std::string>> animInbox;  // scripts' PlayAnimation calls on runtime references (under animLock)
		std::uint32_t              animsSent = 0;
		std::uint32_t              animsReceived = 0;
		std::uint32_t              partsSent = 0;     // presses on a script's part of a copy, sent to its builder's game
		std::uint32_t              partsPressed = 0;  // friends' presses on a part of ours, pressed by their stand-in

		BuiltUse::Reporter usedReporter;  // our switches and built doors, their open state sent
		BuiltUse::Mirror   usedMirror;    // friends' ones, their copies set as their games have them
		SwitchLook::Mirror lookMirror;    // ... and their levers shown so

		void ForgetStatesOf(const Key& a_key) { WorkshopApply::ForgetStates(a_key, mirror, damageMirror, animMirror, usedMirror, lookMirror); }

		void ForgetPlayed(std::uint32_t a_id) { animReporter.Forget(a_id); }
		std::mutex                 pressLock;
		std::vector<std::uint32_t> pressInbox;  // our player's activations of runtime references, from the event's thread (under pressLock)
		Clock::time_point          nextUseTrack{};
		std::uint32_t              pressesSent = 0;      // presses on copies sent to their builder's game
		std::uint32_t              pressesLocal = 0;     // presses on a copy whose use is each player's own (a seat, a terminal) or shared elsewhere
		std::uint32_t              pressesUnread = 0;    // presses on a state piece's copy whose state couldn't be read: not sent
		std::uint32_t              replaysPressed = 0;   // friends' presses on our pieces pressed by their stand-in
		std::uint32_t              replaysToggled = 0;   // ...set to what their copy showed (through the game's handler)
		std::uint32_t              radiosSet = 0;        // ...of which on a built radio, its station set (SetRadioOn)
		std::uint32_t              replaysAlready = 0;   // ...that stood so already
		std::uint32_t              replaysRefused = 0;   // ...refused (no piece of ours, a use that isn't shared, too far, no stand-in)
		std::uint32_t              usedStatesSent = 0;
		std::uint32_t              usedStatesReceived = 0;
		std::uint32_t              usedLogged = 0;

		class UseWatcher :
			public RE::BSTEventSink<RE::TESActivateEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent& a_event, RE::BSTEventSource<RE::TESActivateEvent>*) override
			{
				const auto& target = a_event.objectActivated;
				const auto& by = a_event.actionRef;
				// The event is sent for every activation, before the game reads whether it's blocked (ActivateRef +5144B0 at
				// +0x42B, ID 2201147): FactsOf reads that.
				if (target && by && by->IsPlayerRef() && Protocol::IsRuntimeRef(target->GetFormID())) {
					std::scoped_lock l{ pressLock };
					if (pressInbox.size() < MAX_PRESSES_QUEUED) {
						pressInbox.push_back(target->GetFormID());
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		UseWatcher useWatcher;

		RE::BSTEventSink<RE::TESActivateEvent>* PressWatcher() { return &useWatcher; }

		BuiltUse::Form FormOf(const RE::TESForm& a_base)
		{
			switch (a_base.GetFormType()) {
			case RE::ENUM_FORM_ID::kACTI:
				return BuiltUse::Form::kActivator;
			case RE::ENUM_FORM_ID::kDOOR:
				return BuiltUse::Form::kDoor;
			case RE::ENUM_FORM_ID::kFURN:
				return BuiltUse::Form::kFurniture;
			case RE::ENUM_FORM_ID::kTERM:
				return BuiltUse::Form::kTerminal;
			case RE::ENUM_FORM_ID::kCONT:
				return BuiltUse::Form::kContainer;
			case RE::ENUM_FORM_ID::kLIGH:
				return BuiltUse::Form::kLight;
			case RE::ENUM_FORM_ID::kFLOR:
				return BuiltUse::Form::kFlora;
			case RE::ENUM_FORM_ID::kNPC_:
				return BuiltUse::Form::kActor;
			default:
				return BuiltUse::Form::kOther;
			}
		}

		bool IsSwitchBase(const RE::TESForm* a_base)
		{
			using is_switch_t = bool (*)(const RE::TESForm*);
			static REL::Relocation<is_switch_t> isSwitch{ IS_SWITCH };
			return a_base && isSwitch(a_base);
		}

		// What the game's data says of a reference (a copy's base is its piece's). a_presser false skips Facts::forPresser, which
		// reads the base's scripts, for a caller that asks only ReportsState.
		BuiltUse::Facts FactsOf(RE::TESObjectREFR& a_ref, bool a_presser = true)
		{
			BuiltUse::Facts facts;
			const auto      base = a_ref.GetObjectReference();
			if (!base) {
				return facts;
			}
			facts.form = FormOf(*base);
			facts.isSwitch = IsSwitchBase(base);
			facts.blocked = ActivationBlocked(&a_ref);
			facts.workbench = IsWorkbenchAnchor(&a_ref);
			if (facts.form == BuiltUse::Form::kActivator && a_presser) {
				// The engine's activator press (TESObjectACTI::Activate, +45B600, ID 2198384) has the base's water type act
				// on the presser (its vtable slot 0x40 with the activator, a drink). Its other parts, the activate sound,
				// the open-close handler (+304B40) and the radio toggle (flag 0x10), act on the piece. The base's scripts
				// are read as the VM binds them (BaseScripts), and a script that may act on the presser makes the press
				// each player's own.
				const auto acti = base->As<RE::TESObjectACTI>();
				const bool water = acti && acti->waterForm != nullptr;
				const auto names = BaseScripts::Of(base);
				facts.forPresser = BuiltUse::ForPresser(water, names ? *names : std::vector<std::string>{});
			}
			return facts;
		}

		std::optional<bool> OpenOf(const RE::TESObjectREFR& a_ref)
		{
			return BuiltUse::IsOpen(static_cast<std::uint32_t>(std::to_underlying(RE::BGSOpenCloseForm::GetOpenState(&a_ref))));
		}

		void OpenCloseActivate(RE::TESObjectREFR& a_ref)
		{
			using activate_t = void (*)(RE::TESObjectREFR*, RE::TESObjectREFR*);
			static REL::Relocation<activate_t> activate{ OPEN_CLOSE_ACTIVATE };
			activate(&a_ref, nullptr);
		}

		// A built workshop radio of ours after a friend's press (a_replay, a_want), as BuiltUse::RadioOnAfter says. Its bookkeeping
		// script's RADIO_ON is set, and its WorkshopParent's own UpdateRadioObject(self) queued to start or stop the station, as
		// WorkshopObjectScript.OnActivate does for the player. Only a piece whose bound bookkeeping script has a WorkshopParent
		// whose WorkshopRadioObject keyword is on the base, as the script itself tests (HasKeyword). The keyword is matched by
		// its VM handle, as the script's property holds it. What RADIO_ON was set to, or none for no such radio, no script for
		// it in the VM, or a press that changed nothing.
		std::optional<bool> SetRadioOn(RE::TESObjectREFR& a_ref, BuiltUse::Replay a_replay, Protocol::BuiltWant a_want)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			const auto base = a_ref.GetObjectReference();
			const auto keywords = base ? base->As<RE::BGSKeywordForm>() : nullptr;
			if (!vm || !keywords) {
				return std::nullopt;
			}
			// The bound bookkeeping script by its own name, as the VM's ForEachBoundObject visits the piece's scripts
			// (FindBoundObject misses workshop scripts, see the dev command scriptvars). A script extending it is left be: it
			// may press its radio its own way (the Nuka-World raider transmitter does, for anyone).
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), &a_ref);
			RE::BSTSmartPointer<RE::BSScript::Object>                                                 self;
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto  type = a_object ? a_object->type.get() : nullptr;
				const char* name = type ? type->GetName() : nullptr;
				if (name && ScriptNames::Same(name, BuiltUse::RADIO_SCRIPT)) {
					self = RE::BSTSmartPointer<RE::BSScript::Object>{ a_object };
					return Papyrus::BOUND_DONE;
				}
				return Papyrus::BOUND_NEXT;
			} };
			if (handle == handles.EmptyHandle()) {
				return std::nullopt;
			}
			vm->ForEachBoundObject(handle, visit);
			const auto radioOn = self ? Papyrus::Variable(*self, BuiltUse::RADIO_ON) : nullptr;
			const auto parentVar = self ? Papyrus::Variable(*self, BuiltUse::RADIO_PARENT) : nullptr;
			if (!radioOn || !radioOn->is<bool>() || !parentVar || !parentVar->is<RE::BSScript::Object>()) {
				return std::nullopt;
			}
			const auto parent = RE::BSScript::get<RE::BSScript::Object>(*parentVar);
			const auto keywordVar = parent ? Papyrus::Variable(*parent, BuiltUse::RADIO_KEYWORD) : nullptr;
			const auto keyword = keywordVar && keywordVar->is<RE::BSScript::Object>() ? RE::BSScript::get<RE::BSScript::Object>(*keywordVar) : nullptr;
			if (!keyword) {
				return std::nullopt;
			}
			bool        radio = false;
			keywords->ForEachKeyword([&](RE::BGSKeyword* a_keyword) {
				radio = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::BGSKeyword>(), a_keyword) == keyword->handle;
				return radio ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
			});
			if (!radio) {
				return std::nullopt;
			}
			const auto on = BuiltUse::RadioOnAfter(a_replay, a_want, RE::BSScript::get<bool>(*radioOn));
			if (!on) {
				return std::nullopt;
			}
			*radioOn = *on;
			const bool queued = Papyrus::CallOn(parent, BuiltUse::RADIO_UPDATE, [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 1 };
				a_out[0] = self;
			});
			if (!queued) {
				REX::WARN("WorkshopSync: our radio {:08X}: {} set, but its {} could not be queued", a_ref.GetFormID(), BuiltUse::RADIO_ON, BuiltUse::RADIO_UPDATE);
			}
			return on;
		}

		bool UseLogDue()
		{
			if (usedLogged >= USE_LOG_MAX) {
				return false;
			}
			++usedLogged;
			return true;
		}

		// The reference a script linked a_ref to with SetLinkedRef and no keyword, if a_ref is a part its script placed: made
		// at runtime, an activator, no workshop item. (An elevator's button is linked so to its car.)
		RE::TESObjectREFR* PieceOfPart(RE::TESObjectREFR& a_ref)
		{
			const auto base = a_ref.GetObjectReference();
			if (!Protocol::IsRuntimeRef(a_ref.GetFormID()) || !base || !base->Is(RE::ENUM_FORM_ID::kACTI) || BenchOf(a_ref) || a_ref.IsDeleted()) {
				return nullptr;
			}
			const auto piece = LinkedTargets::Linked(a_ref, nullptr);
			return piece && piece != &a_ref && Protocol::IsRuntimeRef(piece->GetFormID()) ? piece : nullptr;
		}

		// A part a friend may press in our game: its press acts on the machine alone (BaseScriptRules::WORLD_ONLY).
		bool PartShared(RE::TESObjectREFR& a_part)
		{
			return BuiltUse::UseOf(FactsOf(a_part)) == BuiltUse::Use::kPress;
		}

		// The main thread, after our player's press on a part of our copy a_copy was kept from the copy's scripts: sent to the
		// builder's game. If the copy went in between, or its power did, the press does nothing, as the builder's game would
		// refuse it: the player presses again.
		void SendPartPress(std::uint32_t a_part, std::uint32_t a_base, std::uint32_t a_copy, const Key& a_key)
		{
			const bool still = KeyOfCopy(a_copy) == a_key && mirror.Wanted(a_key).value_or(false);
			if (still) {
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::Activation{ 0, a_key.second, a_key.first, Protocol::BuiltWant::kPart, a_base }, Protocol::MessageType::kReportActivation), 0 })) {
					++partsSent;
				}
			}
			if (UseLogDue()) {
				REX::INFO("WorkshopSync: our player pressed {:08X} (base {:08X}), a part of our copy of {:08X}'s {:08X}: {}", a_part, a_base, a_key.first, a_key.second,
					still ? "sent to its builder's game" : "it is gone or without power by now, nothing sent");
			}
		}

		// TakePress's engine: on the thread the engine activates on, with the part held by it. Only ids go to the main thread.
		struct PartPressEngine
		{
			std::uint32_t PieceOf(RE::TESObjectREFR& a_part)
			{
				const auto piece = PieceOfPart(a_part);
				return piece ? piece->GetFormID() : 0;
			}
			bool Shared(RE::TESObjectREFR& a_part) { return PartShared(a_part); }
			void Ask(RE::TESObjectREFR& a_part, std::uint32_t a_copy, const Key& a_key)
			{
				MainThread::Post([part = a_part.GetFormID(), base = a_part.GetObjectReference()->GetFormID(), a_copy, a_key] { SendPartPress(part, base, a_copy, a_key); });
			}
		};

		// Our player pressed a_part. If its piece is a copy its builder's game says is powered, the press goes to that game,
		// and the copy's own scripts don't hear it: they would find the copy unpowered (IsPowered, MachineShare.h) and say the
		// machine needs power. An unpowered one is left to them: what they say is right. On whatever thread the engine
		// activates (a real press isn't on the main one), so the copy and its power are read as published (CopyParts::Pressable).
		bool TakesPartPress(RE::TESObjectREFR& a_part)
		{
			PartPressEngine engine;
			return CopyParts::TakePress(engine, pressable, a_part);
		}

		// The part of our own piece with that base nearest a_from, or none.
		RE::NiPointer<RE::TESObjectREFR> PartOf(RE::TESObjectREFR& a_piece, std::uint32_t a_base, const RE::NiPoint3& a_from)
		{
			RE::NiPointer<RE::TESObjectREFR> best;
			CopyPartsEngine                  engine;
			for (const auto& ref : engine.Of(a_piece)) {
				if (ref->IsDisabled() || BaseIdOf(*ref) != a_base) {
					continue;
				}
				if (!best || ref->data.location.GetDistance(a_from) < best->data.location.GetDistance(a_from)) {
					best = ref;
				}
			}
			return best;
		}

		// Our player's presses on copies, sent to their builder's game.
		void SendPresses(Clock::time_point a_now)
		{
			std::vector<std::uint32_t> presses;
			{
				std::scoped_lock l{ pressLock };
				presses.swap(pressInbox);
			}
			for (const auto id : presses) {
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
				if (!ref) {
					continue;
				}
				const auto key = KeyOfCopy(id);
				const auto facts = FactsOf(*ref);
				if (!key) {
					// One of ours (our own game uses it), or nobody's: a state piece of ours is told to the others at the next poll.
					if (BuiltUse::ReportsState(facts) && OwnPiece(*ref)) {
						usedReporter.Track(id);
					}
					continue;
				}
				const auto use = BuiltUse::UseOf(facts);
				const auto want = BuiltUse::WantOf(use, OpenOf(*ref));
				if (!want) {
					++(use == BuiltUse::Use::kState ? pressesUnread : pressesLocal);
					continue;
				}
				const Protocol::Activation press{ 0, key->second, key->first, *want };
				{
					std::scoped_lock l{ outLock };
					if (!outgoing.Push({ Protocol::Encode(press, Protocol::MessageType::kReportActivation), 0 })) {
						continue;
					}
				}
				if (use == BuiltUse::Use::kState) {
					usedMirror.Pressed(*key, a_now);
				}
				++pressesSent;
				if (UseLogDue()) {
					REX::INFO("WorkshopSync: our player pressed {:08X}, a copy of {:08X}'s {:08X} ({}, want {}): sent to its builder's game", id, key->first, key->second,
						BuiltUse::NameOf(use), static_cast<int>(*want));
				}
			}
		}

		// Our switches and built doors, from the workshop items each workbench lists.
		void TrackOwnUsed()
		{
			for (const auto bench : PowerBenches()) {
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				std::vector<std::uint32_t> ids;
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.REFR.get();
					if (ref && child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && Protocol::IsRuntimeRef(ref->GetFormID()) && !usedReporter.Tracks(ref->GetFormID())) {
						ids.push_back(ref->GetFormID());
					}
				}
				for (const auto id : ids) {
					if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(id) }; ref && OwnPiece(*ref) && BuiltUse::ReportsState(FactsOf(*ref, false))) {
						usedReporter.Track(id);
					}
				}
			}
		}

		struct UsedReporterEngine
		{
			std::optional<bool> Open(std::uint32_t a_id)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref || !OwnPiece(*ref) || !BuiltUse::ReportsState(FactsOf(*ref, false))) {
					return std::nullopt;
				}
				return OpenOf(*ref);
			}
		};

		struct UsedMirrorEngine
		{
			RE::NiPointer<RE::TESObjectREFR> CopyOf(const BuiltUse::Key& a_key)
			{
				const auto it = copies.find(a_key);
				auto       ref = it != copies.end() ? Live(it->second) : RE::NiPointer<RE::TESObjectREFR>{};
				if (!ref || !IsCopy(ref.get()) || ref->IsDisabled() || !ref->Get3D() || !ref->GetParentCell() || !ref->GetParentCell()->IsAttached()) {
					return {};
				}
				return ref;
			}

			std::optional<bool> Open(const BuiltUse::Key& a_key)
			{
				const auto ref = CopyOf(a_key);
				return ref ? OpenOf(*ref) : std::nullopt;
			}

			// Plays its 3D's Open or Close sequence if it has them and sets its flag, and sends no event: no grid moves (+305A90,
			// ID 2192798). A copy's graph is told nothing by it: LookMirrorEngine does that.
			bool SetOpen(const BuiltUse::Key& a_key, bool a_open)
			{
				const auto ref = CopyOf(a_key);
				if (!ref) {
					return false;
				}
				RE::BGSOpenCloseForm::SetOpenState(ref.get(), a_open, false);
				return true;
			}
		};

		struct LookMirrorEngine
		{
			// None for a machine whose own animations come from its builder's game (animMirror: a switch that turns itself on and
			// off is shown by them), nor for a piece linked to a workbench, which the game tells itself.
			std::uintptr_t Graph(const BuiltUse::Key& a_key)
			{
				const auto ref = UsedMirrorEngine{}.CopyOf(a_key);
				return ref && animMirror.WantOf(a_key).empty() && LinkedTargets::IdUnder(*ref, WORKSHOP_ITEM_KEYWORD) == 0 ? LoadedGraph(*ref) : 0;
			}

			std::optional<bool> Open(const BuiltUse::Key& a_key) { return UsedMirrorEngine{}.Open(a_key); }

			bool PowerAwaited(const BuiltUse::Key& a_key) { return mirror.Wanted(a_key).has_value(); }

			WorkshopPower::Told Power(const BuiltUse::Key& a_key, std::uintptr_t a_graph)
			{
				const auto ref = UsedMirrorEngine{}.CopyOf(a_key);
				return ref ? graphsTold.Of(ref->GetFormID(), a_graph) : WorkshopPower::Told::kNothing;
			}

			bool Tell(const BuiltUse::Key& a_key, std::string_view a_event)
			{
				const auto ref = UsedMirrorEngine{}.CopyOf(a_key);
				const bool took = ref && ref->NotifyAnimationGraphImpl(RE::BSFixedString{ a_event.data() });  // a literal (SwitchLook::EventsFor)
				if (UseLogDue()) {
					REX::INFO("WorkshopSync: friend's switch or door {:08X}/{:08X} given \"{}\" here: {}", a_key.first, a_key.second, a_event, took ? "took" : "not taken");
				}
				return took;
			}
		};

		// Papyrus's ObjectReference.PlayAnimation and PlayAnimationAndWait: each sends its event to the reference's animation
		// graph (+115A6D0, ID 2253502, and +115A880, ID 2253503: IAnimationGraphManagerHolder's notify, slot 1 of the holder
		// at +0x48). A script's way to run a machine, and nothing else tells what was played. Watched as Disable is above: the
		// native's own vtable pointer set to a copy of its vtable with our MarshallAndDispatch, which notes the call and passes
		// it on. The call may come on a script thread, so it is only noted.
		constexpr std::array<std::string_view, 2>     PLAY_NAMES{ "PlayAnimation", "PlayAnimationAndWait" };
		std::array<ScriptDisableWatch, PLAY_NAMES.size()> playWatches;
		bool                                          playWatchTried = false;

		template <std::size_t I>
		bool PlayAnimationHook(const RE::BSScript::NF_util::NativeFunctionBase* a_this, RE::BSScript::Variable& a_self, RE::BSScript::Internal::VirtualMachine& a_vm,
			std::uint32_t a_stackID, RE::BSScript::Variable& a_ret, const RE::BSScript::StackFrame& a_frame)
		{
			const auto self = static_cast<RE::TESObjectREFR*>(ScriptForm(a_self, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>()));
			if (self && Protocol::IsRuntimeRef(self->GetFormID()) && a_frame.size > 0) {
				const auto& arg = a_frame.GetStackFrameVariable(0, a_frame.GetPageForFrame());
				if (arg.is<RE::BSFixedString>()) {
					const auto name = RE::BSScript::get<RE::BSFixedString>(arg);
					if (const auto text = name.c_str(); text && Protocol::IsBuiltAnimName(text)) {
						std::scoped_lock l{ animLock };
						if (animInbox.size() < MAX_ANIMS_QUEUED) {
							animInbox.emplace_back(self->GetFormID(), text);
						}
					}
				}
			}
			return playWatches[I].original(a_this, a_self, a_vm, a_stackID, a_ret, a_frame);
		}

		constexpr std::array<MarshallFn, PLAY_NAMES.size()> PLAY_HOOKS{ &PlayAnimationHook<0>, &PlayAnimationHook<1> };

		// Main thread, once the game's scripts are loaded. A native another plugin bound anew is simply not heard.
		void WatchPlayAnimation()
		{
			if (playWatchTried) {
				return;
			}
			playWatchTried = true;
			const auto type = LinkedReferenceType();
			std::array<RE::BSScript::IFunction*, PLAY_NAMES.size()> natives{};
			for (std::size_t i = 0; i < natives.size(); ++i) {
				natives[i] = type ? NativeOf(*type, PLAY_NAMES[i]) : nullptr;
				if (!natives[i]) {
					REX::WARN("WorkshopSync: ObjectReference's native {} not found; a built machine's animations aren't shown in friends' games", PLAY_NAMES[i]);
					return;
				}
			}
			for (std::size_t i = 0; i < natives.size(); ++i) {
				auto&      watch = playWatches[i];
				auto&      vptrSlot = *reinterpret_cast<std::uintptr_t**>(natives[i]);
				const auto vptr = std::atomic_ref<std::uintptr_t*>{ vptrSlot }.load();
				watch.vtable[0] = vptr[-1];
				std::memcpy(&watch.vtable[1], vptr, sizeof(std::uintptr_t) * NATIVE_VTABLE_SLOTS);
				watch.original = reinterpret_cast<MarshallFn>(vptr[MARSHALL_SLOT]);
				watch.vtable[1 + MARSHALL_SLOT] = reinterpret_cast<std::uintptr_t>(PLAY_HOOKS[i]);
				watch.function = natives[i];
				std::atomic_ref<std::uintptr_t*>{ vptrSlot }.store(&watch.vtable[1]);
			}
			REX::INFO("WorkshopSync: Papyrus ObjectReference.PlayAnimation and PlayAnimationAndWait watched: a built machine's animations go to its copies");
		}

		struct AnimMirrorEngine
		{
			std::uintptr_t Graph(const BuiltUse::Key& a_key)
			{
				const auto ref = UsedMirrorEngine{}.CopyOf(a_key);
				return ref ? LoadedGraph(*ref) : 0;
			}

			bool Play(const BuiltUse::Key& a_key, const std::string& a_event)
			{
				const auto ref = UsedMirrorEngine{}.CopyOf(a_key);
				const bool took = ref && ref->NotifyAnimationGraphImpl(RE::BSFixedString{ a_event.c_str() });
				if (UseLogDue()) {
					REX::INFO("WorkshopSync: friend's machine {:08X}/{:08X} given \"{}\" here: {}", a_key.first, a_key.second, a_event, took ? "took" : "not taken");
				}
				return took;
			}
		};

		// Our machines' animations out, and friends' onto their copies.
		void MachineFrame(Clock::time_point a_now)
		{
			WatchPlayAnimation();
			std::vector<std::pair<std::uint32_t, std::string>> played;
			{
				std::scoped_lock l{ animLock };
				played.swap(animInbox);
			}
			const auto ours = [](std::uint32_t a_id) {
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				return ref && OwnPiece(*ref) && MachineShare::SharesAnimation(FactsOf(*ref));
			};
			for (const auto& [id, event] : played) {
				if (ours(id)) {
					animReporter.Played(id, event);
				}
			}
			for (auto& chunk : MachineShare::Chunks(animReporter.Poll(a_now, ours))) {
				const auto       count = chunk.size();
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::BuiltAnims{ 0, std::move(chunk) }, Protocol::MessageType::kReportBuiltAnims), 0 })) {
					animsSent += static_cast<std::uint32_t>(count);
				}
			}
			AnimMirrorEngine mirrorEngine;
			animMirror.Refresh(mirrorEngine, a_now);
		}

		// The copies made or found since, whose script waits for its cell to attach (CopyParts).
		struct CopyPartsGiver
		{
			CopyParts::Facts Of(std::uint32_t a_copy)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_copy) };
				return ref && IsCopy(ref.get()) ? CopyParts::FactsOf(ref.get()) : CopyParts::Facts{};
			}
			bool Give(std::uint32_t a_copy, std::uint32_t a_token)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_copy) };
				if (!ref || !CopyParts::Give(*ref, [a_copy, a_token] {
						copyParts.Ran(a_copy, a_token);
						REX::INFO("WorkshopSync: the script of our copy {:08X} has placed its parts", a_copy);
					})) {
					return false;
				}
				++copyPartsGiven;
				return true;
			}
		};

		void BuiltUseFrame(Clock::time_point a_now)
		{
			SendPresses(a_now);
			if (pressable.Due(a_now)) {
				std::unordered_map<std::uint32_t, Key> powered;
				for (const auto& [key, copy] : copies) {
					if (copy.id != 0 && mirror.Wanted(key).value_or(false)) {
						powered.emplace(copy.id, key);
					}
				}
				pressable.Publish(std::move(powered));
			}
			CopyPartsGiver giver;
			copyParts.Look(giver, a_now);
			MachineFrame(a_now);
			if (a_now >= nextUseTrack) {
				nextUseTrack = a_now + USE_TRACK_EVERY;
				TrackOwnUsed();
			}
			UsedReporterEngine reporterEngine;
			for (auto& chunk : BuiltUse::Chunks(usedReporter.Poll(reporterEngine, a_now))) {
				const auto count = chunk.size();
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::BuiltStates{ 0, std::move(chunk) }, Protocol::MessageType::kReportBuiltStates), 0 })) {
					usedStatesSent += static_cast<std::uint32_t>(count);
				}
			}
			UsedMirrorEngine mirrorEngine;
			usedMirror.Refresh(mirrorEngine, a_now);
			LookMirrorEngine lookEngine;
			lookMirror.Refresh(lookEngine, a_now);
		}
	}

	namespace Parts
	{
		// A friend's press on a part of our machine (an elevator's button): the part of ours with that base, pressed by their
		// stand-in, so the machine's own scripts run it here. An unpowered machine is refused: its scripts would only tell our
		// player it needs power.
		template <class Refuse>
		void ApplyPartPress(const Protocol::Activation& a_press, RE::TESObjectREFR& a_piece, Refuse&& a_refuse)
		{
			using powered_t = bool (*)(RE::TESObjectREFR&);
			static REL::Relocation<powered_t> isPowered{ IS_POWERED };
			const auto senderAt = RemotePlayers::PositionIn(a_press.playerId, a_piece.GetParentCell());
			if (!senderAt || senderAt->GetDistance(a_piece.data.location) > PRESS_REACH) {
				a_refuse("the presser isn't at it");
				return;
			}
			const auto part = PartOf(a_piece, a_press.part, *senderAt);
			if (!part || !PartShared(*part)) {
				a_refuse(std::format("it has no part {:08X} a friend may press", a_press.part));
				return;
			}
			if (!isPowered(a_piece)) {
				a_refuse("it has no power");
				return;
			}
			const RE::NiPointer<RE::Actor> standIn{ SaveGuard::LookUp<RE::Actor>(RemotePlayers::ActorIdOf(a_press.playerId)) };
			if (!standIn || standIn->IsDeleted() || !standIn->Get3D() || !standIn->GetParentCell() || !part->Get3D()) {
				a_refuse("no stand-in of theirs at it");
				return;
			}
			part->ActivateRef(standIn.get(), nullptr, 0, false, false, false);
			++partsPressed;
			if (UseLogDue()) {
				REX::INFO("WorkshopSync: player {}'s press on part {:08X} (base {:08X}) of our {:08X}: pressed by their stand-in", a_press.playerId, part->GetFormID(), a_press.part,
					a_press.refId);
			}
		}
	}

	void ApplyBuiltAnims(const Protocol::BuiltAnims& a_anims)
	{
		for (const auto& entry : a_anims.entries) {
			animMirror.Set(a_anims.playerId, entry);
		}
		animsReceived += static_cast<std::uint32_t>(a_anims.entries.size());
	}

	void ApplyBuiltPress(const Protocol::Activation& a_press)
	{
		MainThread::Assert("WorkshopSync::ApplyBuiltPress");
		const auto refuse = [&](std::string_view a_why) {
			++replaysRefused;
			if (UseLogDue()) {
				REX::INFO("WorkshopSync: player {}'s press on our {:08X} refused: {}", a_press.playerId, a_press.refId, a_why);
			}
		};
		const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_press.refId) };
		if (a_press.builder == Protocol::BUILT_ELSEWHERE || !ref || !OwnPiece(*ref)) {
			refuse("no piece we built at a workbench");
			return;
		}
		if (a_press.want == Protocol::BuiltWant::kPart) {
			ApplyPartPress(a_press, *ref, refuse);
			return;
		}
		const auto facts = FactsOf(*ref);
		const auto use = BuiltUse::UseOf(facts);
		const auto open = OpenOf(*ref);
		const auto replay = BuiltUse::Decide(use, a_press.want, open);
		if (BuiltUse::ReportsState(facts)) {
			// Whatever comes of it, the presser's copy hears how ours stands at the next poll.
			usedReporter.Track(a_press.refId);
			usedReporter.Resend(a_press.refId);
		}
		if (replay == BuiltUse::Replay::kRefuse) {
			refuse(std::format("its use is {} and the press asks for {}", BuiltUse::NameOf(use), static_cast<int>(a_press.want)));
			return;
		}
		if (replay == BuiltUse::Replay::kAlready) {
			++replaysAlready;
			return;
		}
		const auto senderAt = RemotePlayers::PositionIn(a_press.playerId, ref->GetParentCell());
		if (!senderAt || senderAt->GetDistance(ref->data.location) > PRESS_REACH) {
			refuse("the presser isn't at it");
			return;
		}
		// Their stand-in presses it, never our player: a script acts on whoever pressed it.
		const RE::NiPointer<RE::Actor> standIn{ SaveGuard::LookUp<RE::Actor>(RemotePlayers::ActorIdOf(a_press.playerId)) };
		const bool standInHere = standIn && !standIn->IsDeleted() && standIn->Get3D() && standIn->GetParentCell() && ref->Get3D();
		if (replay == BuiltUse::Replay::kPress) {
			if (!standInHere) {
				refuse("no stand-in of theirs at it");
				return;
			}
			ref->ActivateRef(standIn.get(), nullptr, 0, false, false, false);
			++replaysPressed;
		} else {
			// A state piece: the stand-in's press where it stands at it (the game's whole activation), else the game's own
			// handler alone, which needs no 3D and runs no script. Either toggles it, and the grid follows.
			if (standInHere) {
				ref->ActivateRef(standIn.get(), nullptr, 0, false, false, false);
			} else {
				OpenCloseActivate(*ref);
			}
			++replaysToggled;
		}
		// Neither the stand-in's press nor the handler runs the bookkeeping script's radio part, which is the player's
		// alone, so a built radio is set here.
		if (const auto on = SetRadioOn(*ref, replay, a_press.want)) {
			++radiosSet;
			if (UseLogDue()) {
				REX::INFO("WorkshopSync: player {}'s press on our radio {:08X}, its station set {}", a_press.playerId, a_press.refId, *on ? "on" : "off");
			}
		}
		if (UseLogDue()) {
			const auto after = OpenOf(*ref);
			REX::INFO("WorkshopSync: player {}'s press on our {:08X} ({}) {}, open {} -> {}", a_press.playerId, a_press.refId, BuiltUse::NameOf(use),
				replay == BuiltUse::Replay::kPress ? "pressed by their stand-in" : standInHere ? "set by their stand-in's press" : "set by the game's handler",
				open ? (*open ? "yes" : "no") : "?", after ? (*after ? "yes" : "no") : "?");
		}
	}

	void ApplyBuiltStates(const Protocol::BuiltStates& a_states)
	{
		for (const auto& entry : a_states.entries) {
			usedMirror.Set(a_states.playerId, entry);
			lookMirror.Track({ a_states.playerId, entry.refId });
		}
		usedStatesReceived += static_cast<std::uint32_t>(a_states.entries.size());
	}

	std::string DescribeBuiltUse()
	{
		return std::format("builtUse: presses sent={} local={} unread={} | friends' presses pressed={} set={} radios={} already={} refused={} | states tracked={} sent={} received={} "
						   "mirrored={} set={} dropped={} levers={} refused={}",
			pressesSent, pressesLocal, pressesUnread, replaysPressed, replaysToggled, radiosSet, replaysAlready, replaysRefused, usedReporter.Size(), usedStatesSent, usedStatesReceived,
			usedMirror.Size(), usedMirror.SetTotal(), usedMirror.Dropped(), lookMirror.Told(), lookMirror.Refused()) +
		       std::format(" | machines: anims tracked={} sent={} received={} mirrored={} played={} refused={} parts sent={} pressed={} copies' placed={} gone={}", animReporter.Size(), animsSent, animsReceived,
				   animMirror.Size(), animMirror.Played(), animMirror.Refused(), partsSent, partsPressed, copyPartsGiven, copyPartsGone);
	}

	std::string DescribeBuiltUseOf(RE::TESObjectREFR* a_ref)
	{
		if (!a_ref) {
			return "error: no such reference";
		}
		const auto facts = FactsOf(*a_ref);
		const auto open = OpenOf(*a_ref);
		auto       out = std::format("{:08X}: use={} switch={} presser={} blocked={} open={}", a_ref->GetFormID(), BuiltUse::NameOf(BuiltUse::UseOf(facts)), facts.isSwitch, facts.forPresser,
				  facts.blocked, open ? (*open ? "yes" : "no") : "none");
		if (const auto key = KeyOfCopy(a_ref->GetFormID())) {
			const auto want = usedMirror.WantOf(*key);
			const auto power = mirror.Wanted(*key);
			out += std::format(" copy of {:08X}'s {:08X} wantOpen={} wantPowered={}", key->first, key->second, want ? (*want ? "yes" : "no") : "none",
				power ? (*power ? "yes" : "no") : "none");
			out += std::format(" anim=\"{}\"", animMirror.WantOf(*key));
			const auto shows = lookMirror.Shows(*key);
			out += std::format(" lever={}", !shows ? "untold" : *shows ? "shown" : "refused");
			CopyPartsEngine engine;
			out += " parts=[";
			for (const auto& part : engine.Of(*a_ref)) {
				const auto at = part->data.location - a_ref->data.location;  // from the piece
				out += std::format(" {:08X}:{:08X}@{:.0f},{:.0f},{:.0f}", part->GetFormID(), BaseIdOf(*part), at.x, at.y, at.z);
			}
			out += " ]";
		} else if (OwnPiece(*a_ref)) {
			using powered_t = bool (*)(RE::TESObjectREFR&);
			static REL::Relocation<powered_t> isPowered{ IS_POWERED };
			out += std::format(" ours tracked={} powered={}", usedReporter.Tracks(a_ref->GetFormID()), isPowered(*a_ref));
		}
		return out;
	}

	// Our copy of a piece of anyone's (its builder's reference ID), for the rig: the friend's game presses it.
	std::string FindCopyForDev(std::uint32_t a_theirRef)
	{
		for (const auto& [key, copy] : copies) {
			if (key.second == a_theirRef) {
				return std::format("copy={:08X} builder={:08X}", copy.id, key.first);
			}
		}
		return "error: no copy of that piece here";
	}
}
