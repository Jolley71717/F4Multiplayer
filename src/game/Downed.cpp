#include "game/Downed.h"
#include "Runtime.h"

#include "Config.h"
#include "game/AutoSave.h"
#include "game/AutoSaveRules.h"
#include "game/ConsoleQueue.h"
#include "game/CrawlPose.h"
#include "game/DownRules.h"
#include "game/Equipment.h"
#include "game/GameStop.h"
#include "game/Hotkeys.h"
#include "game/Hud.h"
#include "game/OpenMenus.h"
#include "game/RemotePlayers.h"
#include "game/Rides.h"
#include "game/SafeSpots.h"
#include "game/InputLayers.h"
#include "game/HookChain.h"
#include "game/UiKeyNames.h"
#include "game/WorldSync.h"
#include "Text.h"

#include <array>
#include <atomic>
#include <cstring>
#include <format>
#include <mutex>
#include <string>

namespace Downed
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using BoolFlag = RE::Actor::BOOL_FLAGS;

		constexpr auto  GIVE_UP_HOLD = 1s;
		constexpr std::uint32_t DEFAULT_GIVE_UP_KEY = 0x76;  // F7, when the teleport key is off

		std::atomic<bool> essential{ false };  // we made the player's character essential (atomic: the condition hook reads it on any thread)
		DownRules::MarksHeld marksHeld;              // another's marks, off the player's form while ours stands in for them (TakeMarks)
		bool                 stayDownOurs = false;   // the stay-down flag is on by us (SetStayDown)
		std::uint32_t        recoveriesBack = 0;     // it was on by somebody else, and was turned off
		bool                 enabledLast = false;    // the last frame's: friends here and revive on
		DownRules::Self   self;
		// self.HoldsSaves() as of its last change, for the save gate (AutoSave), which the engine's SaveGame asks on its own
		// thread: set after every change of self's phase (Frame, ApplyRevive, OnGameLoaded).
		std::atomic<bool> holdsSaves{ false };
		DownRules::Helper helper;

		void PublishHold()
		{
			holdsSaves.store(self.HoldsSaves(), std::memory_order_release);
		}
		std::set<std::uint32_t> farDownTold;  // friends down whose stand-in was logged out of help range, this down (HelpFriends)
		std::set<std::uint32_t> farHelpLogged;  // friends a help-up from far away was ignored from (ApplyRevive), logged once each
		Clock::time_point giveUpHeldSince{};
		bool              giveUpHeld = false;
		bool              hadFriends = false;       // whether the last frame had friends to help (Frame)
		bool              friendsGoneTold = false;  // the player was told this down that nobody can help any more
		std::optional<Clock::time_point> lastSaveAt;  // OnBeforeSave, for the stand-up log
		std::optional<Clock::time_point> consoleSeenAt;  // the console last seen open
		constexpr auto                   CONSOLE_GRACE = std::chrono::seconds{ 2 };  // a command's effect may come as it closes
		DownRules::Crawl                 crawl;
		std::optional<Clock::time_point> crawledAt;    // the last frame the player could crawl
		bool                             inputSeen = false;  // this down's first movement input is logged
		// The crawl's movement input: InputHook writes one input step's while readsCrawl is on, CrawlFrame takes it.
		std::atomic<bool>                        readsCrawl{ false };
		std::atomic<DownRules::CrawlInput::Axes> crawlInput{};
		std::optional<Clock::time_point> layerReadAt;  // the down's input layer last looked for (Frame)
		bool                             layerSeen = false;
		constexpr auto                   LAYER_READ_EVERY = std::chrono::milliseconds{ 250 };

		// The camera's trail: after a down whose first camera read was far from the player (the engine began the bleed-out
		// camera inside a get-up's camera transition, off the main thread), the reads of the next frames are logged too.
		constexpr float   CAMERA_FAR_OFF = 1000.0f;  // further from the player than any view of the game's own (the rig's check has the same)
		constexpr int     CAMERA_TRAIL_FRAMES = 6;
		int               cameraTrailLeft = 0;   // frames of the trail still to log
		int               cameraTrailFrame = 0;  // the trail's frame, 1 the first after the down's own
		Clock::time_point cameraTrailSince{};    // the down's own frame
		std::uint32_t     cameraTrails = 0;      // trails begun
		bool              helpUpCut = false;     // dev (rules cut on|off): a get-up's camera transition is ended at once
		std::uint32_t     helpUpCuts = 0;        // transitions so ended

		std::vector<std::vector<std::uint8_t>> outgoing;

		// The whole group starting again (docs/DESIGN.md, "The whole group down").
		SafeSpot::Starts                   starts;      // new starts in a row
		std::optional<Protocol::GroupDown> offered;     // this down's word on where to start again, as last said
		std::optional<Clock::time_point>   spotLooked;  // when its spot was last looked for
		std::uint32_t                      offersSent = 0;
		bool                               tellStart = false;  // on the way to the new start: said once they are there

		RE::PlayerCharacter* Player()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetParentCell() ? player : nullptr;
		}

		std::int32_t LifeState(RE::Actor* a_actor)
		{
			return static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState);
		}

		bool InEssentialDown(RE::Actor* a_actor)
		{
			return DownRules::IsDownState(LifeState(a_actor));
		}

		// The game's IsEssential condition function (1.11.240 +5A3090), which conditions reach through its entry in the script
		// function table. To a magic effect that asks for "essential" it says no about our player, as without downed mode
		// (DownRules::EssentialAnswer). The function takes no parameters, and the condition's evaluation (+76A0E0, ID 2212009)
		// hands it the condition's own two unused ones, so those effects' conditions are marked there (MarkEssentialTests).
		constexpr REL::ID                         ESSENTIAL_CONDITION{ 2203930 };
		RE::SCRIPT_FUNCTION::ConditionFunction_t* originalEssential = nullptr;
		std::atomic<std::uint32_t>                essentialAnswers{ 0 };  // answered "no" where the engine said "yes"
		std::uint32_t                             essentialTests = 0;     // conditions marked
		const char                                essentialMark = 0;      // its address is the mark

		bool EssentialConditionHook(RE::ConditionCheckParams& a_params, void* a_first, void* a_second, float& a_result)
		{
			const bool handled = originalEssential(a_params, a_first, a_second, a_result);
			const auto ref = a_params.actionRef;
			if (a_result != 0.0f && ref && ref->IsPlayerRef() &&
				!DownRules::EssentialAnswer(true, a_first == &essentialMark, essential.load(std::memory_order_relaxed))) {
				a_result = 0.0f;
				essentialAnswers.fetch_add(1, std::memory_order_relaxed);
			}
			return handled;
		}

		// Marks a_conditions' tests for "essential". Returns how many.
		std::uint32_t MarkEssentialTests(const RE::TESCondition& a_conditions)
		{
			std::uint32_t marked = 0;
			for (auto item = a_conditions.head; item; item = item->next) {
				auto& data = item->data;
				if (data.functionData.function.get() == RE::SCRIPT_OUTPUT::kScript_IsEssential && !data.valueIsGlobal && !data.functionData.param[0] &&
					DownRules::AsksForEssential(data.condition, data.value)) {
					data.functionData.param[0] = const_cast<char*>(&essentialMark);
					++marked;
				}
			}
			return marked;
		}

		void InstallEssentialCondition()
		{
			if (originalEssential) {
				return;
			}
			const auto function = RE::SCRIPT_FUNCTION::LocateScriptCommand("IsEssential");
			if (!function || !function->conditionFunction) {
				REX::WARN("Downed: the game's IsEssential condition wasn't found; with friends in the session a Stimpak takes our player's radiation too");
				return;
			}
			const auto slot = reinterpret_cast<std::uintptr_t>(std::addressof(function->conditionFunction));
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), ESSENTIAL_CONDITION.address()), "Downed: the IsEssential condition");
			originalEssential = function->conditionFunction;  // set before the patch, so the hook never finds none
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&EssentialConditionHook));
		}

		// The longest the game's own essential down lasts with the game running: its time in a fight (fEssentialDeathTime)
		// or out of one (fEssentialCompanionDeathTime), whichever is longer (DownRules::Self, a down a script keeps essential).
		DownRules::Clock::duration GameDownTime()
		{
			const auto settings = RE::GameSettingCollection::GetSingleton();
			float      longest = 0.0f;
			for (const auto name : { "fEssentialDeathTime", "fEssentialCompanionDeathTime" }) {
				const auto setting = settings ? settings->GetSetting(name) : nullptr;
				if (setting && setting->GetType() == RE::Setting::SETTING_TYPE::kFloat) {
					longest = (std::max)(longest, setting->GetFloat());
				}
			}
			if (!(longest > 0.0f) || longest > 600.0f) {
				return DownRules::GAME_DOWN_TIME;
			}
			return std::chrono::duration_cast<DownRules::Clock::duration>(std::chrono::duration<float>(longest));
		}

		// A menu has the game stopped (the pause menu, the Pip-Boy): it stands nobody up meanwhile.
		bool GamePaused()
		{
			return GameStop::Now();
		}

		// Dead, or on the way there.
		bool Dying(RE::Actor* a_actor)
		{
			return DownRules::Dead(LifeState(a_actor), a_actor->IsDead(false));
		}

		// Sets the flag on the player's base form directly (not through `setessential`), so the
		// change isn't recorded for the save.
		void SetEssential(RE::PlayerCharacter* a_player, bool a_on)
		{
			const auto npc = a_player->GetNPC();
			if (!npc || a_on == essential) {
				return;
			}
			// Already essential by something else: with friends here that was taken off first (TakeMarks); alone it is left.
			if (a_on && npc->IsEssential()) {
				return;
			}
			if (a_on) {
				npc->actorData.actorBaseFlags.set(RE::ACTOR_BASE_DATA::Flag::kEssential);
			} else {
				npc->actorData.actorBaseFlags.reset(RE::ACTOR_BASE_DATA::Flag::kEssential);
			}
			essential = a_on;
		}

		// The reference's own essential and protected settings (ExtraEssentialProtected, extra data 0x17, as a script's
		// Actor.SetEssential and SetProtected set them): the essential one's byte at +0x18, the protected one's at +0x19, each
		// 0 (none), 1 (set) or 2 (not). ExtraDataList::OverrideEssential (1.11.240 +2929C0) writes (!value) + 1 at +0x18, and
		// Actor::CalculateEssentialProtected (+C5B2B0) takes it over the base form's flag (WorldSync's KillNamingNoKiller reads
		// the protected one the same way).
		constexpr std::size_t       ESSENTIAL_OVERRIDE = 0x18;
		DownRules::NotEssentialLeft notEssentialLeft;

		RE::BSExtraData* EssentialProtectedData(RE::PlayerCharacter* a_player)
		{
			const auto extra = a_player->extraList.get();
			return extra ? extra->GetByType(RE::EXTRA_DATA_TYPE::kEssentialProtected) : nullptr;
		}

		DownRules::EssentialOverride EssentialOverrideOf(RE::PlayerCharacter* a_player)
		{
			const auto data = EssentialProtectedData(a_player);
			const auto value = data ? reinterpret_cast<const std::uint8_t*>(data)[ESSENTIAL_OVERRIDE] : std::uint8_t{ 0 };
			return value <= 2 ? static_cast<DownRules::EssentialOverride>(value) : DownRules::EssentialOverride::kNone;
		}

		// A "not essential" a script left on our player (DownRules::NotEssentialLeft): back to none, and the character's
		// flags worked out again at once, as the engine's next frame would.
		void ClearNotEssential(RE::PlayerCharacter* a_player)
		{
			static REL::Relocation<void (*)(RE::Actor*)> calculate{ REL::ID(2229621) };  // Actor::CalculateEssentialProtected +C5B2B0
			const auto data = EssentialProtectedData(a_player);
			if (!data) {
				return;
			}
			reinterpret_cast<std::uint8_t*>(data)[ESSENTIAL_OVERRIDE] = 0;
			calculate(a_player);
			REX::INFO("Downed: our character carried a script's 'not essential' (DiMA's memories leave one on the way out), which kills on a lethal hit whatever downed mode sets; taken away ({} so far): essential {}",
				notEssentialLeft.cleared, a_player->boolFlags.all(BoolFlag::kEssential));
		}

		// A script keeps our character essential on its own reference now (DownRules::Self), for Describe.
		bool KeptEssentialNow()
		{
			const auto player = Player();
			return player && EssentialOverrideOf(player) == DownRules::EssentialOverride::kEssential;
		}

		DownRules::BaseMarks MarksOf(const RE::TESNPC* a_npc)
		{
			return { .essential = a_npc->IsEssential(), .protectedFlag = a_npc->IsProtected(), .essentialOurs = essential };
		}

		// What keeps a down from being ours, or from ever ending, off while friends are here (DownRules::TakesMark). On the form
		// directly, as our own flag, so the change isn't recorded for the save.
		void TakeMarks(RE::PlayerCharacter* a_player, bool a_enabled)
		{
			using BaseFlag = RE::ACTOR_BASE_DATA::Flag;
			const bool kept = EssentialOverrideOf(a_player) == DownRules::EssentialOverride::kEssential;
			if (const auto npc = a_player->GetNPC()) {
				const bool held = marksHeld.essential || marksHeld.protectedFlag;
				const auto marks = MarksOf(npc);
				const auto off = marksHeld.Take(a_enabled, kept, marks);
				if (DownRules::Cured(marks)) {
					essential = false;  // turned off under us (`setessential 7 0`): set again by the next step that wants it
				}
				if (off.essential) {
					npc->actorData.actorBaseFlags.reset(BaseFlag::kEssential);
				}
				if (off.protectedFlag) {
					npc->actorData.actorBaseFlags.reset(BaseFlag::kProtected);
				}
				if (!held && (marksHeld.essential || marksHeld.protectedFlag)) {
					REX::INFO("Downed: our character was unkillable by something that is not ours (essential {}, protected {}): ours stands in for it while friends are here", off.essential, off.protectedFlag);
				}
			}
			if (marksHeld.TakeNoRecovery(a_enabled, kept, a_player->boolFlags.all(BoolFlag::kNoBleedoutRecovery), stayDownOurs)) {
				a_player->boolFlags.reset(BoolFlag::kNoBleedoutRecovery);
				if (recoveriesBack++ == 0) {
					REX::INFO("Downed: something had turned off our character's getting up from a down: on again");
				}
			}
		}

		// Another's marks as they were. Ours is off by now (SetEssential).
		void GiveMarksBack(RE::PlayerCharacter* a_player)
		{
			using BaseFlag = RE::ACTOR_BASE_DATA::Flag;
			const auto npc = marksHeld.Any() ? a_player->GetNPC() : nullptr;
			if (!npc) {
				return;
			}
			const auto on = marksHeld.GiveBack();
			if (on.essential) {
				npc->actorData.actorBaseFlags.set(BaseFlag::kEssential);
			}
			if (on.protectedFlag) {
				npc->actorData.actorBaseFlags.set(BaseFlag::kProtected);
			}
			if (on.noRecovery) {
				a_player->boolFlags.set(BoolFlag::kNoBleedoutRecovery);  // somebody else's, not ours (stayDownOurs stays off)
			}
		}

		// Holding the teleport key gives up (Party sees that hold); F7 when that key is off.
		std::uint32_t GiveUpVk()
		{
			const auto vk = Config::Get().keyTeleport;
			return vk != 0 ? vk : DEFAULT_GIVE_UP_KEY;
		}

		std::string GiveUpKey()
		{
			return UiKeyNames::Display(GiveUpVk());  // as the Controls page names it
		}

		void SetStayDown(RE::PlayerCharacter* a_player, bool a_on)
		{
			if (a_on) {
				a_player->boolFlags.set(BoolFlag::kNoBleedoutRecovery);
			} else {
				a_player->boolFlags.reset(BoolFlag::kNoBleedoutRecovery);
			}
			stayDownOurs = a_on;
		}

		// The engine's own start (true) or end (false) of an essential down. 1.11.240: +C83F80.
		// Start, as a lethal hit on an essential character runs it (KillImpl): the life state to essential-down (which plays
		// the graph's bleed-out start, and for the player puts on the bleed-out camera and an input layer that takes
		// activate, jump and the view switch), and the character controller's bleed-out flag (other characters pass through).
		// End, as the engine's own recovery runs it once the stay-down flag is off and there is health again; only while the
		// life state is essential-down: back to alive (the graph's bleed-out stop, the camera and the controls back), full
		// health, and the in-bleed-out-animation and controller flags off.
		constexpr REL::ID ESSENTIAL_DOWN{ 0, 0, 2230033 };

		// Its address (1.11.240's; old-gen and next-gen not read yet): without it nobody is put down here, so a lethal hit
		// is the game's own (revive off), said once in the log.
		bool Available()
		{
			static const Runtime::Feature feature{ "Downed", { ESSENTIAL_DOWN } };
			return feature.On();
		}

		void EssentialDown(RE::PlayerCharacter* a_player, bool a_start)
		{
			using start_t = void (*)(RE::Actor*, bool);
			static Runtime::Relocation<start_t> start{ ESSENTIAL_DOWN };
			start(a_player, a_start);
		}

		void PutDown(RE::PlayerCharacter* a_player)
		{
			EssentialDown(a_player, true);
		}

		// The two steps of the engine's end of a down that are the player's alone, as the life state's end runs them
		// (Actor::SetLifeState, 1.11.240: +C83990, out of essential-down or bleed-out for the player). The player camera's
		// end of its bleed-out state (+1028600; a_instant false, as there): from the bleed-out camera back to the view it
		// came from, by a transition; with the bleed-out camera waiting under another (a start made while the camera
		// tweened pushes it there), taken out of that stack. A knock-down's end (+D36149) runs it too, at once.
		void EndBleedOutCamera(RE::PlayerCamera* a_camera)
		{
			using end_t = void (*)(RE::PlayerCamera*, bool);
			static REL::Relocation<end_t> end{ REL::ID{ 2248381 } };
			end(a_camera, false);
		}

		// Then the input layer the start put on the reference (+4FE860): taken off it and let go.
		void ReleaseLayer(RE::PlayerCharacter* a_player)
		{
			using release_t = void (*)(RE::TESObjectREFR*);
			static REL::Relocation<release_t> release{ REL::ID{ 2200873 } };
			release(a_player);
		}

		// The player camera in its bleed-out state, or with it waiting to go back to (its return stack). The engine's start
		// of a down puts it on, as a knock-down's ragdoll does (+D4B4A0); their ends take it off.
		bool BleedOutCamera()
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto bleedOut = camera ? camera->cameraStates[RE::CameraStates::kBleedout].get() : nullptr;
			if (!bleedOut) {
				return false;
			}
			return camera->currentState.get() == bleedOut ||
			       std::ranges::any_of(camera->tempReturnStates, [&](const auto& a_state) { return a_state.get() == bleedOut; });
		}

		// The player camera's transition state (kPCTransition) and where it goes: its set-up (1.11.240: +102C0D0, ID 2248448)
		// keeps the state it comes from at +0x38 and the one it goes to at +0x40; at its end its update switches the camera to
		// that one.
		RE::BSTSmartPointer<RE::TESCameraState>& TransitionTarget(RE::TESCameraState* a_transition)
		{
			return *reinterpret_cast<RE::BSTSmartPointer<RE::TESCameraState>*>(reinterpret_cast<std::uintptr_t>(a_transition) + 0x40);
		}

		// The view the player last had, first or third person (Frame, while up): where a loop of the camera's is pointed when
		// nothing better is known. The engine's own default for an empty return stack is the first person.
		int lastView = DownRules::Camera::FIRST_PERSON;

		// A camera state's number: its place among the camera's own states (RE::CameraStates); -1 for none or another.
		int StateNumber(const RE::PlayerCamera* a_camera, const RE::TESCameraState* a_state)
		{
			for (int i = 0; a_state && i < RE::CameraStates::kTotal; ++i) {
				if (a_camera->cameraStates[i].get() == a_state) {
					return i;
				}
			}
			return -1;
		}

		// The player camera as DownRules::Camera reads it (see there for the engine's start and end of a bleed-out); none
		// without the camera or its transition state.
		std::optional<DownRules::Camera> ReadCamera()
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto transition = camera ? camera->cameraStates[RE::CameraStates::kPCTransition].get() : nullptr;
			if (!transition) {
				return std::nullopt;
			}
			DownRules::Camera read{ .current = StateNumber(camera, camera->currentState.get()), .transitionTo = StateNumber(camera, TransitionTarget(transition).get()) };
			for (const auto& state : camera->tempReturnStates) {
				read.returns.push_back(StateNumber(camera, state.get()));
			}
			return read;
		}

		// The camera's way back from the bleed-out camera loops on its own transition (DownRules::Camera::Loops): a start
		// made while the end of the last down still ran its transition, and the next end a transition to itself, which never
		// ends (the camera kept by the ground, the views and the Pip-Boy shut until a load). Read every frame, so as
		// ReadCamera reads it but with nothing allocated.
		bool CameraLoop()
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto transition = camera ? camera->cameraStates[RE::CameraStates::kPCTransition].get() : nullptr;
			if (!transition) {
				return false;
			}
			if (camera->currentState.get() == transition && TransitionTarget(transition).get() == transition) {
				return true;
			}
			return std::ranges::any_of(camera->tempReturnStates, [&](const auto& a_state) { return a_state.get() == transition; });
		}

		// The engine's push of a state onto the player camera's return stack (1.11.240: +102BCC0, ID 2248443): the return
		// stack's push of a smart pointer (taking a reference), which answers the slot. Every start of a camera state over
		// the current one pushes the current state with it, then switches to its own (DownRules::Camera::Pushed).
		using PushFn = std::uint32_t (*)(void*, const RE::BSTSmartPointer<RE::TESCameraState>*);
		constexpr REL::ID     CAMERA_PUSH{ 2248443 };
		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline (the ten calls share it)

		// Each call to the push in 1.11.240 (every E8 call and E9 jump to it in the game's code was looked for: these ten,
		// all in the player camera's own code, each pushing its current state, +28, on its return stack, +68): the function
		// it is in and its offset there. tools/addrcheck.ps1 checks them.
		struct PushSite
		{
			REL::ID        function;
			std::uintptr_t offset;
		};
		constexpr std::array<PushSite, 10> PUSH_SITES{ {
			{ REL::ID{ 2248345 }, 0x44 },   // +1026C80: a start of the third-person camera (+1026CC4)
			{ REL::ID{ 2248360 }, 0xAD },   // +10273D0: VATS's camera, which a death plays in too (+102747D)
			{ REL::ID{ 2248365 }, 0xDD },   // +10275B0: VATS's camera, the other start (+102768D)
			{ REL::ID{ 2248370 }, 0x5E },   // +1027AB0: the iron sights (+1027B0E)
			{ REL::ID{ 2248373 }, 0xBC },   // +1027C20: another start of the third-person camera (+1027CDC)
			{ REL::ID{ 2248380 }, 0x53 },   // +1028580: the bleed-out camera's, a down's or a knock-down's ragdoll's (+10285D3)
			{ REL::ID{ 2248411 }, 0x4BF },  // +102A520: the camera's save, its restore after writing (in the auto vanity or the tween) (+102A9DF)
			{ REL::ID{ 2248411 }, 0x51E },  // +102A520: the camera's save, the restore's other path (+102AA3E)
			{ REL::ID{ 2248422 }, 0x4A },   // +102B630: a start of any state by its number (+102B67A)
			{ REL::ID{ 2248423 }, 0x1F },   // +102B6A0: the same without ending the current one (+102B6BF)
		} };

		PushFn                     originalPush = nullptr;
		std::atomic<std::uint32_t> pushSites{ 0 };   // calls hooked (Install)
		std::atomic<std::uint32_t> pushesKept{ 0 };  // transitions pushed as where they go
		std::atomic<std::int64_t>  lastPushMs{ 0 };      // the push's last call, steady-clock ms (0 = none yet); read by the log's camera facts only
		std::atomic<std::uint32_t> lastPushThread{ 0 };  // the thread of that call

		// The push, as the engine asks it: the player camera's transition state pushed on its return stack goes as where
		// it goes (DownRules::Camera::Pushed), anything else as asked. The camera's own code runs on the main thread; nothing
		// here may throw.
		std::uint32_t PushHook(void* a_stack, const RE::BSTSmartPointer<RE::TESCameraState>* a_state)
		{
			lastPushMs.store(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(), std::memory_order_relaxed);
			lastPushThread.store(REX::W32::GetCurrentThreadId(), std::memory_order_relaxed);
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto transition = camera ? camera->cameraStates[RE::CameraStates::kPCTransition].get() : nullptr;
			if (transition && a_state && a_state->get() == transition && a_stack == static_cast<void*>(&camera->tempReturnStates)) {
				const int to = StateNumber(camera, TransitionTarget(transition).get());
				const int kept = DownRules::Camera::Pushed(DownRules::Camera::TRANSITION, to);
				if (kept != DownRules::Camera::TRANSITION && kept >= 0 && kept < RE::CameraStates::kTotal && camera->cameraStates[kept]) {
					const RE::BSTSmartPointer<RE::TESCameraState> view = camera->cameraStates[kept];
					const auto                                    n = pushesKept.fetch_add(1, std::memory_order_relaxed) + 1;
					if (n <= 10 || n % 100 == 0) {
						REX::INFO("Downed: a camera state started in the camera's transition; its way back is the view the transition went to, {} ({} so far)", kept, n);
					}
					return originalPush(a_stack, &view);
				}
			}
			return originalPush(a_stack, a_state);
		}

		// The engine's kill (1.11.240: +CA00C0, ID 2230339) asks for the actor's ride (+4FE6E0, ID 2200870: the interaction, a reference
		// taken, false for none) at +CA05EF and takes a rider off it, by a knock-down where the cell is loaded (+D35990, ID 2232384).
		// Only later (+CA0AB9) does it ask whether the actor may die (+C5B410, ID 2229623: the actor, the killer), and lay an essential
		// one down. Our player, who will only go down, is answered for as one with no ride there, so they go down in the seat
		// (RideRules::KeepsSeat). The answer is asked with themself as the killer: a protected actor may die by the player's hand.
		using RideFn = bool (*)(RE::Actor*, void**);
		constexpr REL::ID        KILL{ 2230339 };
		constexpr std::ptrdiff_t KILL_RIDE_CALL = 0x52F;
		constexpr REL::ID        RIDE_OF{ 2200870 };
		RideFn                   originalRideOf = nullptr;

		bool RideOfHook(RE::Actor* a_actor, void** a_interaction)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (player && a_actor == player) {
				static REL::Relocation<bool (*)(RE::Actor*, RE::Actor*)> mayDie{ REL::ID(2229623) };
				if (Rides::KeepsSeat(player, mayDie(player, player))) {
					REX::INFO("Downed: going down in a vertibird's seat; the engine leaves us in it");
					return false;
				}
			}
			return originalRideOf(a_actor, a_interaction);
		}

		void InstallSeatKept()
		{
			if (originalRideOf) {
				return;
			}
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < CALL_STUB) {
				REX::WARN("Downed: no room for the kill's ride hook ({} bytes free); a down in a vertibird's seat throws us off it", trampoline.free_size());
				return;
			}
			const auto at = HookChain::Site(KILL.id(), KILL_RIDE_CALL, RIDE_OF.address());
			if (!HookChain::Note(HookChain::AtCall(at, RIDE_OF.address()), "Downed: the kill's look for a ride")) {
				REX::WARN("Downed: the kill's +{:X} doesn't ask for the ride where 1.11.240 does (another plugin's patch?); a down in a vertibird's seat throws us off it", KILL_RIDE_CALL);
				return;
			}
			originalRideOf = reinterpret_cast<RideFn>(HookChain::AtCall(at, RIDE_OF.address()).target);  // set before the patch, so the hook never finds none
			trampoline.write_call<5>(at, &RideOfHook);
		}

		// The player camera in its transition state.
		bool InTransition()
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			return camera && camera->currentState && camera->currentState.get() == camera->cameraStates[RE::CameraStates::kPCTransition].get();
		}

		// The player camera as the log and the dev channel tell it: its state, where its transition goes, its return stack
		// (the top last), and how far its root is from the player's feet (a camera left behind is far off).
		std::string CameraFacts(RE::PlayerCharacter* a_player)
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto read = ReadCamera();
			if (!camera || !read) {
				return "camera none";
			}
			std::string returns;
			for (const int state : read->returns) {
				returns += std::format("{}{}", returns.empty() ? "" : ",", state);
			}
			std::string away = "?";
			std::string where = "root ? player ?";
			if (const auto root = camera->cameraRoot.get(); root && a_player) {
				const auto& at = root->world.translate;
				const auto& me = a_player->data.location;
				away = std::format("{:.0f}", at.GetDistance(me));
				where = std::format("root {:.0f},{:.0f},{:.0f} player {:.0f},{:.0f},{:.0f}", at.x, at.y, at.z, me.x, me.y, me.z);
			}
			// The camera push's last call (any caller): how long ago and on which thread (a transition the engine starts off
			// the main thread can leave the root far off for a frame).
			std::string push = "push none";
			if (const auto last = lastPushMs.load(std::memory_order_relaxed); last != 0) {
				const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
				push = std::format("push {} ms ago thread {}", now - last, lastPushThread.load(std::memory_order_relaxed));
			}
			return std::format("camera {} to {} returns [{}] away {} ({}; {})", read->current, read->transitionTo, returns, away, where, push);
		}

		// How far the camera's root is from the player's feet; negative when it cannot be read.
		float CameraAway(RE::PlayerCharacter* a_player)
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto root = camera ? camera->cameraRoot.get() : nullptr;
			return root && a_player ? root->world.translate.GetDistance(a_player->data.location) : -1.0f;
		}

		// What the scene is drawn from, for the log: the camera root's own (local) place, and the place in the world of each
		// thing that hangs under it (the camera the scene is drawn with is its child). The root's place in the world alone
		// can be a value nothing was drawn from: one written between the camera's update and the next.
		std::string DrawnFrom()
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto root = camera ? camera->cameraRoot.get() : nullptr;
			if (!root) {
				return "root none";
			}
			const auto& own = root->local.translate;
			std::string out = std::format("root local {:.0f},{:.0f},{:.0f}", own.x, own.y, own.z);
			for (const auto& child : root->children) {  // the array runs to its capacity: empty slots are null
				if (const auto object = child.get()) {
					const auto& at = object->world.translate;
					out += std::format(", under it '{}' at {:.0f},{:.0f},{:.0f}", object->name.c_str() ? object->name.c_str() : "", at.x, at.y, at.z);
				}
			}
			return out;
		}

		// The debug name of the input layer the engine's start of a down puts on the player (activate, jump and the view
		// switch off).
		constexpr std::string_view BLEEDOUT_LAYER{ "Player bleedout" };

		// That layer in use (something besides the manager holds it).
		bool BleedOutLayer()
		{
			bool held = false;
			InputLayers::Each([&](const InputLayers::Layer& a_layer) { held = held || (a_layer.held && BLEEDOUT_LAYER == a_layer.name); });
			return held;
		}

		// The character controller's flag the engine's essential-down start sets and its end clears: a character controller
		// with it lets other characters through (its collision filter reads it).
		constexpr std::uint32_t CONTROLLER_BLEEDOUT = 1u << 27;

		RE::bhkCharacterController* Controller(RE::Actor* a_actor)
		{
			const auto process = a_actor->currentProcess;
			return process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
		}

		// Where the player's character controller, 3D and first-person 3D are, the camera and the sneak, for the log: a get-up
		// that leaves the player sunk into the ground or crouched is then a look at the lines (as they get up, and settled).
		std::string PoseFacts(RE::PlayerCharacter* a_player)
		{
			const auto& state = static_cast<RE::ActorState&>(*a_player);
			const auto  z = a_player->data.location.z;
			const auto  third = a_player->Get3D(false);
			const auto  first = a_player->firstPerson3D.get();
			const auto  controller = Controller(a_player);
			const auto  camera = RE::PlayerCamera::GetSingleton();
			const int   view = camera && camera->currentState ? static_cast<int>(camera->currentState->id.underlying()) : -1;
			return std::format("life state {}, knock state {}, sneaking {} (stance {}), z {:.1f}, 3D z {}, first-person 3D z {}, camera state {}, bleed-out camera {}, bleed-out layer {}, in bleed-out animation {}, controller bleed-out flag {}",
				static_cast<std::uint32_t>(state.lifeState), static_cast<std::uint32_t>(state.knockState), a_player->IsSneaking(), static_cast<std::uint32_t>(state.stance), z,
				third ? std::format("{:.1f}", third->world.translate.z) : std::string{ "none" }, first ? std::format("{:.1f}", first->world.translate.z) : std::string{ "none" }, view,
				BleedOutCamera(), BleedOutLayer(), a_player->boolFlags.all(BoolFlag::kInBleedoutAnimation), controller ? (controller->flags & CONTROLLER_BLEEDOUT) != 0 : false);
		}

		// Helped up: the health the rules give and the engine's own end of the down, at once. Left to the game, its recovery
		// stood the player up a few seconds later, the same way; other paths of the game's can stand them up before that.
		void StandUp(RE::PlayerCharacter* a_player)
		{
			SetStayDown(a_player, false);
			if (const auto values = RE::ActorValue::GetSingleton(); values && values->health) {
				auto&       owner = static_cast<RE::ActorValueOwner&>(*a_player);
				const float target = owner.GetPermanentActorValue(*values->health) * self.GetRules().reviveHealth;
				const float current = owner.GetActorValue(*values->health);
				if (target > current) {
					owner.RestoreActorValue(*values->health, target - current);
				}
			}
			if (InEssentialDown(a_player)) {
				if (self.standUpAsksNow <= 3) {
					REX::INFO("Downed: standing us up (ask {} of this get-up; {})", self.standUpAsksNow, PoseFacts(a_player));
				}
				EssentialDown(a_player, false);
			}
		}

		// Up again after a down, however it ended: what the engine's end of a down takes off and a path of the game's that
		// stood the player up some other way may have left on. The life state is alive by then; the full end (EssentialDown)
		// does nothing then, so the rest of it is done here.
		void FinishGetUp(RE::PlayerCharacter* a_player)
		{
			std::string left;
			if (a_player->boolFlags.all(BoolFlag::kInBleedoutAnimation)) {
				a_player->boolFlags.reset(BoolFlag::kInBleedoutAnimation);
				left += " in-bleed-out-animation flag;";
			}
			if (const auto controller = Controller(a_player); controller && (controller->flags & CONTROLLER_BLEEDOUT) != 0) {
				controller->flags &= ~CONTROLLER_BLEEDOUT;
				left += " controller bleed-out flag;";
			}
			if (!left.empty()) {
				REX::WARN("Downed: up again, but the down left on:{} taken off", left);
			}
			REX::INFO("Downed: up again ({}; {})", PoseFacts(a_player), CameraFacts(a_player));
		}

		// Up again, out of a knock-down, and the bleed-out camera or the down's input layer still on (DownRules::Self's
		// finishDown): a path of the game's stood the player up without the life state's end of the down, which alone takes
		// them off. Left so, the camera stayed on the ground and the Pip-Boy would not open until a load. That end's own
		// steps for them, here.
		// a_stray: seen while up, settled and out of any down or knock-down (DownRules::Self's strayBleedOut), which is
		// retried while it does not take: told for the first few times only.
		void FinishDown(RE::PlayerCharacter* a_player, bool a_stray)
		{
			const bool camera = BleedOutCamera();
			const bool layer = BleedOutLayer();
			const bool told = !a_stray || self.strayEnds <= 5;
			if (told) {
				REX::WARN("Downed: {}, but the down left on:{}{} ending them ({}; {})", a_stray ? "up, settled and out of any down or knock-down" : "up again",
					camera ? " the bleed-out camera;" : "", layer ? " its input layer;" : "", PoseFacts(a_player), CameraFacts(a_player));
			}
			if (const auto playerCamera = RE::PlayerCamera::GetSingleton(); camera && playerCamera) {
				EndBleedOutCamera(playerCamera);
			}
			if (layer) {
				ReleaseLayer(a_player);
			}
			if (told) {
				REX::INFO("Downed: the down's camera and input layer ended ({}; {})", PoseFacts(a_player), CameraFacts(a_player));
			}
		}

		// That loop undone (DownRules::Camera::Unlooped): the return stack's entries and the transition's target set to the
		// camera's own states for the numbers it gives.
		void FixCamera(RE::PlayerCharacter* a_player)
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto read = ReadCamera();
			if (!camera || !read) {
				return;
			}
			const auto fixed = read->Unlooped(lastView);
			const auto state = [&](int a_number) {
				return a_number >= 0 && a_number < RE::CameraStates::kTotal ? camera->cameraStates[a_number] : RE::BSTSmartPointer<RE::TESCameraState>{};
			};
			std::uint32_t replaced = 0;
			for (std::uint32_t i = 0; i < camera->tempReturnStates.size() && i < fixed.returns.size(); ++i) {
				if (fixed.returns[i] != read->returns[i]) {
					camera->tempReturnStates[i] = state(fixed.returns[i]);
					++replaced;
				}
			}
			const bool retargeted = fixed.transitionTo != read->transitionTo;
			if (retargeted) {
				TransitionTarget(camera->cameraStates[RE::CameraStates::kPCTransition].get()) = state(fixed.transitionTo);
			}
			// Retried once a second while it does not take: told for the first few times, then once a minute.
			if (self.cameraFixes <= 10 || self.cameraFixes % 60 == 0) {
				REX::WARN("Downed: the camera's way back looped on its transition (camera state {}, transition to {}, {} on the return stack; phase {}, fix {}); {} entry(ies) and {} sent to a view, last view {} ({})",
					read->current, read->transitionTo, read->returns.size(), static_cast<int>(self.Now()), self.cameraFixes, replaced, retargeted ? "the transition" : "not the transition", lastView,
					PoseFacts(a_player));
			}
		}

		// The camera's transition state on far longer than any of the game's own (DownRules::Self's endTransition): switched to
		// where it goes, or a view (DownRules::Camera::StuckEnd), the camera's own way of ending a transition (TESCamera's
		// SetState, 1.11.240: +827DD0: the old state's End, then the new one, which the camera's next update begins).
		void EndTransition(RE::PlayerCharacter* a_player, bool a_lifeDown)
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto read = ReadCamera();
			if (!camera || !read || read->current != DownRules::Camera::TRANSITION) {
				return;
			}
			const int to = read->StuckEnd(a_lifeDown, lastView);
			const auto state = to >= 0 && to < RE::CameraStates::kTotal ? camera->cameraStates[to].get() : nullptr;
			if (self.transitionEnds <= 10 || self.transitionEnds % 60 == 0) {
				REX::WARN("Downed: the camera's transition state has been on {} s (to {}, {} on the return stack; phase {}, end {}); switching to {} ({})", DownRules::TRANSITION_STUCK.count(),
					read->transitionTo, read->returns.size(), static_cast<int>(self.Now()), self.transitionEnds, to, PoseFacts(a_player));
			}
			if (!state) {
				return;
			}
			using set_t = void (*)(RE::TESCamera*, RE::TESCameraState*);
			static REL::Relocation<set_t> setState{ REL::ID{ 2214742 } };
			setState(camera, state);
		}

		// Dev (rules cut on): a get-up's camera transition, from the bleed-out camera back to the view, is ended at once, the
		// way a stuck one is (EndTransition). A down that begins while that transition runs is begun by the engine off the
		// main thread with the camera half-way, and the camera of its first frame is far from the player; with no transition
		// left running there is nothing to begin it in. It costs the glide back up to the view, so it is off unless asked for.
		void CutTransition(RE::PlayerCharacter* a_player)
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			const auto read = ReadCamera();
			if (!camera || !read || read->current != DownRules::Camera::TRANSITION) {
				return;
			}
			const int  to = DownRules::Camera::Pushed(read->current, read->transitionTo);
			const auto state = to != DownRules::Camera::TRANSITION && to >= 0 && to < RE::CameraStates::kTotal ? camera->cameraStates[to].get() : nullptr;
			if (!state) {
				return;  // a transition to no view: left to run (and to EndTransition, should it stick)
			}
			++helpUpCuts;
			if (helpUpCuts <= 10 || helpUpCuts % 100 == 0) {
				REX::INFO("Downed: the get-up's camera transition ended at once, to {} (dev rules cut; {} so far; {})", to, helpUpCuts, CameraFacts(a_player));
			}
			using set_t = void (*)(RE::TESCamera*, RE::TESCameraState*);
			static REL::Relocation<set_t> setState{ REL::ID{ 2214742 } };
			setState(camera, state);
		}

		// Up and still in the sneak they went down in: stood, as the graph's own sneak-exit event does it (PlayerCharacter::SetSneaking: the
		// stance and the graph's iIsInSneak), and the graph told the sneak stop an NPC's takes, should it be crouched anyway.
		void Unsneak(RE::PlayerCharacter* a_player)
		{
			static const RE::BSFixedString& sneakStop = *new RE::BSFixedString{ "sneakStop" };
			a_player->SetSneaking(false);
			static_cast<RE::IAnimationGraphManagerHolder*>(a_player)->NotifyAnimationGraphImpl(sneakStop);
			REX::INFO("Downed: up again and sneaking; standing us (sneaking now {})", a_player->IsSneaking());
		}

		// Up and standing, though they went down sneaking: the game stood them by the stance alone, its graph left in its
		// sneak, where the sneak key's start is refused until a load. The graph is told its sneak stop; taken, it was in sneak.
		void GraphSneakStop(RE::PlayerCharacter* a_player, bool a_settled)
		{
			static const RE::BSFixedString& sneakStop = *new RE::BSFixedString{ "sneakStop" };
			const bool taken = static_cast<RE::IAnimationGraphManagerHolder*>(a_player)->NotifyAnimationGraphImpl(sneakStop);
			if (taken) {
				REX::WARN("Downed: up again ({}), went down sneaking, standing, but the graph was still in its sneak; told it to stop", a_settled ? "settled" : "getting up");
			} else {
				REX::INFO("Downed: up again ({}), went down sneaking, standing; the graph had no sneak to stop", a_settled ? "settled" : "getting up");
			}
		}

		// What the game shows of the player as it stands them up while they wait for help, for the log: which of
		// its paths did it is then a look at the line (the stay-down flag dropped, the character's own essential
		// copy off, a knock-down's get-up, a save a moment before).
		std::string StandUpFacts(RE::PlayerCharacter* a_player)
		{
			const auto& state = static_cast<RE::ActorState&>(*a_player);
			float       health = 0.0f;
			if (const auto values = RE::ActorValue::GetSingleton(); values && values->health) {
				health = static_cast<RE::ActorValueOwner&>(*a_player).GetActorValue(*values->health);
			}
			const auto npc = a_player->GetNPC();
			const auto sinceSave = lastSaveAt ? std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - *lastSaveAt).count() : -1;
			return std::format("life state {}, knock state {}, health {:.1f}, stay-down flag {}, in bleed-out animation {}, essential: base {} own {} protected {}, ms since a save {}",
				static_cast<std::uint32_t>(state.lifeState), static_cast<std::uint32_t>(state.knockState), health,
				a_player->boolFlags.all(BoolFlag::kNoBleedoutRecovery), a_player->boolFlags.all(BoolFlag::kInBleedoutAnimation),
				npc && npc->IsEssential(), a_player->boolFlags.all(BoolFlag::kEssential), a_player->boolFlags.all(BoolFlag::kProtected), sinceSave);
		}

		// The movement input the game's controls read (none while down: InputHook), and what could hold a crawl back, for the
		// log and Describe.
		std::string InputFacts()
		{
			const auto controls = RE::PlayerControls::GetSingleton();
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!controls || !player) {
				return "no controls";
			}
			const auto& move = controls->data.moveInputVec;
			return std::format("move input ({:.2f}, {:.2f}), input blocked {}, knock state {}", move.x, move.y, controls->blockPlayerInput,
				static_cast<std::uint32_t>(static_cast<RE::ActorState&>(*player).knockState));
		}

		// The game stands an essential character up with full health; being helped up leaves the player hurt.
		void TrimHealth(RE::PlayerCharacter* a_player)
		{
			if (const auto values = RE::ActorValue::GetSingleton(); values && values->health) {
				auto&       owner = static_cast<RE::ActorValueOwner&>(*a_player);
				const float excess = owner.GetActorValue(*values->health) - owner.GetPermanentActorValue(*values->health) * self.GetRules().reviveHealth;
				if (excess > 0.0f) {
					owner.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *values->health, -excess);
				}
			}
		}

		// The HUD's notices while down (GitHub #1424). Each part of the HUD fades in and out by its own "shown" (slot 7, which its
		// update +9BC550, ID 2220241, and each change of the HUD's mode, +9BC640, ID 2220242, ask): something to show (+F1), the
		// HUD's mode one of its own (+E4), and the player not dead by IsDead(false) (+C73DF0, ID 2229903), which says dead of a
		// player in an essential down too. So a downed player's notices were taken and played, faded out, and never seen. (Not
		// the mode: the bleed-out camera's, VATSPlayback, is among the notices' own, +123F50, ID 2177666.) The notices' part
		// (HUDMessages) alone is shown in a down of ours; the health bar and the rest stay as the engine has them.
		constexpr REL::ID          NOTICES_SHOWN{ 2220249 };  // +9BC7D0
		constexpr std::size_t      SHOWN_SLOT = 0x07;
		using ShownFn = bool (*)(RE::HUDComponentBase*);
		ShownFn                    originalShown = nullptr;
		std::atomic<std::uint32_t> noticesKept{ 0 };  // "shown" where the engine said hidden, this down
		std::vector<std::string>   helpNotices;       // this down's "You're down!" and what follows it (NotifyDown)

		// Whether a down of the player's now is ours. Essential by us counts too: the down begins in the engine, before our frame
		// knows of it (holdsSaves).
		bool DownIsOurs()
		{
			return essential.load(std::memory_order_relaxed) || holdsSaves.load(std::memory_order_acquire);
		}

		bool ShownHook(RE::HUDComponentBase* a_notices)
		{
			const bool shown = originalShown(a_notices);
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (shown || !player) {
				return shown;
			}
			const bool kept = DownRules::NoticesShown(false, DownIsOurs(), LifeState(player), a_notices->unkF1, a_notices->hudModes.canBeVisible);
			noticesKept.fetch_add(kept ? 1 : 0, std::memory_order_relaxed);
			return kept;
		}

		void InstallNotices()
		{
			if (originalShown) {
				return;
			}
			const auto slot = RE::VTABLE::HUDMessages[0].address() + sizeof(void*) * SHOWN_SLOT;
			const auto found = HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), NOTICES_SHOWN.address());
			if (!HookChain::Note(found, "Downed: the HUD's notices")) {
				REX::WARN("Downed: the HUD's notices are not 1.11.240's (another plugin's patch?); none are seen while down");
				return;
			}
			originalShown = reinterpret_cast<ShownFn>(found.target);  // set before the patch, so the hook never finds none
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&ShownHook));
		}

		// The game's own line as the player goes down, sBleedingOutMessage ("You can't continue fighting."). The change of life
		// state (+C83990, ID 2230031) gives it to the HUD (+A37270, ID 2222440) at +C83D38, for the player alone and the only
		// place that reads the setting (+2F22730, ID 209834). It was as unseen as ours, and shows now that the notices do.
		// The life state is already the new one there: +C83ADC writes it before the player's part.
		using ShowMessageFn = void (*)(const char*, const char*, bool, bool);
		constexpr REL::ID        LIFE_STATE_CHANGE{ 2230031 };
		constexpr std::ptrdiff_t GAME_LINE_CALL = 0x3A8;
		constexpr REL::ID        SHOW_MESSAGE{ 2222440 };
		ShowMessageFn            originalGameLine = nullptr;

		void GameLineHook(const char* a_text, const char* a_sound, bool a_throttle, bool a_warning)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (player && DownRules::SkipsGameLine(DownIsOurs(), LifeState(player))) {
				REX::INFO("Downed: the game's own line for a down is left out");
				return;
			}
			originalGameLine(a_text, a_sound, a_throttle, a_warning);
		}

		void InstallGameLine()
		{
			if (originalGameLine) {
				return;
			}
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < CALL_STUB) {
				REX::WARN("Downed: no room for the hook of the game's line for a down ({} bytes free); it shows beside ours", trampoline.free_size());
				return;
			}
			const auto at = HookChain::Site(LIFE_STATE_CHANGE.id(), GAME_LINE_CALL, SHOW_MESSAGE.address());
			const auto found = HookChain::AtCall(at, SHOW_MESSAGE.address());
			if (!HookChain::Note(found, "Downed: the game's line for a down")) {
				REX::WARN("Downed: the game's line for a down is not given where 1.11.240 does (another plugin's patch?); it shows beside ours");
				return;
			}
			originalGameLine = reinterpret_cast<ShowMessageFn>(found.target);  // set before the patch, so the hook never finds none
			trampoline.write_call<5>(at, &GameLineHook);
		}

		// A notice that is true only while the player waits for help. In turn: a friend who helps at once leaves one to end.
		void NotifyDown(std::string a_text)
		{
			Hud::NotifyInTurn(a_text);
			helpNotices.push_back(std::move(a_text));
		}

		// No longer waiting for help: those still on the HUD, or waiting for it, go.
		void WithdrawDownNotices()
		{
			if (helpNotices.empty()) {
				return;
			}
			for (const auto& text : helpNotices) {
				Hud::Withdraw(text);
			}
			helpNotices.clear();
			REX::INFO("Downed: the down's notices are over (hooked {}, kept shown {} time(s))", originalShown != nullptr, noticesKept.exchange(0, std::memory_order_relaxed));
		}

		void Apply(RE::PlayerCharacter* a_player, const DownRules::Step& a_step)
		{
			if (a_step.keptUp) {
				REX::INFO("Downed: down while a script keeps us essential (DiMA's memories do: no friend can come, and no bleed-out could kill), and the game has not stood us up in its own {:.0f} s and {} s more of play; standing us up ({} so far; {})",
					std::chrono::duration<float>(GameDownTime()).count(), DownRules::KEPT_DOWN_MARGIN.count(), self.keptUps, StandUpFacts(a_player));
			}
			if (a_step.stoodUp) {
				// As the game left them, before the flags below are set again.
				REX::WARN("Downed: the game stood us up while we wait for help ({}); putting us down again", StandUpFacts(a_player));
			}
			if (a_step.essential) {
				SetEssential(a_player, *a_step.essential);
			}
			if (a_step.stayDown) {
				SetStayDown(a_player, *a_step.stayDown);
			}
			if (a_step.trimHealth) {
				TrimHealth(a_player);
			}
			if (a_step.wentDown) {
				REX::INFO("Downed: down; a friend can help us up (crawl {}; {}; {})", self.MayCrawl(), InputFacts(), CameraFacts(a_player));
				// A far first read: the next frames' reads are logged, to tell how long it lasts and whether anything is drawn
				// from it.
				if (const float away = CameraAway(a_player); away > CAMERA_FAR_OFF) {
					cameraTrailLeft = CAMERA_TRAIL_FRAMES;
					cameraTrailFrame = 0;
					cameraTrailSince = Clock::now();
					++cameraTrails;
					REX::INFO("Downed: the down's first camera read is {:.0f} u from us ({}); the next {} frames' reads follow", away, DrawnFrom(), CAMERA_TRAIL_FRAMES);
				}
				AutoSave::OnWentDown(self.AsksForDownSave(Clock::now()));
			}
			if (a_step.tellHelp) {
				if (!a_step.wentDown) {
					REX::INFO("Downed: somebody in the session can help after all");
				}
				NotifyDown(Text::Format(self.MayCrawl() ? "down.went_down_crawl" : "down.went_down", { { "key", GiveUpKey() } }));
				// A death loads the newest save, which in a session can be many minutes old: said before it happens.
				const auto seconds = a_step.wentDown ? std::chrono::duration_cast<std::chrono::seconds>(self.GetRules().bleedOut).count() : self.BleedOutSecondsLeft(Clock::now());
				NotifyDown(Text::Format(AutoSaveRules::DeathWarning({ .wentDown = true }), { { "n", seconds } }));
			}
			if (a_step.tellEverybody) {
				Hud::Notify(Text::Get("down.everybody"));
			}
			if (a_step.secondsLeft >= 0) {
				NotifyDown(Text::Format("down.seconds_left", { { "n", a_step.secondsLeft } }));
			}
			if (a_step.putDown) {
				PutDown(a_player);
			}
			if (a_step.backDown) {
				REX::INFO("Downed: down again ({} put-down(s) in all)", self.putDowns);
			}
			if (a_step.upByCommand) {
				REX::INFO("Downed: stood up while waiting for help with the console open ({}); up it is", StandUpFacts(a_player));
			}
			if (a_step.stayedUp) {
				REX::WARN("Downed: the game kept us up through {} s of putting us down ({}); up it is", DownRules::PUT_DOWN_GIVE_UP.count(), StandUpFacts(a_player));
			}
			if (a_step.revivesBack) {
				REX::INFO("Downed: revives back (the window or the fight is over)");
				Hud::Notify(Text::Get("down.revives_back"));
			}
			if (a_step.standUp) {
				StandUp(a_player);
			}
			if (a_step.gotUp) {
				FinishGetUp(a_player);
			}
			if (a_step.unsneak) {
				Unsneak(a_player);
			}
			if (a_step.sneakKept) {
				REX::INFO("Downed: up again and sneaking, though we went down standing (the sneak key while down); left so");
			}
			if (a_step.graphSneakStop) {
				GraphSneakStop(a_player, a_step.settled);
			}
			// The loop first: an end of the bleed-out camera pops the return stack, and a transition waiting there would make
			// the loop at once.
			if (a_step.fixCamera) {
				FixCamera(a_player);
			}
			if (a_step.finishDown) {
				FinishDown(a_player, a_step.strayBleedOut);
			}
			if (a_step.endTransition) {
				EndTransition(a_player, InEssentialDown(a_player));
			}
			if (a_step.settled) {
				REX::INFO("Downed: the get-up has played out ({}; {})", PoseFacts(a_player), CameraFacts(a_player));
			}
			if (a_step.everybodyDown) {
				REX::INFO("Downed: everybody in the session has been down or dead for {} s; ending it here", DownRules::EVERYBODY_DOWN.count());
			}
			if (a_step.kill) {
				// The character can carry its own copy of the essential flag, which a kill may read instead of the base
				// form's: one left on would put the player down again instead of killing them. Not one another mod made
				// essential.
				if (const auto npc = a_player->GetNPC(); npc && !npc->IsEssential()) {
					a_player->boolFlags.reset(BoolFlag::kEssential);
				}
				if (self.killRetries > 0) {
					REX::WARN("Downed: bled out, but still alive and down; killing again ({} so far)", self.killRetries);
				} else if (const auto saves = RE::BGSSaveLoadManager::GetSingleton(); saves && (!saves->mostRecentSaveGame || saves->mostRecentSaveGame[0] == '\0')) {
					// The death's load takes BGSSaveLoadManager::mostRecentSaveGame, which only this game's own saves and loads
					// set: a game started by console (coc) from the main menu has none, and goes back to the main menu (the
					// engine's choice, read from its code 2026-11-09). Players load a save first; the rig's menu check reads this.
					REX::INFO("Downed: bled out; this game has no save of its own to load (none made or loaded since it started): the game will go to the main menu");
				} else {
					REX::INFO("Downed: bled out; the game loads the newest save (the \"Save: loading\" line names it)");
				}
				AutoSave::OnDying();  // no autosave the game still holds is made of the dead player
				ConsoleQueue::Run("player.kill");
			}
		}

		// Stay next to a downed friend's stand-in for a moment to help them up.
		void HelpFriends(RE::PlayerCharacter* a_player, bool a_able, bool a_fighting, Clock::time_point a_now)
		{
			std::vector<DownRules::Helper::Near> near;
			std::vector<RemotePlayers::Info>     friends;
			if (a_able && helper.FriendsDown() > 0) {
				friends = RemotePlayers::List();
				for (const auto& info : friends) {
					if (info.actor && info.actor->GetParentCell()) {
						near.push_back({ info.id, info.actor->data.location.GetDistance(a_player->data.location) });
					}
				}
			}
			const auto step = helper.Frame(a_able, near, a_now, a_fighting);
			const auto nameOf = [&](std::uint32_t a_id) {
				const auto it = std::ranges::find(friends, a_id, &RemotePlayers::Info::id);
				return it != friends.end() ? it->name : std::string{};
			};
			// A friend down out of reach, once a down: why no help starts (a downed player in power armor is shoved
			// ~200 u by each blast at their feet, out of a helper's reach that stood still).
			for (const auto& friendNear : near) {
				if (friendNear.distance > DownRules::HELP_RANGE && helper.FriendDown(friendNear.id) && farDownTold.insert(friendNear.id).second) {
					REX::INFO("Downed: player {} is down {:.0f} u away; help starts within {:.0f} u", friendNear.id, friendNear.distance, DownRules::HELP_RANGE);
				}
			}
			if (step.blocked) {
				REX::INFO("Downed: player {} is down within reach, but we are in a fight: no help until it ends", step.blocked);
				Hud::Notify(Text::Format("down.cant_help_fighting", { { "player", nameOf(step.blocked) } }));
			}
			if (step.started) {
				Hud::Notify(Text::Format("down.helping", { { "player", nameOf(step.started) } }));
			}
			if (step.helped) {
				outgoing.push_back(Protocol::Encode(Protocol::Revive{ step.helped }, Protocol::MessageType::kRevive));
				REX::INFO("Downed: helped player {} up", step.helped);
				Hud::Notify(Text::Format("down.helped", { { "player", nameOf(step.helped) } }));
			}
		}

		// How far along the line from a_from to a_to the world has something a crawl stops at (DownRules::CrawlStops), by the
		// engine's own pick through the cell's physics (as Party's SurfaceAlong). Anything else it hits is passed through, our
		// own body first: the rays start inside it. Nothing: nullopt.
		std::optional<float> SolidAlong(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to)
		{
			const auto  line = a_to - a_from;
			const float length = line.Length();
			if (!(length > 0.0f)) {
				return std::nullopt;
			}
			float start = 0.0f;
			for (int tries = 0; tries < 8 && start < length; ++tries) {
				RE::bhkPickData pick;
				pick.SetStartEnd(a_from + line * (start / length), a_to);
				static_cast<void>(a_cell->Pick(pick));  // what it hit is read from the body below
				if (!pick.HasHit()) {
					return std::nullopt;
				}
				const float fraction = pick.GetHitFraction();
				if (!std::isfinite(fraction)) {
					return std::nullopt;
				}
				const float along = start + std::clamp(fraction, 0.0f, 1.0f) * (length - start);
				const auto  body = pick.GetBody();
				const auto  layer = body ? static_cast<std::uint32_t>(RE::CFilter{ body->m_collisionFilterInfo }.GetCollisionLayer()) : 0u;
				if (DownRules::CrawlStops(layer)) {
					return along;
				}
				start = along + 1.0f;
			}
			return std::nullopt;
		}

		// Down and waiting: where we lie, and the last safe spot there, for the server's book of the whole group. Looked for again
		// every LOOK_AGAIN, as a gate may open or an enemy walk off meanwhile. Nothing is said once there have been too many new
		// starts in a row, nor when a script keeps us essential: the wait for help then goes on as it is.
		constexpr auto LOOK_AGAIN = std::chrono::seconds(2);
		void OfferStart(RE::PlayerCharacter* a_player, const DownRules::Facts& a_facts, Clock::time_point a_now)
		{
			if (!self.WaitsForHelp() || !self.GetRules().groupRestart || !a_facts.enabled) {
				offered.reset();
				spotLooked.reset();
				return;
			}
			if (a_facts.keptEssential || a_facts.knockedOver || !starts.Left(a_now) || (spotLooked && a_now - *spotLooked < LOOK_AGAIN)) {
				return;
			}
			const auto word = SafeSpots::Offer(a_player, self.downs);
			if (!word) {
				return;  // on with it next frame
			}
			spotLooked = a_now;
			if (offered && *offered == *word) {
				return;
			}
			if (!offered || offered->spot != word->spot || offered->shut != word->shut) {
				REX::INFO("Downed: with everybody down our player would start again {}{}", word->spot ? std::format("at ({:.0f},{:.0f},{:.0f})", word->at.x, word->at.y, word->at.z) : std::string{ "where they lie" },
					word->shut ? ", on this side of what shut behind them" : "");
			}
			offered = word;
			++offersSent;
			outgoing.push_back(Protocol::Encode(*word));
		}

		// A friend's stand-in within help range: they may be helping us up, and a crawl away would start that over.
		bool FriendNear(RE::PlayerCharacter* a_player)
		{
			for (const auto& info : RemotePlayers::List()) {
				if (info.actor && info.actor->GetParentCell() && info.actor->data.location.GetDistance(a_player->data.location) <= DownRules::HELP_RANGE) {
					return true;
				}
			}
			return false;
		}

		// Down, with the session's crawl rule: the player's movement input turns them and moves them a step, where the world
		// lets it (DownRules::Crawl). Their position goes to friends as it always does; their stand-in lies where they are.
		void CrawlFrame(RE::PlayerCharacter* a_player, bool a_paused, bool a_dead, Clock::time_point a_now)
		{
			const bool may = self.MayCrawl() && !a_dead;
			readsCrawl.store(may, std::memory_order_relaxed);
			// Seen crawling as their place changes, and let go of the moment they are helped up. Not in a frame, whose bones are others.
			CrawlPose::Allow(a_player, may && !Equipment::InPowerArmor(a_player));
			// Taken, not only read: without a new input step (a menu, the game in the background) the next frame has none.
			const auto input = crawlInput.exchange({});
			if (!self.WaitsForHelp()) {
				inputSeen = false;
			}
			if (!may) {
				crawledAt.reset();
				return;
			}
			if (!inputSeen && DownRules::Crawl::Pushed(input.x, input.y)) {
				inputSeen = true;  // once a down
				REX::INFO("Downed: crawl input while down ({:.2f}, {:.2f}); {}", input.x, input.y, InputFacts());
			}
			const float seconds = crawledAt ? std::chrono::duration<float>(a_now - *crawledAt).count() : 0.0f;
			crawledAt = a_now;
			const auto cell = a_player->GetParentCell();
			if (!cell || !a_player->Get3D()) {
				return;
			}
			using CharacterState = RE::IMovementState::CHARACTER_STATE;
			const auto                    state = static_cast<const RE::IMovementState&>(*a_player).DoGetCharacterState();
			const DownRules::Crawl::Facts facts{ .may = true,
				.x = input.x,
				.y = input.y,
				.seconds = seconds,
				.paused = a_paused,
				.inAir = state == CharacterState::kJumping || state == CharacterState::kInAir,
				.swimming = state == CharacterState::kSwimming,
				.inFurniture = static_cast<int>(a_player->DoGetSitSleepState()) != 0,
				.knockedOver = static_cast<RE::ActorState&>(*a_player).knockState != 0,
				.inScene = a_player->GetCurrentScene() != nullptr,
				.friendNear = DownRules::Crawl::Pushed(input.x, input.y) && FriendNear(a_player) };
			const auto move = DownRules::Crawl::Wanted(facts);
			const float heading = DownRules::Crawl::Turned(a_player->data.angle.z, move.turn);
			if (move.turn != 0.0f) {
				a_player->SetHeading(heading);
			}
			if (move.forward == 0.0f) {
				return;
			}
			const auto feet = a_player->data.location;
			const auto way = DownRules::Crawl::Along(heading, move.forward > 0.0f ? 1.0f : -1.0f);
			const auto at = [&](float a_along, float a_up) {
				return RE::NiPoint3{ feet.x + way[0] * a_along, feet.y + way[1] * a_along, feet.z + a_up };
			};
			const float step = std::fabs(move.forward);
			const float reach = step + DownRules::CRAWL_BODY + 1.0f;
			DownRules::Crawl::Probe probe;
			for (const float up : { DownRules::CRAWL_PROBE_LOW, DownRules::CRAWL_PROBE_HIGH }) {
				if (const auto wall = SolidAlong(cell, at(0.0f, up), at(reach, up)); wall && (!probe.wall || *wall < *probe.wall)) {
					probe.wall = wall;
				}
			}
			const auto ground = [&](float a_along) -> std::optional<float> {
				const auto hit = SolidAlong(cell, at(a_along, DownRules::CRAWL_PROBE_LOW), at(a_along, -DownRules::CRAWL_GROUND_REACH));
				return hit ? std::optional<float>{ feet.z + DownRules::CRAWL_PROBE_LOW - *hit } : std::nullopt;
			};
			if (!probe.wall) {  // a wall refuses the step whatever the ground
				probe.groundThere = ground(step);
				probe.groundAhead = ground(DownRules::CRAWL_AHEAD);
			}
			const auto verdict = DownRules::Crawl::Accept(feet.z, move.forward, probe);
			if (crawl.Count(verdict, move.forward)) {
				REX::INFO("Downed: crawl refused ({}; {} step(s) taken, {} refused)", DownRules::RefusedName(verdict.refused), crawl.steps, crawl.refused);
			}
			if (verdict.refused == DownRules::Crawl::Refused::kNone) {
				auto to = at(step, 0.0f);
				to.z = verdict.z;
				a_player->SetPosition(to, true);
			}
		}
	}

	namespace
	{
		// The game's bleed-out camera state (RE::CameraStates::kBleedout), which CommonLibF4 only names: a third-person state
		// with fields of its own. 1.11.240: its constructor is in the player camera's (+1025480, ID 2248326, from +1025CBF)
		// and its update (+101FB70, ID 2248253) reads them. tools/engine-audit/types/F4MPTypes.h has the same.
		struct BleedOutState : RE::ThirdPersonState
		{
			RE::NiMatrix3 view;      // 140: the camera's rotation by rows, the second where it looks
			float         distance;  // 170: from what it looks at, 200
		};
		static_assert(offsetof(BleedOutState, view) == 0x140);
		static_assert(offsetof(BleedOutState, distance) == 0x170);

		using UpdateStateFn = void (*)(RE::ThirdPersonState*, RE::BSTSmartPointer<RE::TESCameraState>&);
		constexpr REL::ID     BLEEDOUT_UPDATE{ 2248253 };  // +101FB70
		constexpr std::size_t UPDATE_SLOT = 0x0B;          // TESCameraState::Update
		UpdateStateFn         originalUpdate = nullptr;
		std::atomic<bool>     mayLook{ false };  // down and waiting for help (Frame)
		// The engine runs the camera's update on a thread of its own choosing, not always the main one (seen in the log), and
		// Frame ends the look on the main thread: everything from here to lookInput is read and written under lookLock.
		std::mutex            lookLock;
		DownRules::Look       look;  // turned by the camera's update, ended by Frame

		// What the look came to this down, for the log as it ends (LookFrame) and Describe.
		std::uint32_t lookInputs = 0;   // input steps with a look event
		std::uint32_t lookUpdates = 0;  // updates of the bleed-out camera while the player may look
		RE::NiPoint2  lookInput{};      // this frame's look input (InputHook), as the controls would have it

		using InputFn = void (*)(RE::BSInputEventReceiver*, const RE::InputEvent*);
		constexpr REL::ID PERFORM_INPUT{ 2234814 };  // PlayerControls::PerformInputProcessing, +DDBE50
		InputFn           originalInput = nullptr;

		// The step's look input, by its own events: a mouse's or stick's that the look handler takes as its own (its
		// ShouldHandleEvent: +DE2810, ID 2234918), in the values it would keep of them (+DDFAF0, ID 2234881; +DDFBB0,
		// ID 2234882), scaled by the game for the device and the player's sensitivity (+DDB1A0, ID 2234801, whose third
		// argument may be null).
		void ReadLook(RE::PlayerControls* a_controls, const RE::InputEvent* a_head)
		{
			const auto handler = a_controls->lookHandler;
			if (!handler || !handler->inputEventHandlingEnabled) {
				return;
			}
			RE::NiPoint2 input{};
			bool         any = false;
			for (auto event = a_head; event; event = event->next) {
				if (event->handled == RE::InputEvent::HANDLED_RESULT::kStop) {
					continue;
				}
				if (const auto mouse = event->As<RE::MouseMoveEvent>(); mouse && handler->ShouldHandleEvent(event)) {
					input = { static_cast<float>(mouse->mouseInputX), -static_cast<float>(mouse->mouseInputY) };
					any = true;
				} else if (const auto stick = event->As<RE::ThumbstickEvent>(); stick && handler->ShouldHandleEvent(event)) {
					input = { stick->xValue, stick->yValue };
					any = true;
				}
			}
			if (!any) {
				return;
			}
			using scale_t = void (*)(RE::PlayerControls*, RE::NiPoint2*, RE::NiPoint2*);
			static REL::Relocation<scale_t> scale{ REL::ID{ 2234801 } };
			scale(a_controls, &input, nullptr);
			std::scoped_lock l{ lookLock };
			lookInput = input;
			++lookInputs;
		}

		// The step's movement input for the crawl: the events the movement handler takes as its own (its ShouldHandleEvent:
		// +DE2930, ID 2234920, by the control map's user event, which is another while an input layer has movement off), in
		// the values it would keep of them (DownRules::CrawlInput; its buttons +DE00B0, ID 2234884, its stick +DE01B0,
		// ID 2234885). The down's own layer leaves movement on (+C83D3D: activate, jump and the view switch).
		void ReadCrawl(RE::PlayerControls* a_controls, const RE::InputEvent* a_head)
		{
			// CommonLibF4 only declares the class; it is the base with nothing added (0x20 bytes, made at +DDCD1F).
			const auto handler = reinterpret_cast<RE::PlayerInputHandler*>(a_controls->movementHandler);
			if (!handler || !handler->inputEventHandlingEnabled) {
				return;
			}
			DownRules::CrawlInput input;
			for (auto event = a_head; event; event = event->next) {
				if (event->handled == RE::InputEvent::HANDLED_RESULT::kStop) {
					continue;
				}
				if (const auto button = event->As<RE::ButtonEvent>(); button && handler->ShouldHandleEvent(event)) {
					input.Button(button->QUserEvent().c_str(), button->value, button->heldDownSecs);
				} else if (const auto stick = event->As<RE::ThumbstickEvent>(); stick && handler->ShouldHandleEvent(event)) {
					input.Stick(stick->xValue, stick->yValue);
				}
			}
			crawlInput.store(input.Get());
		}

		// The player's controls drop all input of a player whose life state is not alive (+DDBE50 at +DDBF61, before any
		// handler has it), after clearing the look and movement input (from +DDBE59), so both are always zero while down. The
		// look events are read here then for the camera's update below, and the movement events for the crawl (CrawlFrame),
		// with the host's rule only. The controls' own data stays as the game left it, so nothing else moves or turns the player.
		void InputHook(RE::BSInputEventReceiver* a_this, const RE::InputEvent* a_head)
		{
			originalInput(a_this, a_head);
			{
				std::scoped_lock l{ lookLock };
				lookInput = {};
			}
			crawlInput.store({});
			const bool looks = mayLook.load(std::memory_order_relaxed);
			const bool crawls = readsCrawl.load(std::memory_order_relaxed);
			if (!looks && !crawls) {
				return;
			}
			const auto controls = RE::PlayerControls::GetSingleton();
			if (!controls || controls->blockPlayerInput || GameStop::MenuMode().value_or(0) != 0) {
				return;
			}
			if (looks) {
				ReadLook(controls, a_head);
			}
			if (crawls) {
				ReadCrawl(controls, a_head);
			}
		}

		// The bleed-out camera's update, which never reads the look input: it keeps the direction it began with, or takes
		// another a quarter turn on when a wall is in the way. Down and waiting for help, the player's look input turns the
		// camera round them instead (DownRules::Look; InputHook has the input), as the third-person camera's update (+102CD50, ID 2248456)
		// hands it to its own look (+102F270, ID 2248475): the input times the look speed (+2F39408, ID 2664613) and the
		// frame's length (+339F434, ID 2703182). The rest is the original's own way of placing the camera: from what it
		// looks at (+1020170, ID 2248254) back along its direction, stopped by the world (+1028E20, ID 2248392, which moves
		// the place it is given in front of what is in the way), then onto the camera's root. A ragdoll's bleed-out camera
		// (no down of ours) and the way back to the view are the engine's alone.
		void UpdateHook(RE::ThirdPersonState* a_state, RE::BSTSmartPointer<RE::TESCameraState>& a_next)
		{
			originalUpdate(a_state, a_next);
			const bool may = mayLook.load(std::memory_order_relaxed);
			const auto camera = a_state->camera;
			const auto root = camera ? camera->cameraRoot.get() : nullptr;
			if (!root) {
				return;
			}
			static REL::Relocation<const float*> speed{ REL::ID{ 2664613 } };
			static REL::Relocation<const float*> frame{ REL::ID{ 2703182 } };
			const auto  state = static_cast<BleedOutState*>(a_state);
			const auto& shown = state->view[1];
			RE::NiPoint2 input{};
			bool         began = false;
			std::array<DownRules::Look::Direction, 3> axes{};
			{
				std::scoped_lock l{ lookLock };
				lookUpdates += may ? 1 : 0;
				input = std::exchange(lookInput, {});  // an update without a new input step turns nothing
				const bool before = look.Looking();
				if (!look.Turn(may, input.x, input.y, *speed * *frame, { shown.x, shown.y, shown.z })) {
					return;
				}
				began = !before;
				axes = look.Axes();
			}
			if (began) {
				REX::INFO("Downed: looking around while down (look input ({:.2f}, {:.2f}))", input.x, input.y);
			}
			for (std::size_t i = 0; i < axes.size(); ++i) {
				state->view[i] = RE::NiPoint4{ axes[i][0], axes[i][1], axes[i][2], 0.0f };
			}
			using focus_t = void (*)(RE::ThirdPersonState*, RE::NiPoint3*);
			using clip_t = bool (*)(RE::TESCamera*, const RE::NiPoint3*, RE::NiPoint3*, void**, const RE::NiPoint3*);
			static REL::Relocation<focus_t> focusOf{ REL::ID{ 2248254 } };
			static REL::Relocation<clip_t>  clip{ REL::ID{ 2248392 } };
			RE::NiPoint3 focus = root->local.translate;  // left as it is when the camera has nobody to look at
			focusOf(a_state, &focus);
			// That is the player's torso, on the ground: the camera would circle down there, in the player and the floor, and
			// the stop at the world would begin inside the ground. It circles a place over them.
			if (const auto player = RE::PlayerCharacter::GetSingleton(); const auto cell = player ? player->GetParentCell() : nullptr) {
				// On a slope the torso can be under the ground: then it is a place over the feet, which are on it.
				const auto         torso = focus;
				const RE::NiPoint3 over{ player->data.location.x, player->data.location.y, player->data.location.z + DownRules::LOOK_OVER_FEET };
				const bool         between = SolidAlong(cell, over, torso).has_value();
				bool               switched = false;
				{
					std::scoped_lock l{ lookLock };
					const bool       before = !began && look.OverFeet(false);
					const bool       overFeet = look.OverFeet(between);
					switched = overFeet && !before;
					if (overFeet) {
						focus = over;
					}
				}
				const auto ceiling = SolidAlong(cell, focus, { focus.x, focus.y, focus.z + DownRules::LOOK_LIFT + DownRules::LOOK_LIFT_ROOM });
				if (began || switched) {
					REX::INFO("Downed: the camera circles over the {} (torso {:.0f},{:.0f},{:.0f}, feet {:.0f},{:.0f},{:.0f}, something between {}, ceiling {})", switched ? "feet" : "torso",
						torso.x, torso.y, torso.z, over.x, over.y, over.z - DownRules::LOOK_OVER_FEET, between, ceiling ? std::format("{:.0f} up", *ceiling) : std::string{ "none" });
				}
				std::scoped_lock l{ lookLock };
				focus.z += look.Rise(*frame, ceiling);
			}
			const float  back = state->distance;
			RE::NiPoint3 place{ focus.x - axes[1][0] * back, focus.y - axes[1][1] * back, focus.z - axes[1][2] * back };
			void*        hit = nullptr;
			clip(camera, &focus, &place, &hit, nullptr);
			a_state->translation = place;
			root->local.rotate = state->view;
			root->local.translate = place;
			RE::NiUpdateData update;
			root->Update(update);
		}

		void InstallLook()
		{
			if (originalUpdate) {
				return;
			}
			const auto slot = RE::VTABLE::BleedoutCameraState[0].address() + sizeof(void*) * UPDATE_SLOT;
			const auto found = HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), BLEEDOUT_UPDATE.address());
			if (!HookChain::Note(found, "Downed: the bleed-out camera's update")) {
				REX::WARN("Downed: the bleed-out camera's update is not 1.11.240's (another plugin's patch?); no looking around while down");
				return;
			}
			originalUpdate = reinterpret_cast<UpdateStateFn>(found.target);  // set before the patch, so the hook never finds none
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&UpdateHook));
		}

		// Apart from the camera's: the crawl needs this one alone.
		void InstallInput()
		{
			if (originalInput) {
				return;
			}
			const auto inputSlot = RE::VTABLE::PlayerControls[0].address();  // slot 0: PerformInputProcessing
			const auto input = HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(inputSlot), PERFORM_INPUT.address());
			// Ours already there is ActivateWatch's (dev channel), which calls on the game's: this one is put in once only.
			if (input.holder != HookChain::Holder::kOurs && !HookChain::Note(input, "Downed: the player's input")) {
				REX::WARN("Downed: the player's input is not 1.11.240's (another plugin's patch?); no looking around and no crawling while down");
				return;
			}
			originalInput = reinterpret_cast<InputFn>(*reinterpret_cast<const std::uintptr_t*>(inputSlot));
			REL::WriteSafeData(inputSlot, reinterpret_cast<std::uintptr_t>(&InputHook));
		}

		// Whether the player may look around this frame; as that ends, what came of it is a look at the line.
		void LookFrame(bool a_may)
		{
			const bool       could = mayLook.exchange(a_may, std::memory_order_relaxed);
			std::scoped_lock l{ lookLock };
			if (a_may && !could) {
				lookInputs = 0;
				lookUpdates = 0;
			} else if (!a_may && could) {
				REX::INFO("Downed: looking around is over ({} look input(s), {} camera update(s), turned {}, hooks {} {})", lookInputs, lookUpdates, look.Looking(), originalUpdate != nullptr, originalInput != nullptr);
			}
			if (!a_may) {
				// The bleed-out camera's update may not run again before the next down, which begins from the engine's direction.
				look.Turn(false, 0.0f, 0.0f, 0.0f, {});
				lookInput = {};
			}
		}
	}

	bool Install()
	{
		InstallEssentialCondition();
		InstallSeatKept();
		InstallLook();
		InstallInput();
		InstallNotices();
		if (pushSites.load() != 0) {
			return true;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("Downed: no room for the camera's push hook ({} bytes free); a down started in the camera's way back is undone after it", trampoline.free_size());
			return false;
		}
		// Each call where 1.11.240 has it is hooked. The calls share the hook and so one original (HookChain::Pick). It is
		// the game's push while any call still has it, a call another plugin patched being left to it (the way back's net still
		// undoes a loop), or else that plugin's hook when it has every call (ours then goes in front of it and calls it). Each
		// call is whole on its own, as the hook changes only what that call pushes.
		const auto                                    push = CAMERA_PUSH.address();
		std::array<HookChain::Found, PUSH_SITES.size()> found{};
		std::array<std::uintptr_t, PUSH_SITES.size()>   at{};
		for (std::size_t i = 0; i < PUSH_SITES.size(); ++i) {
			at[i] = HookChain::Site(PUSH_SITES[i].function.id(), PUSH_SITES[i].offset, push);
			found[i] = HookChain::AtCall(at[i], push);
		}
		const auto pick = HookChain::Pick(found, push);
		if (pick) {
			originalPush = reinterpret_cast<PushFn>(*pick);  // set before the first patch, so the hook never finds none
		}
		std::uint32_t hooked = 0;
		for (std::size_t i = 0; i < PUSH_SITES.size(); ++i) {
			const auto& site = PUSH_SITES[i];
			if (!HookChain::Joins(found[i], pick)) {
				REX::WARN("Downed: the camera's push at +{:X} is not the call 1.11.240 has there (another plugin's patch?); left alone", site.function.offset() + site.offset);
				continue;
			}
			HookChain::Note(found[i], std::format("Downed: the camera's push at +{:X}", site.function.offset() + site.offset));
			trampoline.write_call<5>(at[i], &PushHook);
			++hooked;
		}
		pushSites = hooked;
		InstallGameLine();  // after the camera's push, which needs the trampoline's room more
		REX::INFO("Downed: the camera's push (+{:X}) keeps where a transition goes, not the transition, at {} of its {} calls", CAMERA_PUSH.offset(), hooked, PUSH_SITES.size());
		return hooked != 0;
	}

	namespace
	{
		// The movement keys and the jump off while our player gets up after a down (DownRules::Self::HoldsStill). The
		// engine's end of the down gives the controls back at once (+C83990's release of its input layer, +4FE860), so a
		// player holding a key walked off while the get-up still played, and in the friends' games their stand-in slid
		// along the ground in the downed pose (GitHub #681). A layer of our own, as the engine's is gone by then. No save
		// is made meanwhile (HoldsSaves). Main thread.
		void HoldStill(bool a_hold)
		{
			static bool                                        held = false;
			static RE::BSTSmartPointer<RE::BSInputEnableLayer> layer;
			if (held == a_hold) {
				return;
			}
			const auto manager = RE::BSInputEnableManager::GetSingleton();
			if (!manager || (!layer && !manager->AllocateNewLayer(layer, "F4Multiplayer get-up")) || !layer) {
				return;
			}
			using User = RE::UserEvents::USER_EVENT_FLAG;
			constexpr auto user = static_cast<User>(std::to_underlying(User::kMovement) | std::to_underlying(User::kJumping));
			manager->EnableUserEvent(layer->layerID, user, !a_hold, RE::UserEvents::SENDER_ID::kScript);
			held = a_hold;
			REX::INFO("Downed: movement {} the get-up", a_hold ? "held for" : "given back after");
		}
	}

	void Frame(bool a_withFriends)
	{
		const auto player = Player();
		if (!player) {
			return;
		}
		// The rules in force: revive turned off while we are down waits until we are up (DownRules::Self::SetRules).
		if (!WorldSync::InWorld()) {
			return;  // a loading screen: nothing of the down changes, and the stand-ins are not there to help
		}
		const bool enabled = self.GetRules().revive && a_withFriends && Available();
		const auto now = Clock::now();
		const bool fighting = player->IsInCombat();
		// A stand-up while the console is open, or just after it closed, is the player's own command (DownRules::Facts).
		if (OpenMenus::Open(OpenMenus::Menu::kConsole)) {
			consoleSeenAt = now;
		}
		const bool console = consoleSeenAt && now - *consoleSeenAt < CONSOLE_GRACE;
		// On the ground, or up until the get-up has played out.
		const bool afterDown = self.Now() != DownRules::Self::Phase::kUp || self.Settling();
		// What a down left on is looked for every frame (DownRules::Self: a loop, or a bleed-out camera or layer left up and
		// settled); the layer, which is read under the input manager's lock, every frame only around a down, otherwise
		// four times a second.
		if (afterDown || !layerReadAt || now - *layerReadAt >= LAYER_READ_EVERY) {
			layerSeen = BleedOutLayer();
			layerReadAt = now;
		}

		// The reference's own essential setting: a script's "essential" (DiMA's memories) keeps downed mode out of the way
		// (DownRules::Self), a "not essential" left behind is taken away (NotEssentialLeft, below).
		enabledLast = enabled;
		TakeMarks(player, enabled);
		const auto             essentialOverride = EssentialOverrideOf(player);
		const DownRules::Facts facts{ .enabled = enabled,
			.essential = essential,
			.down = InEssentialDown(player),
			.dead = Dying(player),
			.paused = GamePaused(),
			.inCombat = fighting,
			.console = console,
			.knockedOver = static_cast<RE::ActorState&>(*player).knockState != 0,
			.sneaking = player->IsSneaking(),
			.bleedOutCamera = BleedOutCamera(),
			.bleedOutLayer = layerSeen,
			.cameraLoop = CameraLoop(),
			.inTransition = InTransition(),
			.keptEssential = essentialOverride == DownRules::EssentialOverride::kEssential,
			.nobodyLeft = enabled && RemotePlayers::NobodyLeftToHelp(),
			// Without our offer sent, too: a ragdoll or the search for the spot holds it back, and the last to fall has nobody left from
			// the first frame. START_WAIT bounds it.
			.startMayCome = enabled && starts.Left(now),
			.landed = self.Now() != DownRules::Self::Phase::kMoving || SafeSpots::MoveFrame(player, now),
			.gameDownTime = essentialOverride == DownRules::EssentialOverride::kEssential ? GameDownTime() : DownRules::GAME_DOWN_TIME };
		const auto step = self.Frame(facts, now);
		PublishHold();  // before Apply: going down asks for the rule's autosave there (AutoSave::OnWentDown)
		// The view the player has while up and out of any down, for a camera loop (FixCamera) to go back to.
		if (const auto camera = !afterDown && !facts.down ? RE::PlayerCamera::GetSingleton() : nullptr; camera && camera->currentState) {
			const auto current = camera->currentState.get();
			if (current == camera->cameraStates[RE::CameraStates::kFirstPerson].get()) {
				lastView = DownRules::Camera::FIRST_PERSON;
			} else if (current == camera->cameraStates[RE::CameraStates::k3rdPerson].get()) {
				lastView = DownRules::Camera::THIRD_PERSON;
			}
		}
		Apply(player, step);
		if (!self.WaitsForHelp()) {
			WithdrawDownNotices();
		}
		if (!enabled && !essential && self.Now() == DownRules::Self::Phase::kUp) {
			GiveMarksBack(player);
		}
		HoldStill(self.HoldsStill(facts.dead));
		if (self.Now() != DownRules::Self::Phase::kMoving) {
			SafeSpots::StopMove();
			if (std::exchange(tellStart, false) && self.IsDown()) {
				REX::INFO("Downed: at the new start ({:.0f},{:.0f},{:.0f}){}", player->data.location.x, player->data.location.y, player->data.location.z, facts.landed ? "" : ", though the move did not come in time");
				Hud::Notify(Text::Get(facts.landed ? "down.group" : "down.group_here"));
			}
		}
		const bool up = self.Now() == DownRules::Self::Phase::kUp && !facts.down;
		if (enabled && self.GetRules().groupRestart && (up || self.WaitsForHelp())) {
			SafeSpots::Walk(player, now, up);
		}
		OfferStart(player, facts, now);
		// A script's "not essential" left on our character outweighs the flag Apply sets: taken away once it has stood.
		if (notEssentialLeft.Frame(essential && !Dying(player), essentialOverride, now)) {
			ClearNotEssential(player);
		}

		// The camera's trail after a down's far first read (Apply): this frame's read.
		if (cameraTrailLeft > 0 && !step.wentDown) {
			--cameraTrailLeft;
			++cameraTrailFrame;
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - cameraTrailSince).count();
			REX::INFO("Downed: the camera {} frame(s), {} ms after the down's far first read: {}; {}", cameraTrailFrame, ms, CameraFacts(player), DrawnFrom());
		}
		// Dev (rules cut on): up again, or getting up, and the camera in its transition back to the view: ended at once.
		if (helpUpCut && afterDown && !InEssentialDown(player) && InTransition()) {
			CutTransition(player);
		}

		// The last friend left (or the connection dropped) while down: the down goes on to its clock, said once.
		if (!self.WaitsForHelp()) {
			friendsGoneTold = false;
		} else if (hadFriends && !enabled && !step.wentDown && !friendsGoneTold) {
			friendsGoneTold = true;
			Hud::Notify(Text::Format("down.friends_gone", { { "n", self.BleedOutSecondsLeft(now) } }));
		}
		hadFriends = enabled;

		// With the teleport key off, Party doesn't see the hold: watch the fallback key here.
		if (self.WaitsForHelp() && Config::Get().keyTeleport == 0) {
			const bool held = Hotkeys::Held(DEFAULT_GIVE_UP_KEY);
			if (held && !giveUpHeld) {
				giveUpHeldSince = now;
			} else if (held && now - giveUpHeldSince >= GIVE_UP_HOLD) {
				self.GiveUp();
			}
			giveUpHeld = held;
		}

		CrawlFrame(player, facts.paused, facts.dead, now);
		LookFrame(self.WaitsForHelp() && !facts.dead);

		// Only while up: helping is reset meanwhile, so being down for a moment does not count toward it (the game's own
		// down of a player a script keeps essential too).
		HelpFriends(player, DownRules::MayHelp(a_withFriends, self.Now(), facts.dead, facts.down), fighting, now);
	}

	void SetRules(const Protocol::SessionRules& a_rules, std::uint64_t a_session)
	{
		const auto rules = DownRules::Rules::From(a_rules);
		self.SetRules(rules, a_session);
		helper.SetRules(rules);
		if (self.RulesWaiting()) {
			REX::INFO("Downed: new rules while we are down; they apply once we are up");
		}
	}

	bool IsDown()
	{
		return self.IsDown();
	}

	void OnDataReady()
	{
		const auto data = RE::TESDataHandler::GetSingleton();
		if (!originalEssential || !data) {
			return;
		}
		// Every magic effect's own conditions, and those of each spell's, item's and enchantment's use of one.
		for (const auto effect : data->GetFormArray<RE::EffectSetting>()) {
			essentialTests += effect ? MarkEssentialTests(effect->conditions) : 0;
		}
		const auto uses = [](const auto& a_items) {
			for (const auto item : a_items) {
				if (!item) {
					continue;
				}
				for (const auto use : item->listOfEffects) {
					essentialTests += use ? MarkEssentialTests(use->conditions) : 0;
				}
			}
		};
		uses(data->GetFormArray<RE::SpellItem>());
		uses(data->GetFormArray<RE::AlchemyItem>());
		uses(data->GetFormArray<RE::EnchantmentItem>());
		REX::INFO("Downed: {} condition(s) of magic effects ask for an essential actor; about our player, essential by downed mode alone, they are told no", essentialTests);
	}

	bool HoldsSaves()
	{
		return holdsSaves.load(std::memory_order_acquire);
	}

	bool DownForScript()
	{
		const auto player = Player();
		return player && self.Now() == DownRules::Self::Phase::kUp && InEssentialDown(player) && KeptEssentialNow();
	}

	bool WaitsForHelp()
	{
		return self.WaitsForHelp();
	}

	void GiveUp()
	{
		self.GiveUp();
	}

	void ApplyRevive(const Protocol::Revive& a_revive)
	{
		const auto player = Player();
		const auto now = Clock::now();
		if (!player) {
			return;
		}
		// Only from a friend beside us (DownRules::HelpFromBeside): each help-up uses one of our revives. One aboard our bird is,
		// wherever their own game flies it.
		const auto beside = RemotePlayers::PositionOf(a_revive.playerId);
		if (!Rides::RidesWithUs(a_revive.playerId) && !DownRules::HelpFromBeside(beside ? std::optional{ beside->GetDistance(player->data.location) } : std::nullopt)) {
			if (farHelpLogged.insert(a_revive.playerId).second) {
				REX::WARN("Downed: a help-up from player {} ignored: they are {} (said once a player)", a_revive.playerId,
					beside ? std::format("{:.0f} units away", beside->GetDistance(player->data.location)) : std::string{ "not in our cell" });
			}
			return;
		}
		// Stood up by the next Frame (DownRules::Self's standUp), once a knock-down is over.
		if (!self.Revive(now)) {
			return;
		}
		PublishHold();
		const auto name = RemotePlayers::NameOf(a_revive.playerId);
		REX::INFO("Downed: helped up by player {}", a_revive.playerId);
		Hud::Notify(Text::Format("down.helped_you", { { "player", name.empty() ? Text::Get("party.a_friend") : name } }));
		// The host's limits, so the next lethal hit is no surprise.
		const auto after = self.AfterRevive(now);
		if (after.lastRevive) {
			REX::INFO("Downed: that was the last revive for now");
			Hud::Notify(Text::Get("down.last_revive"));
		} else if (const int left = self.RevivesLeft(now); left > 0) {
			Hud::Notify(Text::Format("down.revives_left", { { "n", left } }));
		}
		if (after.cooldownSeconds > 0) {
			Hud::Notify(Text::Format("down.cooldown", { { "n", after.cooldownSeconds } }));
		}
		// The next lethal hit may kill outright now: and a death loads the newest save.
		if (const auto warning = AutoSaveRules::DeathWarning({ .lastRevive = after.lastRevive, .cooldownSeconds = after.cooldownSeconds }); !warning.empty()) {
			Hud::Notify(Text::Get(warning));
		}
	}

	void StartAgain(const Protocol::GroupDown& a_msg)
	{
		const auto player = Player();
		const auto now = Clock::now();
		if (a_msg.kind != Protocol::GroupDown::kStart) {
			return;
		}
		if (!player || !WorldSync::InWorld()) {
			offered.reset();  // the server's word is used up: ours is said again if they still lie there
			spotLooked.reset();
			return;
		}
		if (!self.MayStartAgain(a_msg.number)) {
			REX::INFO("Downed: the group starts again, but not our player any more (down {}, ours is {}): nothing to do", a_msg.number, self.downs);
			return;
		}
		const auto            place = SafeSpots::PlaceOf(player);
		const SafeSpot::Point at{ a_msg.at.x, a_msg.at.y, a_msg.at.z };
		// In a vertibird's seat they get up where they sit: it falls with nobody, and a spot on the way there may be far below it.
		const bool            rides = Rides::WeRide();
		const bool            moves = a_msg.spot && !rides && place && place->cell == a_msg.cell && place->worldspace == a_msg.worldspace && SafeSpots::Loaded(player, at);
		if (!self.StartAgain(a_msg.number, moves, now)) {
			return;
		}
		PublishHold();
		starts.Began(now);
		if (moves) {
			REX::INFO("Downed: everybody is down: our player starts again at ({:.0f},{:.0f},{:.0f}) ({} in a row)", at.x, at.y, at.z, starts.Row());
			SafeSpots::Clear();  // the way begins anew at the spot: no walk leads there from here
			SafeSpots::Move(at, a_msg.heading);
			tellStart = true;
		} else {
			REX::INFO("Downed: everybody is down: our player gets up where they lie ({} in a row{})", starts.Row(), rides ? "; in a vertibird's seat" : a_msg.spot ? "; the spot is not loaded here" : "");
			Hud::Notify(Text::Get("down.group_here"));
		}
	}

	void SetFriendDown(std::uint32_t a_id, bool a_down)
	{
		helper.SetFriendDown(a_id, a_down);
		if (!a_down) {
			farDownTold.erase(a_id);  // told again on their next down
		}
	}

	void OnPlayerLeft(std::uint32_t a_id)
	{
		helper.Left(a_id);
		farDownTold.erase(a_id);
	}

	void OnBeforeSave()
	{
		// Neither flag may end up in the save; while down, OnAfterSave sets both again (and Frame, should it not come).
		lastSaveAt = Clock::now();
		if (const auto player = RE::PlayerCharacter::GetSingleton()) {
			if (const auto npc = player->GetNPC()) {
				marksHeld.Drop(MarksOf(npc));  // a console's word and its save may come in one frame
			}
			SetEssential(player, false);
			if (self.IsDown()) {
				SetStayDown(player, false);
			}
			GiveMarksBack(player);  // the save holds them as it did before we came
		}
	}

	void OnAfterSave()
	{
		// At once, not at the next frame of ours: the engine's own update may come first, and with the stay-down flag
		// off it stands a downed player up.
		const auto player = Player();
		if (!player || !self.IsDown()) {
			return;
		}
		TakeMarks(player, enabledLast);  // given back for the save
		SetEssential(player, true);
		if (self.WaitsForHelp()) {
			SetStayDown(player, true);
		}
	}

	void OnGameLoaded()
	{
		CrawlPose::OnGameLoaded();
		SafeSpots::Clear();
		SafeSpots::StopMove();
		starts.Clear();
		offered.reset();
		spotLooked.reset();
		tellStart = false;
		stayDownOurs = false;  // the character's flags are the save's now
		// A save made while down (the flags were cleared for it): without the essential flag the
		// game would finish the player off. Stand them up instead, as if helped (the next Frame).
		const auto player = Player();
		if (self.Loaded(player && InEssentialDown(player), Clock::now())) {
			SetEssential(player, true);
			REX::INFO("Downed: loaded a save with the player down; getting them up");
		}
		PublishHold();
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void Reset()
	{
		CrawlPose::LetGo();
		HoldStill(false);
		helper.Clear();
		farDownTold.clear();
		outgoing.clear();
		SafeSpots::Clear();
		starts.Clear();
		offered.reset();
		spotLooked.reset();
		tellStart = false;  // a move on its way still ends, unsaid
	}

	void SetHelpUpCut(bool a_on)
	{
		if (a_on != helpUpCut) {
			REX::INFO("Downed: a get-up's camera transition is {} (dev rules cut)", a_on ? "ended at once from now on" : "left to run again");
		}
		helpUpCut = a_on;
	}

	bool CrawlRule()
	{
		return self.GetRules().crawl;
	}

	std::string Describe()
	{
		const auto now = Clock::now();
		std::scoped_lock l{ lookLock };
		return std::format("downed: essential={} marksTaken={} marksHeld={} recoveriesBack={} essentialAnswers={} essentialTests={} notEssentialCleared={} keptEssential={} keptUps={} down={} waits={} downs={} revives={} bleedOuts={} everybodyDown={} killRetries={} standUps={} putDowns={} standUpAsks={} getUps={} unsneaks={} graphSneakStops={} downFinishes={} strayEnds={} cameraFixes={} transitionEnds={} pushesKept={} pushSites={} helped={} friendsDown={} revivesLeft={} cooldown={} rulesWaiting={} cameraTrails={} helpUpCut={} helpUpCuts={} | together={} movesLost={} offersSent={} inARow={} way={} | crawl: may={} reads={} steps={} refused={} last={} distance={:.0f} | look: hooked={} may={} inputs={} updates={} looks={} yaw={:.2f} pitch={:.2f} | {} | {}",
			essential.load(), marksHeld.taken, marksHeld.Any(), recoveriesBack, essentialAnswers.load(std::memory_order_relaxed), essentialTests, notEssentialLeft.cleared, KeptEssentialNow(), self.keptUps, self.IsDown(), self.WaitsForHelp(), self.downs, self.revives, self.bleedOuts, self.everybodyDowns, self.killRetries, self.standUps, self.putDowns, self.standUpAsks, self.getUps, self.unsneaks, self.graphSneakStops, self.downFinishes, self.strayEnds, self.cameraFixes, self.transitionEnds, pushesKept.load(std::memory_order_relaxed), pushSites.load(std::memory_order_relaxed), helper.helped,
			helper.FriendsDown(), self.RevivesLeft(now), self.InCooldown(now), self.RulesWaiting(), cameraTrails, helpUpCut, helpUpCuts, self.startsAgain, self.movesLost, offersSent, starts.Row(), SafeSpots::Kept(), self.MayCrawl(), readsCrawl.load(std::memory_order_relaxed), crawl.steps, crawl.refused, DownRules::RefusedName(crawl.Last()),
			crawl.distance, originalUpdate != nullptr && originalInput != nullptr, mayLook.load(std::memory_order_relaxed), lookInputs, lookUpdates, look.looks, look.Yaw(), look.Pitch(), InputFacts(), CameraFacts(Player()));
	}
}
