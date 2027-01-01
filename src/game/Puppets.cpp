#include "Text.h"
#include "game/Party.h"
#include "game/Puppets.h"
#include "game/PassengerSeat.h"
#include "Runtime.h"

#include "game/ActionState.h"
#include "game/AimPoint.h"
#include "game/ArmPose.h"
#include "game/ClickWatch.h"
#include "game/ConsoleQueue.h"
#include "game/CrawlPose.h"
#include "game/CreatureGait.h"
#include "game/DrawMatch.h"
#include "game/EngineDrive.h"
#include "game/Equipment.h"
#include "game/DownRules.h"
#include "game/FrameClock.h"
#include "game/Gait.h"
#include "game/GraphChannels.h"
#include "game/HavokGuard.h"
#include "game/HookChain.h"
#include "game/IdleRelease.h"
#include "game/JumpTell.h"
#include "game/MotionDrive.h"
#include "game/MoveSync.h"
#include "game/PackageRelease.h"
#include "game/PressPast.h"
#include "game/PuppetCombat.h"
#include "game/Papyrus.h"
#include "game/RealTime.h"
#include "game/Rides.h"
#include "game/SaveGuard.h"
#include "game/StandInTime.h"
#include "game/StandInMove.h"
#include "game/StandInEffects.h"
#include "game/StandInSpells.h"
#include "game/StandInVoice.h"
#include "game/SubgraphSwitch.h"
#include "game/Trades.h"
#include "game/WorldSync.h"

#include "MainThread.h"
#include "Protocol.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <numbers>
#include <optional>
#include <vector>

// kernel32: which caller ran the movement step (MoveStepHook).
extern "C" {
__declspec(dllimport) unsigned short __stdcall RtlCaptureStackBackTrace(unsigned long a_skip, unsigned long a_count, void** a_frames, unsigned long* a_hash);
}

namespace Puppets
{
	namespace
	{
		// Actor::Update vtable slot (see RE/A/Actor.h).
		constexpr std::size_t UPDATE_INDEX = 0xCF;
		// TESObjectREFR::UpdateAnimation(float), Actor's override in the same vtable (RE/T/TESObjectREFR.h).
		constexpr std::size_t UPDATE_ANIMATION_INDEX = 0x9F;
		// Actor::UpdateCombat, the engine's combat behaviour tree step (RE/A/Actor.h; +CD0310 in 1.11.240, no direct caller).
		constexpr std::size_t UPDATE_COMBAT_INDEX = 0xFF;
		// TESObjectREFR::ApplyMovementDelta(float, const NiPoint3A&, const NiPoint3&), Actor's override in the same vtable
		// (RE/T/TESObjectREFR.h): how the engine's movement controller walks an actor (StandInMove.h).
		constexpr std::size_t APPLY_MOVEMENT_INDEX = 0xAD;

		// The engine periodically re-evaluates AI packages, so the idle package is re-applied.
		constexpr auto IDLE_REFRESH = 2s;

		// What the engine's Speed and Direction channels read from an actor's process (GraphChannels.h).
		struct Channels
		{
			float speed = 0.0f;  // MiddleHighProcessData::desiredSpeed
			float angle = 0.0f;  // MiddleHighProcessData::rotation.z: radians against its facing
		};

		// How a puppet's legs reach its graph (SetLegs, dev: puppetlegs; GraphChannels::Legs).
		std::atomic<GraphChannels::Legs> legsMode{ GraphChannels::Legs::kEvents };
		std::atomic<bool>                sneakSpeed{ true };  // dev: sneakwalk (SetSneakWalk)
		// puppetlegs events: the move events sent to puppets' graphs, and of those taken (dev: puppetlegs).
		std::atomic<std::uint32_t>       wayTold{ 0 };
		std::atomic<std::uint32_t>       wayTaken{ 0 };
		// Set-offs a puppet's graph refused and acted on all the same, found by MoveSync::Drive's set-off check (dev: puppetlegs).
		std::atomic<std::uint32_t>       setOffsFound{ 0 };

		// Gives a_actor's process what its graph's channels are to write over the graph's Speed and Direction on its next
		// animation update. With puppetlegs thaw (a4c3feb28, kept to compare on the rig) it also clears the movement
		// controller's hold of both, which made things worse (GraphChannels.h). Its process's own fields: no lock.
		void Feed(RE::Actor* a_actor, const Channels& a_channels)
		{
			const auto process = a_actor->currentProcess;
			if (!process) {
				return;
			}
			if (const auto middle = process->middleHigh) {
				middle->desiredSpeed = a_channels.speed;
				middle->rotation.z = a_channels.angle;
			}
			if (GraphChannels::Thaws(legsMode.load(std::memory_order_relaxed))) {
				if (const auto high = process->high) {
					high->freezeGraphLocomotionChannels = false;
				}
			}
		}

		// puppetlegs thaw only: the graph's own holds of its Speed and Direction channels (bFreezeSpeedUpdate,
		// bFreezeDirectionUpdate: GraphChannels.h) set false every update. A graph without them takes neither write.
		void Thaw(RE::IAnimationGraphManagerHolder* a_graph)
		{
			static const RE::BSFixedString& freezeSpeedVar = *new RE::BSFixedString{ "bFreezeSpeedUpdate" };
			static const RE::BSFixedString& freezeDirectionVar = *new RE::BSFixedString{ "bFreezeDirectionUpdate" };
			a_graph->SetGraphVariableBool(freezeSpeedVar, false);
			a_graph->SetGraphVariableBool(freezeDirectionVar, false);
		}

		// One of the engine's bound graph channels as its code lays it out (GraphChannels.h: read in its update 0x140CC3930 /
		// 0x140CC3B10 and polls): only the Direction and Speed channels are ever touched through this, found by their vtables.
		struct ChannelView
		{
			std::uintptr_t     vtable;
			std::uint32_t      refs;
			std::uint32_t      pad0C;
			RE::BSFixedString  variable;  // the graph variable it is bound to
			float              value;     // what it last gave the graph
			std::uint32_t      pad1C;
			float              last;      // its poll's kept value: what a held poll writes again
			float              extra;     // Speed: the scale its speed is divided by; Direction: its last freeze flag (a byte)
			RE::Actor*         actor;
		};
		static_assert(offsetof(ChannelView, value) == 0x18);
		static_assert(offsetof(ChannelView, last) == 0x20);
		static_assert(offsetof(ChannelView, actor) == 0x28);
		static_assert(sizeof(ChannelView) == 0x30);

		struct LegChannels
		{
			ChannelView* direction = nullptr;
			ChannelView* speed = nullptr;
		};

		// Calls a_with(LegChannels&) with a_actor's Direction and Speed channels (either may be null), under its graph
		// manager's update lock (the one the engine's own variable writes take); false when it has no manager.
		template <class F>
		bool WithLegChannels(RE::Actor* a_actor, F&& a_with)
		{
			const auto holder = static_cast<RE::IAnimationGraphManagerHolder*>(a_actor);
			RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
			if (!holder->GetAnimationGraphManagerImpl(manager) || !manager) {
				return false;
			}
			static const auto directionVtable = RE::VTABLE::BSTAnimationGraphDataChannel_Actor_float_ActorDirectionChannel_[0].address();
			static const auto speedVtable = RE::VTABLE::BSTAnimationGraphDataChannel_Actor_float_ActorSpeedChannel_[0].address();
			RE::BSAutoLock<RE::BSSpinLock> locker(manager->updateLock);
			LegChannels found;
			for (const auto* channels : { &manager->boundChannel, &manager->bumpedChannel }) {
				for (std::uint32_t i = 0; i < channels->size(); ++i) {
					const auto view = reinterpret_cast<ChannelView*>((*channels)[i].get());
					if (!view || view->actor != a_actor) {
						continue;
					}
					if (view->vtable == directionVtable && !found.direction) {
						found.direction = view;
					} else if (view->vtable == speedVtable && !found.speed) {
						found.speed = view;
					}
				}
			}
			a_with(found);
			return true;
		}

		// puppetlegs channel and all: each of a_actor's two channels keeps our value, as last written and as its poll's last,
		// so its next poll gives the graph ours whether a hold keeps the last value (the agent's, GraphChannels.h) or it reads
		// the process (fed the same). The Speed channel's kept value is the speed over its scale, as its poll keeps it.
		void KeepChannels(RE::Actor* a_actor, const Channels& a_channels)
		{
			const float direction = GraphChannels::DirectionOf(a_channels.angle);
			WithLegChannels(a_actor, [&](LegChannels& a_found) {
				if (a_found.direction) {
					a_found.direction->last = direction;
					a_found.direction->value = direction;
				}
				if (a_found.speed) {
					const float scale = std::isfinite(a_found.speed->extra) && a_found.speed->extra > 0.0f ? a_found.speed->extra : 1.0f;
					a_found.speed->last = a_channels.speed / scale;
					a_found.speed->value = a_channels.speed / scale;
				}
			});
		}

		// The engine's AIProcess queue of actions for the channels' functor to perform (0x140CFE9D0; GraphChannels.h).
		void QueueAction(RE::AIProcess* a_process, std::int32_t a_action)
		{
			using func_t = void (*)(RE::AIProcess*, const std::int32_t&);
			static REL::Relocation<func_t> queue{ REL::ID(2231778) };  // +CFE9D0
			queue(a_process, a_action);
		}

		// One frame of a puppet the engine's movement step moved with our step (MoveStepHook): where its path was then, the
		// way and speed it was driven, its path's heading, the time since its step before, how far the body was off, and the
		// engine frame it was in (FrameClock::Raw::lastTime): the update that follows takes only its own frame's.
		struct EngineFrame
		{
			MotionDrive::Vec target;
			MotionDrive::Vec velocity;
			float            heading = 0.0f;
			float            dt = 0.0f;
			float            error = 0.0f;
			std::uint64_t    frame = 0;
		};

		// Our step for the engine's movement call (MoveStepHook sets it, ApplyMovementDeltaHook takes it): the world step and the
		// path's heading it is turned to.
		struct EngineAsk
		{
			MotionDrive::Vec delta;
			float            heading = 0.0f;
			bool             move = true;  // false: no movement call at all (the frame's second call)
		};

		struct Puppet
		{
			Kind                                  kind = Kind::kPlayer;
			std::uint32_t                         formId = 0;  // to tell a freed actor's address apart from a new actor
			std::uint32_t                         originalFlags = 0;  // SUPPRESSED_BEHAVIOR bits the actor had before
			Motion                                target;
			bool                                  hasTarget = false;
			bool                                  moving = false;  // locomotion graph is in its moving state
			Gait::Kind                            gait = Gait::Kind::kWalk;  // the gait its graph was last told (Gait.h)
			float                                 gaitSpeed = 0.0f;           // the smoothed speed it goes by
			Gait::WalkPace                        walkPace;                   // a stand-in: its friend's run toggle at a walk's pace (Gait.h)
			std::int32_t                          range = -1;  // the gait a dog's graph was last told (CreatureGait.h), -1 none
			std::int32_t                          creatureState = -1;  // the locomotion state another creature's graph was last told (MirrorGait.h), -1 none
			GaitGraph                             graph;      // which locomotion graph it has (GaitGraphOf), asked again while it had none
			std::chrono::steady_clock::time_point gaitAt{};
			std::uint8_t                          appliedFlags = 0;  // flags whose animation events were sent (kInAir: a jump or fall told, not landed)
			JumpTell::Air                         jumpAir;           // its friend's time off the ground by their states (JumpTell.h)
			ActionState::Track                    swim;              // its graph asked into and out of the swim as its owner's state says (DriveAnimation)
			ActionState::Track                    drink;             // ... and into and out of a drink from water
			std::chrono::steady_clock::time_point drinkUntil{};      // its friend drinks until then, as far as was heard (SetDrinking)
			std::chrono::steady_clock::time_point aiUntil{};        // the engine's own update (with AI) runs until then: furniture use (power armor) needs it
			std::chrono::steady_clock::time_point nextIdleRefresh{};
			std::chrono::steady_clock::time_point nextDrawAttempt{};
			bool                                  redraw = false;  // holster (if drawn) and draw again
			DrawMatch::Track                      draw;            // asks to match its friend's weapon drawn or not (MatchWeaponDrawn)
			ClickRates::Own                       drawClicks;      // ... of them, those in its own window: one puppet asked over and over is a repeating sound (ClickWatch)
			IdleRelease::Gate                     idleRelease;     // a mirrored NPC held by an idle (see ReleaseIdle)
			std::uint32_t                         idleStops = 0;   // stops sent, and taken by the graph (dev: mirror)
			std::uint32_t                         idleStopsTaken = 0;
			std::uint32_t                         idleGiveUps = 0;   // stuck spells whose stops all went unheeded
			std::chrono::steady_clock::time_point nextResync{};      // DriveAnimation tells the graph again then whether it moves
			std::chrono::steady_clock::time_point setOffCheck{};     // ... and until then a set-off it refused, every frame (MoveSync::SET_OFF_CHECK)
			std::uint32_t                         resyncsTaken = 0;  // of those, taken: the graph was in the other state (dev: mirror)
			SubgraphSwitch::Wait                  switchWait;        // its weapon switch, taken and waiting for its graph (FinishSubgraphSwitches)
			std::uint32_t                         seatExits = 0;     // stood up out of furniture (see ReleaseIdle)
			bool                                  held = false;      // held for furniture: neither placed nor driven (see Hold)
			bool                                  carried = false;   // held, and carried by a vertibird (see Carry)
			bool                                  down = false;      // lying down for its downed friend: placed, not driven (see SetDown)
			// A mirrored NPC laid down with its runner's (SetNpcDown): its reference's essential override as it was before ours
			// (CopyDown::Override: 0 none, 1 essential, 2 not), put back when it gets up or is let go; none while we hold none.
			std::optional<std::uint8_t>           npcOverride;
			std::chrono::steady_clock::time_point sneakRetell{};     // up from that: its sneak is told again then, whatever was sent (SetDown)
			bool                                  forceSetUp = false;  // its graph set up on its next update whatever the engine says (ForceGraphSetUp)
			std::uint32_t                         setUps = 0;        // its graph set up by us (SetUpRebuiltGraph): dev
			std::optional<Put>                    put;               // dev (trace): where its update last put it, and when
			bool                                  putLast = false;   // its last update was ours and put it at put (not held, not its own AI)
			EngineMoves                           engineMoves;       // net status: found elsewhere than it was put (CheckEngineMoved)
			Pushes                                pushes;            // dev: the physics' places left out (ControllerPlaceHook)
			// Gliding (Drive::kGlide, MotionDrive.h): its drive, its legs' Direction and the cell it was driven in; how often it
			// was put on its path instead (its first frame, a stall, far off), and how far off its path it last was (dev).
			MotionDrive::State                    drive;
			MotionDrive::Legs                     legs;
			std::uint32_t                         driveCell = 0;
			std::uint32_t                         placements = 0;
			float                                 driveError = 0.0f;
			// Its animation's step (UpdateAnimationHook): the scale it was last stepped by, how many of its steps were scaled,
			// and the scale last logged for it in the spell of scaled steps that one is of (scaleSpell).
			float                                 stepScale = 1.0f;
			std::uint32_t                         scaledSteps = 0;
			float                                 loggedScale = 1.0f;
			std::uint32_t                         loggedSpell = 0;
			StandInVoice::Track                   voice;  // a stand-in's own lines, found and ended (Quiet)
			StandInMove::Tally                    engineTally;  // the engine's movement calls since our last update (ApplyMovementDeltaHook)
			// The speed and movement direction its last update gave its process for the graph's channels (GraphChannels.h),
			// put back after the engine's movement feedback writes over them (ApplyMovementDeltaHook); none: not fed.
			std::optional<Channels>               fed;
			// Crouched with its weapon away as DriveAnimation last found it: its graph's Speed is then the one its owner's own graph
			// plays at that pace (Gait::GraphSpeed), written after the channels (PostChannelsHook).
			bool                                  sneakWeaponAway = false;
			StandInMove::Air                      air;  // in the air by its friend's states, or just landed (engine air)
			// What its post-channel functor saw since our last update (PostChannelsHook; the probe's): how often it ran, and as it
			// last ran the process's hold (-1 not seen) and the channels' outputs (-1 not read); the move actions we queued.
			std::uint32_t                         polls = 0;
			std::int8_t                           heldAtPoll = -1;
			float                                 channelDirection = -1.0f;
			float                                 channelSpeed = -1.0f;
			std::uint32_t                         actionsQueued = 0;
			// puppetlegs action and all: the forward or backward state and the Direction our queued actions last went by
			// (GraphChannels::MoveActionsFor: the graph has no iSyncForwardState of its own to go by).
			bool                                  actionBackward = false;
			float                                 actionDirection = 0.0f;
			// puppetlegs events: whether its graph was last told its Backward locomotion (GraphChannels::BackwardFor), and when
			// the move event is next sent again while it moves.
			bool                                  wayBackward = false;
			std::chrono::steady_clock::time_point wayRetell{};
			// puppetdrive move on (EngineDrive.h): what the engine's movement step did with it this frame (MoveStepHook), read
			// and cleared by the update that follows it in the same actor job: moved it with our step (engineStepped, with
			// engineFrame), or found it too far off its path to catch up with (engineSnap: the update puts it there).
			bool                                  engineStepped = false;
			bool                                  engineSnap = false;
			// ... and the snap was a jump (EngineDrive::Jumped): the drive starts again at rest where it is put.
			bool                                  engineJump = false;
			// The character controller the engine's step last moved for us: another one (its 3D came in or was built again) is
			// put on its path first (EngineDrive::Arrival, kFresh). Only compared, never followed.
			const RE::bhkCharacterController*     engineBody = nullptr;
			// The engine frame it was last snapped in (MoveStepHook): a second call of the movement step in that frame is
			// kAgain, as after a step it took, not a plan of its own from the drive's velocity and time before the snap.
			std::uint64_t                         engineSnapFrame = ~std::uint64_t{ 0 };
			EngineFrame                           engineFrame;
			// Our step for the movement call while the engine's step runs (engineAsk), and whether the call took it.
			std::optional<EngineAsk>              engineAsk;
			bool                                  engineTook = false;
			// The engine's movement step drives it right now with our step: set before the engine's step is called and cleared
			// as it returns, so the move-finish sink (+CAC7D0) that Actor_Move calls inside it can tell a frame the engine moved
			// from one our update put it on (putLast is cleared only by the update after). A sink that keeps a placed body's
			// height must leave such a frame alone.
			bool                                  engineDrives = false;
			// The engine started its swim (+CA5F90 with true) and has not stopped it: the swim bit as the engine last left it,
			// whatever the mode copied since (EngineDrive::MoveModeOf).
			bool                                  engineSwim = false;
			// Its last update was one the engine moved (a placed one after it glides on from where the body is,
			// EngineDrive::HandBack), and where the body was as it ended (the probe's real step of the next).
			bool                                  engineLast = false;
			RE::NiPoint3                          bodyLast;
			EngineDrive::TakeOff                  takeOff;  // its friend taking off before JumpTell calls it (EngineDrive::Airborne)
			EngineDrive::Counts                   engineCounts;  // what the mode did with it (puppetdrive status)
		};

		std::mutex                                    lock;
		std::unordered_map<const RE::Actor*, Puppet> puppets;
		std::atomic<std::size_t>                      puppetCount{ 0 };
		std::atomic<Drive>                            driveMode{ Drive::kGlide };    // SetDrive
		std::atomic<LegsFrom>                         legsFrom{ LegsFrom::kDrawn };  // SetLegsFrom
		std::atomic<StandInMove::Mode>                engineMove{ StandInMove::Mode::kAir };  // SetEngineMove
		std::atomic<GlideClock>                       glideClock{ GlideClock::kWall };       // SetGlideClock
		std::atomic<GlideVertical>                    glideVertical{ GlideVertical::kPath };  // SetGlideVertical
		std::atomic<std::uint64_t>                    engineHeldCalls{ 0 };  // dev: the engine's movement calls on puppets, held ...
		std::atomic<std::uint64_t>                    engineLetCalls{ 0 };   // ... and let through
		// puppetdrive move on|off (SetEngineDriven, EngineDrive.h): a live puppet is moved by the engine's own movement step
		// with our step, not put on its path every frame. Off by default until the rig compares the two.
		std::atomic<bool>                             engineDriven{ false };

		// What the engine-driven mode did with every puppet since the last puppetdrive move on or off (lock held;
		// EngineDrive::Counts). Each puppet has its own (Puppet::engineCounts).
		EngineDrive::Counts engineStats;

		// The entry for a live actor, or null. The map is keyed by address and the game reuses addresses,
		// so an entry only counts when its form ID is the actor's (lock held by the caller).
		Puppet* Find(const RE::Actor* a_actor)
		{
			const auto it = puppets.find(a_actor);
			return it != puppets.end() && it->second.formId == a_actor->GetFormID() ? &it->second : nullptr;
		}

		// Its glide starts again from where it is found on its next glided update (MotionDrive::State::started): after the
		// engine's own update moved it (its AI, a dead mirror's ragdoll), while furniture held it, or after its 3D was swapped.
		void Restart(Puppet& a_entry)
		{
			a_entry.drive.started = false;
			a_entry.legs = {};
		}

		void Restart(const RE::Actor* a_actor)
		{
			std::scoped_lock l{ lock };
			if (const auto entry = Find(a_actor)) {
				Restart(*entry);
			}
		}

		using UpdateFn = void (*)(RE::Actor*, float);
		std::uintptr_t hookedVtable = 0;
		UpdateFn       originalUpdate = nullptr;
		UpdateFn       originalUpdateAnimation = nullptr;  // Actor::UpdateAnimation (UpdateAnimationHook)
		using UpdateCombatFn = void (*)(RE::Actor*);
		UpdateCombatFn            originalUpdateCombat = nullptr;  // Actor::UpdateCombat (UpdateCombatHook)
		std::atomic<std::uint32_t> combatKeptOut{ 0 };             // combat updates of puppets not run (PuppetCombat.h)
		using ApplyMovementFn = void (*)(RE::Actor*, float, const RE::NiPoint3A&, const RE::NiPoint3&);
		ApplyMovementFn originalApplyMovement = nullptr;  // Actor::ApplyMovementDelta (ApplyMovementDeltaHook)
		// Actor's IPostAnimationChannelUpdateFunctor slot 1 (Actor+0x168; 0x140CB3080), run as the engine's channels have
		// written the graph's variables: it performs the actions they queued (GraphChannels.h; PostChannelsHook).
		constexpr std::size_t POST_CHANNELS_INDEX = 1;
		using PostChannelsFn = std::uintptr_t (*)(RE::IPostAnimationChannelUpdateFunctor*);
		std::uintptr_t hookedPostChannelsVtable = 0;
		PostChannelsFn originalPostChannels = nullptr;

		// Dev: the stand-in animation steps scaled to real time (UpdateAnimationHook), across all puppets.
		std::atomic<std::uint32_t> scaledSteps{ 0 };
		std::atomic<float>         lastScale{ 1.0f };
		std::atomic<float>         lastStep{ 0.0f };
		// A spell of scaled steps: from the first step scaled until every game runs alike again. A puppet's logged scale
		// counts within one, so each spell is logged anew.
		std::atomic<bool>          scaledInSpell{ false };
		std::atomic<std::uint32_t> scaleSpell{ 0 };
		std::atomic<std::uint32_t> scaleChanges{ 0 };

		constexpr auto SUPPRESSED_BEHAVIOR =
			std::to_underlying(RE::Actor::BOOL_FLAGS::kMovementBlocked) |
			std::to_underlying(RE::Actor::BOOL_FLAGS::kAttackingDisabled) |
			std::to_underlying(RE::Actor::BOOL_FLAGS::kCastingDisabled);

		void SuppressBehavior(RE::Actor* a_actor, Kind a_kind)
		{
			a_actor->boolFlags.set(static_cast<RE::Actor::BOOL_FLAGS>(SUPPRESSED_BEHAVIOR));
			if (a_kind == Kind::kPlayer) {
				a_actor->boolFlags.set(RE::Actor::BOOL_FLAGS::kEssential);
				// A friend beside us always notices us, and would keep our HIDDEN line on DETECTED. Its look at who is near
				// (+DB66B0, ID 2234111) is the one reader of this mark in the game.
				a_actor->boolFlags.set(RE::Actor::BOOL_FLAGS::kDoNotShowOnStealthMeter);
			}
		}

		// A stand-in says nothing of its own (StandInVoice.h): its "can speak" flag is cleared every frame, and a line the
		// engine has it saying all the same (seen by its talking state or a voice state on its way) is ended now: its dialogue
		// sounds stopped, its voice timers and state cleared, the subtitle with them. The first few are logged.
		std::atomic<std::uint32_t> voiceMode{ StandInVoice::DEFAULT };
		std::atomic<std::uint32_t> linesSeen{ 0 };   // stand-ins' own lines found (all stand-ins)
		std::atomic<std::uint32_t> linesEnded{ 0 };  // ... of those, ended
		constexpr std::uint32_t    LINES_LOGGED = 20;

		void Quiet(RE::Actor* a_actor, const Puppet& a_puppet)
		{
			const auto mode = voiceMode.load(std::memory_order_relaxed);
			if (mode & StandInVoice::kQuietFlag) {
				a_actor->boolFlags.reset(RE::Actor::BOOL_FLAGS::kCanSpeak);
			}
			const auto process = a_actor->currentProcess;
			const auto high = process ? process->high : nullptr;
			StandInVoice::Facts facts;
			facts.talking = a_actor->IsTalking();
			facts.voiceState = high ? static_cast<int>(high->voiceState.get()) : 0;
			auto track = a_puppet.voice;
			const auto linesBefore = track.lines;
			const bool end = StandInVoice::Frame(track, facts, mode);
			if (track.lines != linesBefore) {
				const auto n = linesSeen.fetch_add(1, std::memory_order_relaxed) + 1;
				linesEnded.fetch_add(end, std::memory_order_relaxed);
				if (n <= LINES_LOGGED) {
					const char* text = high ? high->strVoiceSubtitle.c_str() : nullptr;
					REX::INFO("Puppets: stand-in {:08X} has a line of its own (talking={} voiceState={} '{}'); {} ({} so far)", a_actor->GetFormID(), facts.talking, facts.voiceState,
						text ? text : "", end ? "ended" : "left to play", n);
				}
			}
			if (end) {
				if (high) {
					high->soundHandle[0].Stop();
					high->soundHandle[1].Stop();
					high->voiceTimer = 0.0f;
					high->voiceTimeElapsed = 0.0f;
					high->voiceState = RE::HighProcessData::VOICE_STATE::kNone;
					high->strVoiceSubtitle = {};
				}
				a_actor->voiceTimer = 0.0f;
				a_actor->voiceLengthTotal = 0.0f;
			}
			std::scoped_lock l{ lock };
			if (const auto entry = Find(a_actor)) {
				entry->voice = track;
			}
		}

		// A puppet's swings and punches are replays of the real ones (whose damage arrives through the
		// session), so they must hurt nobody: its outgoing damage is multiplied by zero. The zero is a
		// temporary modifier (-1 on top of the base 1), which the game does not carry into a save: a
		// crash mid-session leaves the NPC's real damage intact. Undone when an NPC is released.
		void SetAttackDamage(RE::Actor* a_actor, float a_multiplier)
		{
			const auto values = RE::ActorValue::GetSingleton();
			if (values && values->attackDamageMult) {
				const auto owner = static_cast<RE::ActorValueOwner*>(a_actor);
				const float current = owner->GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values->attackDamageMult);
				owner->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values->attackDamageMult, (a_multiplier - 1.0f) - current);
			}
		}

		// Damage to a stand-in is meaningless (the real player is elsewhere), and a dying or
		// staggered puppet fights the forced transform, so keep it at full health.
		void KeepHealthy(RE::Actor* a_actor)
		{
			const auto values = RE::ActorValue::GetSingleton();
			if (values && values->health) {
				static_cast<RE::ActorValueOwner*>(a_actor)->RestoreActorValue(*values->health, 100000.0f);
			}
		}

		// The point an NPC's weapon aim turns its arms toward (AimPoint.h). Actor::SetLookAtTarget leaves it in
		// the actor's movement state (+C9CB00; FLT_MIN takes the race's own turn rate, then 1 and 1, as
		// AIProcess::SetHeadTrackPathingFaceTarget passes), the aim modifier reads it back through +C9CC80, and
		// Actor::ClearLookAtTarget forgets it (+C9CF00).
		constexpr REL::ID SET_LOOK_AT{ 0, 0, 2230283 };
		constexpr REL::ID LOOK_AT_POINT{ 0, 0, 2230288 };
		constexpr REL::ID CLEAR_LOOK_AT{ 0, 0, 2230291 };

		// The engine reaches the point through the actor's mover and movement controller, which it does not
		// check for: an actor without them (no 3D yet) is left alone.
		// The three are 1.11.240's (old-gen and next-gen not read yet): without them a stand-in does not aim, said once in
		// the log.
		bool CanAim(const RE::Actor* a_actor)
		{
			static const Runtime::Feature feature{ "Puppets: aim", { SET_LOOK_AT, LOOK_AT_POINT, CLEAR_LOOK_AT } };
			return feature.On() && a_actor->actorMover != nullptr && a_actor->movementController.get() != nullptr;
		}

		void SetAimPoint(RE::Actor* a_actor, const AimPoint::Point& a_point)
		{
			if (!CanAim(a_actor)) {
				return;
			}
			static Runtime::Relocation<void (*)(RE::Actor*, RE::NiPoint3&, float, float, float)> setLookAt{ SET_LOOK_AT };
			RE::NiPoint3 point{ a_point.x, a_point.y, a_point.z };
			setLookAt(a_actor, point, std::numeric_limits<float>::min(), 1.0f, 1.0f);
		}

		std::optional<AimPoint::Point> GetAimPoint(const RE::Actor* a_actor)
		{
			if (!CanAim(a_actor)) {
				return std::nullopt;
			}
			static Runtime::Relocation<bool (*)(const RE::Actor*, RE::NiPoint3&)> lookAtPoint{ LOOK_AT_POINT };
			RE::NiPoint3 point;
			if (!lookAtPoint(a_actor, point)) {
				return std::nullopt;
			}
			return AimPoint::Point{ point.x, point.y, point.z };
		}

		void ClearAimPoint(RE::Actor* a_actor)
		{
			if (!CanAim(a_actor)) {
				return;
			}
			static Runtime::Relocation<void (*)(RE::Actor*)> clearLookAt{ CLEAR_LOOK_AT };
			clearLookAt(a_actor);
		}

		// A stand-in aims where its owner aims (AimPoint.h), from where it stands now. A mirrored NPC aims at the
		// pitch and the turn from its body its owner's copy aims at, and lowers its gun when that copy aims at nothing (AimPoint::ForMirror).
		void Aim(RE::Actor* a_actor, const Puppet& a_puppet)
		{
			const auto&           at = a_actor->data.location;
			const AimPoint::Point feet{ at.x, at.y, at.z };
			if (a_puppet.kind == Kind::kNpc) {
				const auto order = AimPoint::ForMirror(a_puppet.target.ownerAim, GetAimPoint(a_actor).has_value(), feet, AimPoint::AimHeading(a_puppet.target.heading, a_puppet.target.ownerTurn));
				if (order.act == AimPoint::MirrorOrder::Act::kSet) {
					SetAimPoint(a_actor, order.point);
				} else if (order.act == AimPoint::MirrorOrder::Act::kClear) {
					ClearAimPoint(a_actor);
				}
				return;
			}
			if (const auto point = AimPoint::ForPuppet(true, feet, a_puppet.target.heading, a_puppet.target.pitch)) {
				SetAimPoint(a_actor, *point);
			}
		}

		// The furniture the NPC uses (sits or lies on, or still holds getting off it), or null.
		RE::NiPointer<RE::TESObjectREFR> OccupiedFurniture(const RE::Actor* a_actor)
		{
			const auto process = a_actor->currentProcess;
			const auto middle = process ? process->middleHigh : nullptr;
			return middle ? middle->occupiedFurniture.get() : RE::NiPointer<RE::TESObjectREFR>{};
		}

		// How often a mirror is stood up out of furniture before it is left to the idle stops below: once
		// does it, and one that will not let go would only have its graph reset again and again.
		constexpr std::uint32_t SEAT_EXIT_TRIES = 3;

		// A puppet's graph refused "moveStart": something holds it. Dogmeat's graph starts moving only from its
		// plain standing idle, and a dog left standing sits, lies down or turns on the spot after a few
		// seconds, so the mirror slid after its owner's copy sitting down. The AI ends the idle before walking
		// off; with the AI off, we do: "IdleStop" ends an idle, "turnStop" a turn on the spot, and
		// DriveAnimation's "moveStart" is taken once it stands. In Dogmeat's graph "turnStop" also ends a sit
		// or a lie-down at once (NonCombatStandingBehavior's TurnStop wildcard leaves SitLayState too), cutting
		// short the get-up "IdleStop" started: wanted, as its owner's copy already runs and a get-up would slide
		// after it. A friend's stand-in in its power armor frame gets the same stops: the graph the engine's
		// rebuild gives one switched into its frame answered its variables and played an idle, but took neither
		// "moveStart" nor "moveStop" (0.8.7-rc1 soak), and the stand-in glided after the friend standing; what
		// the AI would do for an NPC in a frame is end what holds it. Out of a frame a stand-in's graph was never
		// seen held, and a replayed throw or reload is an idle of ours the stops would cut short: left alone
		// there. How often is IdleRelease's. Called right after DriveAnimation asked it to move, in the engine's
		// update of the actor.
		void ReleaseIdle(RE::Actor* a_actor)
		{
			static const RE::BSFixedString& idleStop = *new RE::BSFixedString{ "IdleStop" };
			static const RE::BSFixedString& turnStop = *new RE::BSFixedString{ "turnStop" };
			static const RE::BSFixedString& doNotInterrupt = *new RE::BSFixedString{ "bDoNotInterrupt" };

			const bool    inArmor = a_actor->extraList && a_actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kPowerArmor);
			bool          due = false;
			bool          last = false;  // this stuck spell's last stop
			std::uint32_t seatExits = 0;
			Kind          kind = Kind::kNpc;
			{
				std::scoped_lock l{ lock };
				const auto entry = Find(a_actor);
				if (!entry || (entry->kind == Kind::kPlayer && !inArmor)) {
					return;
				}
				due = entry->idleRelease.Due(!entry->moving, std::chrono::steady_clock::now());
				last = entry->idleRelease.Spent();
				seatExits = entry->seatExits;
				kind = entry->kind;
			}
			if (!due) {
				return;
			}
			const char* mover = kind == Kind::kPlayer ? "its friend walks" : "its owner's copy moves";
			// Furniture holds a mirror: while an actor uses furniture its race swaps in that furniture's own graph,
			// which takes none of the stops below nor "moveStart" (Dogmeat's for its DogmeatBarJump markers, as
			// on Red Rocket's counter: up on its hind legs, front paws raised), and only the AI walks it out; the
			// do-nothing package we give a mirror leaves it there. A friend's Dogmeat slid after its owner's copy
			// standing upright. It is stood up at once, the way the engine's AI clears furniture: let go and the
			// graph back in its base state, so "moveStart" is taken next frame. Not moved to the furniture's exit,
			// which can be far off (we place it every frame). Not a seat on another actor (a vertibird's) nor a
			// power armor frame: letting go of that would take the armor's state off it. The engine makes the
			// same call from the same place, its own update of the actor, when a furniture animation times out.
			// Never a stand-in: the furniture it is in is its friend's seat (held, it is not driven at all), and
			// StandInSeat stands it up as they get up.
			const auto furniture = OccupiedFurniture(a_actor);
			if (kind == Kind::kNpc && furniture && !furniture->As<RE::Actor>() && !inArmor && seatExits < SEAT_EXIT_TRIES) {
				const auto sit = static_cast<int>(a_actor->DoGetSitSleepState());
				const auto base = furniture->GetObjectReference();
				a_actor->StopInteractingQuick(true, false, true);
				const bool letGo = !OccupiedFurniture(a_actor);
				{
					std::scoped_lock l{ lock };
					if (const auto entry = Find(a_actor)) {
						++entry->seatExits;
						// Its graph is back in its base state, standing and not sneaking, whatever was sent
						// before: DriveAnimation sends the sneak event again next frame if its owner's copy
						// sneaks, and tests its start at once.
						entry->appliedFlags = 0;
						ActionState::Reset(entry->swim);
						ActionState::Reset(entry->drink);
						entry->nextResync = {};
						entry->setOffCheck = {};
					}
				}
				REX::INFO("Puppets: {:08X} was in furniture {:08X} (base {:08X}, sit state {}) while its owner's copy moves; stood it up (let go={})", a_actor->GetFormID(), furniture->GetFormID(), base ? base->GetFormID() : 0, sit, letGo);
				return;
			}
			const auto graph = static_cast<RE::IAnimationGraphManagerHolder*>(a_actor);
			// What the engine's own idle stop checks: a paired or scripted animation that must play out.
			if (bool keep = false; graph->GetGraphVariableImplBool(doNotInterrupt, keep) && keep) {
				return;
			}
			const bool    stood = graph->NotifyAnimationGraphImpl(idleStop);
			const bool    turned = graph->NotifyAnimationGraphImpl(turnStop);
			const bool    gaveUp = last && !stood && !turned;
			std::uint32_t taken = 0;
			std::uint32_t giveUps = 0;
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(a_actor)) {
					++entry->idleStops;
					entry->idleStopsTaken += stood || turned;
					entry->idleGiveUps += gaveUp;
					taken = entry->idleStopsTaken;
					giveUps = entry->idleGiveUps;
				}
			}
			if ((stood || turned) && MoveSync::Loggable(taken)) {
				REX::INFO("Puppets: {:08X} was held by an idle while {}; stopped it (idle={} turn={}, {} so far)", a_actor->GetFormID(), mover, stood, turned, taken);
			} else if (gaveUp && MoveSync::Loggable(giveUps)) {
				REX::INFO("Puppets: {:08X} still refuses to move after {} idle stops while {}; left alone until it moves or that stops ({} so far)", a_actor->GetFormID(), IdleRelease::TRIES, mover, giveUps);
			}
		}

		// Dev `weapontail bare`: Actor::Update's tail (FinishSubgraphSwitches) and none of what would mend a stand-in left
		// empty-handed after an equip: no holster-and-redraw (RedrawWeapon) and no ask again from DrawMatch (a re-ask, a
		// slow holster or a stalled state set back; only the first ask for each state its friend's weapon changes to), so the
		// rig can see whether the tail alone keeps a weapon changed while drawn in hand and firing.
		std::atomic<bool>          redrawOff{ false };
		std::atomic<std::uint32_t> bareSkips{ 0 };  // DrawMatch asks skipped for it

		std::atomic<std::uint32_t> drawAsks{ 0 };     // draws and holsters asked of puppets (dev status line)
		std::atomic<std::uint32_t> drawGiveUps{ 0 };  // states a puppet never took in DrawMatch::MAX_TRIES asks
		std::atomic<std::uint32_t> drawRestarts{ 0 };  // draws and holsters that stalled half-way, set back and asked again

		// ClickWatch's limit for one puppet's asks in a window: two of its friend's states' worth (ClickRates.h says why).
		static_assert(ClickRates::InfoOf(ClickRates::Source::kDrawAsk).limit == 2 * DrawMatch::MAX_TRIES);
		static_assert(std::to_underlying(RE::WEAPON_STATE::kSheathed) == std::to_underlying(DrawMatch::State::kSheathed));
		static_assert(std::to_underlying(RE::WEAPON_STATE::kWantToDraw) == std::to_underlying(DrawMatch::State::kWantToDraw));
		static_assert(std::to_underlying(RE::WEAPON_STATE::kDrawing) == std::to_underlying(DrawMatch::State::kDrawing));
		static_assert(std::to_underlying(RE::WEAPON_STATE::kDrawn) == std::to_underlying(DrawMatch::State::kDrawn));
		static_assert(std::to_underlying(RE::WEAPON_STATE::kWantToSheathe) == std::to_underlying(DrawMatch::State::kWantToSheathe));
		static_assert(std::to_underlying(RE::WEAPON_STATE::kSheathing) == std::to_underlying(DrawMatch::State::kSheathing));

		// The actor's weapon state as the engine keeps it, not as WeaponOut has it (DrawMatch::StateOf: a weapon on its way
		// to the holster counts as away there).
		DrawMatch::State WeaponStateOf(const RE::Actor* a_actor)
		{
			return DrawMatch::StateOf(std::to_underlying(static_cast<const RE::ActorState&>(*a_actor).weaponState));
		}

		// Draws or holsters the weapon to match the remote player: each ask plays the weapon's sound, so a few
		// asks a second apart, then it is let be (DrawMatch). One that stalled half-way is set back and asked again.
		void MatchWeaponDrawn(RE::Actor* a_actor, const Puppet& a_puppet)
		{
			const bool wantDrawn = (a_puppet.target.flags & Protocol::kWeaponDrawn) != 0;
			const auto state = WeaponStateOf(a_actor);
			const auto now = std::chrono::steady_clock::now();
			DrawMatch::Do what = DrawMatch::Do::kNothing;
			std::chrono::steady_clock::duration stalledFor{};
			std::uint32_t                       ownAsks = 0;  // this puppet's asks in its own ClickRates window, this one included
			{
				std::scoped_lock l{ lock };
				const auto entry = Find(a_actor);
				if (!entry) {
					return;
				}
				const auto giveUps = entry->draw.giveUps;
				const auto counted = entry->draw;  // its tries and asks before this one, put back if bare skips it (below)
				stalledFor = now - entry->draw.seenSince;
				what = DrawMatch::Next(entry->draw, wantDrawn, state, entry->redraw, entry->nextDrawAttempt, now);
				if (entry->draw.giveUps != giveUps) {
					drawGiveUps.fetch_add(1, std::memory_order_relaxed);
					if (MoveSync::Loggable(drawGiveUps.load(std::memory_order_relaxed))) {
						REX::INFO("Puppets: {:08X} did not take {} in {} asks; let be until its friend's weapon or its gear changes", a_actor->GetFormID(), wantDrawn ? "a draw" : "a holster",
							DrawMatch::MAX_TRIES);
					}
				}
				// Bare (redrawOff): an ask again would mend what the tail alone left; skipped. The skipped ask is not counted as
				// a try, an ask or a restart, so no give-up later names asks that never reached the stand-in: in bare it is
				// asked (and skipped) every RETRY instead of given up on.
				if (what != DrawMatch::Do::kNothing && redrawOff.load(std::memory_order_relaxed) &&
					(what == DrawMatch::Do::kRestart || entry->draw.gaveUp || entry->draw.tries > 1)) {
					what = DrawMatch::Do::kNothing;
					entry->draw.tries = counted.tries;
					entry->draw.asks = counted.asks;
					entry->draw.restarts = counted.restarts;
					if (bareSkips.fetch_add(1, std::memory_order_relaxed) == 0) {
						REX::INFO("Puppets: {:08X}'s weapon asked again ({} tries, weapon state {}): skipped, as `weapontail bare` is on; later skips only counted",
							a_actor->GetFormID(), entry->draw.tries, std::to_underlying(state));
					}
				}
				if (what != DrawMatch::Do::kNothing) {
					entry->redraw = false;
					ownAsks = entry->drawClicks.Note(now);
				}
			}
			if (what == DrawMatch::Do::kNothing) {
				return;
			}
			drawAsks.fetch_add(1, std::memory_order_relaxed);
			// Counted for this puppet alone: a cell's worth of copies each asked a few times is not one sound repeating.
			ClickWatch::NoteOwn(ClickRates::Source::kDrawAsk, ownAsks);
			if (what == DrawMatch::Do::kRestart) {
				// Back where its weapon still is (the animation that would have moved it never played), and asked as the first time.
				const auto from = DrawMatch::From(state);
				static_cast<RE::ActorState&>(*a_actor).SetWeaponState(static_cast<RE::WEAPON_STATE>(std::to_underlying(from)));
				const auto restarts = drawRestarts.fetch_add(1, std::memory_order_relaxed) + 1;
				if (MoveSync::Loggable(restarts)) {
					REX::INFO("Puppets: {:08X} stalled {} ms in weapon state {} (its friend's weapon {}); set back to {}{} ({} so far)", a_actor->GetFormID(),
						std::chrono::duration_cast<std::chrono::milliseconds>(stalledFor).count(), std::to_underlying(state), wantDrawn ? "out" : "away", std::to_underlying(from),
						DrawMatch::Drawn(from) != wantDrawn ? " and asked again" : "", restarts);
				}
				if (DrawMatch::Drawn(from) != wantDrawn) {
					a_actor->DrawWeaponMagicHands(wantDrawn);
				}
				return;
			}
			a_actor->DrawWeaponMagicHands(what == DrawMatch::Do::kDraw);
		}

		// Player stand-ins whose graph was found moving while they should stand, or the other way round, and
		// put back (see DriveAnimation): for the dev status line.
		std::atomic<std::uint64_t> standInResyncs{ 0 };

		// Enters and leaves of the swim and of a drink the graph refused (DriveAnimation), for the log's first lines.
		std::atomic<std::uint32_t> actionAsks{ 0 };
		// Asks the graph took: the first 50, then every 50th (a few for each swim and drink); refused ones as MoveSync::Loggable.
		std::atomic<std::uint32_t> actionsTaken{ 0 };

		bool ActionLoggable(bool a_taken)
		{
			if (a_taken) {
				const auto n = actionsTaken.fetch_add(1, std::memory_order_relaxed) + 1;
				return n <= 50 || n % 50 == 0;
			}
			return MoveSync::Loggable(actionAsks.fetch_add(1, std::memory_order_relaxed) + 1);
		}

		// How an engine action asked of a puppet went.
		enum class Performed : std::uint8_t
		{
			kNo,
			kAction,  // the action's idles found an animation for its graph and state, and the graph took it
			kEvent,   // not so, but the graph took the bare event
		};

		const char* PerformedName(Performed a_how)
		{
			switch (a_how) {
			case Performed::kAction:
				return "the action was taken";
			case Performed::kEvent:
				return "the action was not taken, its event was";
			default:
				return "neither the action nor its event was taken";
			}
		}

		// Has the actor perform one of the game's actions, the way the engine does for its own actors: the action's idles
		// pick the animation by the actor's graph and state. The bare event, if one is given, is sent when the graph did not
		// take the action. Actor::PerformAction (+CD6C60 ID 2231177) builds the same action data at the same priority (2)
		// as the swim setter (+CA5F90 ID 2230399) and hands it to the same performer (+DC0250 ID 2234273). It runs in the
		// actor's update, where the engine performs its own actors' swim (the setter is called from Actor::Update, +C648A0
		// ID 2229751, the slot Puppets' update stands in for), on whichever thread the engine updates that actor.
		Performed PerformOrNotify(RE::Actor* a_actor, std::uint32_t a_action, const char* a_event)
		{
			// By form ID: the default object manager's lookup crashes the game (WeaponFire).
			const auto action = RE::TESForm::GetFormByID<RE::BGSAction>(a_action);
			if (action && a_actor->PerformAction(action, nullptr)) {
				return Performed::kAction;
			}
			if (!a_event) {
				return Performed::kNo;
			}
			return static_cast<RE::IAnimationGraphManagerHolder*>(a_actor)->NotifyAnimationGraphImpl(VariableName(a_event)) ? Performed::kEvent : Performed::kNo;
		}

		// What the log says of the swim on a puppet as it is asked in or out (DriveAnimation), so a rig run can tell a graph
		// that never entered from one that never left: the actor's own move mode's swim bit (what the idles' IsSwimming
		// reads, +5A0A80 ID 2203863), and the graph's iSyncSwimState (the performer writes it for the swim's actions,
		// +CEC720 ID 2231477, and "none" says the graph has no such variable, as no person's graph in the game does).
		std::string SwimSeen(RE::Actor* a_actor)
		{
			static const RE::BSFixedString& syncSwimVar = *new RE::BSFixedString{ "iSyncSwimState" };
			const bool    bit = (static_cast<const RE::ActorState&>(*a_actor).moveMode & ActionState::MOVE_SWIMMING) != 0;
			std::int32_t  sync = 0;
			const bool    has = static_cast<const RE::IAnimationGraphManagerHolder*>(a_actor)->GetGraphVariableImplInt(syncSwimVar, sync);
			return std::format("its swim bit {}, iSyncSwimState {}", bit ? 1 : 0, has ? std::to_string(sync) : std::string{ "none" });
		}

		// With AI off nothing feeds the animation graph, so we do: Speed/Direction every frame,
		// moveStart/moveStop when the remote player starts or stops, and jump events when they
		// leave or reach the ground.
		void DriveAnimation(RE::Actor* a_actor, const Puppet& a_puppet)
		{
			static const RE::BSFixedString& speedVar = *new RE::BSFixedString{ "Speed" };
			static const RE::BSFixedString& directionVar = *new RE::BSFixedString{ "Direction" };
			static const RE::BSFixedString& pitchVar = *new RE::BSFixedString{ "Pitch" };
			static const RE::BSFixedString& idleLocomotionVar = *new RE::BSFixedString{ "iSyncIdleLocomotion" };
			static const RE::BSFixedString& jumpStart = *new RE::BSFixedString{ "jumpStart" };
			static const RE::BSFixedString& jumpFall = *new RE::BSFixedString{ "jumpFall" };
			static const RE::BSFixedString& jumpLand = *new RE::BSFixedString{ "jumpLand" };
			static const RE::BSFixedString& sneakStart = *new RE::BSFixedString{ "sneakStart" };
			static const RE::BSFixedString& sneakStop = *new RE::BSFixedString{ "sneakStop" };

			static const RE::BSFixedString& walkMultVar = *new RE::BSFixedString{ MirrorGait::WALK_RATE };
			static const RE::BSFixedString& runMultVar = *new RE::BSFixedString{ MirrorGait::RUN_RATE };
			static const RE::BSFixedString& weaponWalkMultVar = *new RE::BSFixedString{ MirrorGait::WEAPON_WALK_RATE };
			static const RE::BSFixedString& weaponRunMultVar = *new RE::BSFixedString{ MirrorGait::WEAPON_RUN_RATE };
			static const RE::BSFixedString& gaitSyncVar = *new RE::BSFixedString{ MirrorGait::GAIT_VARIABLE };
			static const RE::BSFixedString& weaponGaitVar = *new RE::BSFixedString{ MirrorGait::WEAPON_GAIT_VARIABLE };
			static const RE::BSFixedString& sneakGaitVar = *new RE::BSFixedString{ MirrorGait::SNEAK_GAIT_VARIABLE };
			static const RE::BSFixedString& inSneakVar = *new RE::BSFixedString{ "iIsInSneak" };
			static const RE::BSFixedString& rangeVar = *new RE::BSFixedString{ CreatureGait::RANGE_VARIABLE };

			const auto  graph = static_cast<RE::IAnimationGraphManagerHolder*>(a_actor);
			const auto& motion = a_puppet.target;
			const auto  now = std::chrono::steady_clock::now();
			// Which graph it has, told once (three variable reads) and kept; asked again while it had none, since a
			// graph loads after its actor.
			const auto  kind = a_puppet.graph.family != MirrorGait::Family::kNone ? a_puppet.graph : GaitGraphOf(a_actor);
			// A mirrored NPC's state may carry the gait its owner's graph plays (MirrorGait.h); a stand-in's never does.
			const bool own = a_puppet.kind == Kind::kNpc && (motion.flags & Protocol::kOwnGait) != 0;

			// Walk, jog or run (Gait.h, MirrorGait.h): only a humanoid graph has the walk's playback rate. The sync
			// variables go first, so a moveStart below enters the right gait.
			const bool  humanoid = kind.family == MirrorGait::Family::kPerson;
			const float seconds = a_puppet.gaitAt == std::chrono::steady_clock::time_point{} ? 0.0f : std::chrono::duration<float>(now - a_puppet.gaitAt).count();
			const float gaitSpeed = Gait::Smoothed(a_puppet.gaitSpeed, motion.speed, seconds);
			// A stand-in walks while its friend goes at a walk's pace with their run toggle on (Gait::WalkPace, issue #703).
			auto        walkPace = a_puppet.walkPace;
			const auto  moveMode = a_puppet.kind == Kind::kPlayer ? walkPace.Filter(motion.moveMode, motion.speed, gaitSpeed, seconds) : motion.moveMode;
			const auto  person = MirrorGait::Person(own, motion.gait, motion.gaitRate, (motion.flags & Protocol::kWeaponDrawn) != 0, gaitSpeed, a_puppet.gait, moveMode);
			const auto  gait = humanoid ? person.gait : a_puppet.gait;
			// Crouching (sent below as "sneakStart"/"sneakStop": an NPC has no sneak key).
			const bool  sneaking = (motion.flags & Protocol::kSneaking) != 0;
			if (humanoid) {
				graph->SetGraphVariableInt(gaitSyncVar, Gait::SyncValue(gait));
				graph->SetGraphVariableInt(weaponGaitVar, Gait::WeaponState(gait));
				graph->SetGraphVariableInt(sneakGaitVar, Gait::WeaponState(gait));
				// What the engine's Actor::SetSneaking keeps for an actor and our bare events do not: every state machine
				// with a standing and a sneaking version (the weapon-away graph's, its weapon-drawn one's, a draw, a jump, a
				// reload) enters the one it names. Without it a graph that came back from a jump or a weapon change, or was
				// built again, stood up while its friend sneaked. (bIsSneaking and IsSneaking are the graph's own outputs.)
				graph->SetGraphVariableInt(inSneakVar, sneaking ? 1 : 0);
			}
			// puppetlegs events (GraphChannels.h): which of its Forward and Backward locomotion it is to be in, its iSyncDirection
			// first for the same reason (a machine entered again starts in the state it names).
			const bool tellsWay = humanoid && GraphChannels::TellsForwardBack(legsMode.load(std::memory_order_relaxed));
			const bool backward = tellsWay && GraphChannels::BackwardFor(a_puppet.wayBackward, motion.speed > MoveSync::START, motion.speed > GraphChannels::ACTION_FAST, motion.direction);
			if (tellsWay) {
				static const RE::BSFixedString& syncDirectionVar = *new RE::BSFixedString{ GraphChannels::SYNC_DIRECTION_VARIABLE };
				graph->SetGraphVariableInt(syncDirectionVar, backward ? 1 : 0);
			}
			// A dog's (CreatureGait.h): the gait and rate its owner's graph plays, its state set first for the same reason.
			const bool dog = kind.family == MirrorGait::Family::kDog;
			const auto dogGait = CreatureGait::Choose((motion.flags & Protocol::kOwnGait) != 0, motion.gait, motion.gaitRate, motion.speed);
			if (dog) {
				graph->SetGraphVariableInt(rangeVar, dogGait.range->id);
			}
			// Another creature's: the state its owner's graph moves in, so its start enters that rather than the walk. How
			// its graph changes gait while moving is not known here: a change shows at the copy's next start. Written when
			// it changes and as the copy sets off (a graph loaded anew since it last moved starts with the variable
			// blank), not every frame: a graph variable write is a lookup in the graph's variable table.
			const std::int32_t creatureState = kind.family == MirrorGait::Family::kCreature && own ? motion.gait : -1;
			if (creatureState >= 0 && (creatureState != a_puppet.creatureState || (!a_puppet.moving && motion.speed > MoveSync::START))) {
				graph->SetGraphVariableInt(VariableName(kind.stateVariable), creatureState);
			}

			// Start or stop, and every MoveSync::RESYNC tell the graph again in case it is in the other state.
			// A refused start is tested with a stop; a mirrored NPC's that the stop does not explain (an idle
			// holds it) is ReleaseIdle's, right after.
			// Sneaking, a humanoid's set-off is "moveStartAnimated" or "moveStart", whichever its graph has (MoveSync::NamesOf).
			// A draw or a holster while it moves sends nothing: the graph enters the other locomotion as iSyncIdleLocomotion
			// says, moving (MoveSync::Drive).
			const auto step = MoveSync::Drive(
				a_puppet.moving, a_puppet.nextResync, motion.speed, now,
				[&](MoveSync::Event a_event) {
					const auto names = MoveSync::NamesOf(a_event, sneaking && humanoid);
					bool       taken = graph->NotifyAnimationGraphImpl(VariableName(names.first));
					if (names.second) {
						taken = graph->NotifyAnimationGraphImpl(VariableName(names.second)) || taken;
					}
					return taken;
				},
				a_puppet.setOffCheck);
			const bool moving = step.moving;
			if (humanoid) {
				graph->SetGraphVariableFloat(walkMultVar, person.walkRate);
				graph->SetGraphVariableFloat(runMultVar, person.runRate);
				graph->SetGraphVariableFloat(weaponWalkMultVar, person.weaponWalkRate);
				graph->SetGraphVariableFloat(weaponRunMultVar, person.weaponRunRate);
				if (Gait::Send(moving, a_puppet.moving, gait, a_puppet.gait, step.resent != nullptr)) {
					// The graph in use takes its own one and refuses the other. A jog has no weapon-away event: its
					// start entered it by the sync variable.
					if (const auto event = Gait::Event(gait)) {
						graph->NotifyAnimationGraphImpl(VariableName(event));
					}
					graph->NotifyAnimationGraphImpl(VariableName(Gait::WeaponEvent(gait)));
					if (sneaking) {
						graph->NotifyAnimationGraphImpl(VariableName(Gait::SneakEvent(gait)));
					}
				}
			}
			if (dog) {
				// Every clip's rate, not only the one it is told to play: a state it is in by some other way keeps a
				// sane one (the root graph starts the fast trot's at 0, a frozen pose).
				for (const auto& write : CreatureGait::Rates(dogGait, motion.speed)) {
					graph->SetGraphVariableFloat(VariableName(write.variable), write.rate);
				}
				if (CreatureGait::Send(moving, a_puppet.moving, dogGait.range->id, a_puppet.range, step.resent != nullptr)) {
					graph->NotifyAnimationGraphImpl(VariableName(dogGait.range->event));
				}
			}
			// puppetlegs events: moving, the way it goes (GraphChannels::TellWay): going back on every update, since every way
			// into the Run (a set-off, a gait event just above, a landing, a draw) enters its Forward state whatever
			// iSyncDirection says, and its Backward state refuses the event; going forward as it crosses over and every
			// WAY_RETELL. Not in the air (the jump's own states would be left, and its landing refused) or crouched (the run
			// events are the standing machine's: its sneaking one starts the way iSyncDirection says); the next update after
			// tells it.
			auto       wayRetell = a_puppet.wayRetell;
			const bool wayTellable = (motion.flags & Protocol::kInAir) == 0 && !sneaking;
			if (tellsWay && moving && wayTellable && GraphChannels::TellWay(backward, a_puppet.wayBackward, now >= wayRetell)) {
				static const RE::BSFixedString& moveForwardEvent = *new RE::BSFixedString{ GraphChannels::MOVE_FORWARD_EVENT };
				static const RE::BSFixedString& moveBackwardEvent = *new RE::BSFixedString{ GraphChannels::MOVE_BACKWARD_EVENT };
				const bool taken = graph->NotifyAnimationGraphImpl(backward ? moveBackwardEvent : moveForwardEvent);
				wayTold.fetch_add(1, std::memory_order_relaxed);
				wayTaken.fetch_add(taken ? 1 : 0, std::memory_order_relaxed);
				wayRetell = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<float>(GraphChannels::WAY_RETELL_SECONDS));
			}
			// What the engine's own move actions keep and our bare events do not: a jump's take-off and
			// landing, sneaking and standing up, the end of a stagger and the attacks pick their standing or
			// moving version by it. Set before the sneak and jump events below.
			graph->SetGraphVariableInt(idleLocomotionVar, moving ? 1 : 0);

			// Crouching: the graph takes "sneakStart"/"sneakStop".
			const bool wasSneaking = (a_puppet.appliedFlags & Protocol::kSneaking) != 0;
			// Up from lying for its downed friend (SetDown), told once more when the get-up has played out, whatever was sent:
			// the engine's downed pose gets up into whatever sneak its graph had before, and an event sent during the get-up
			// may be refused. A graph that agrees refuses it.
			const bool retellSneak = a_puppet.sneakRetell != std::chrono::steady_clock::time_point{} && now >= a_puppet.sneakRetell;
			if (sneaking != wasSneaking || retellSneak) {
				graph->NotifyAnimationGraphImpl(sneaking ? sneakStart : sneakStop);
			}

			// Off the ground or landed: told only once its friend is truly in the air, not on every flicker of their
			// state (JumpTell.h). appliedFlags' kInAir is whether a jump or fall was told and not landed.
			auto       jumpAir = a_puppet.jumpAir;
			const bool airTold = (a_puppet.appliedFlags & Protocol::kInAir) != 0;
			const auto tell = JumpTell::Next(jumpAir, airTold, (motion.flags & Protocol::kInAir) != 0, (motion.flags & Protocol::kJumping) != 0, motion.position.z, now);
			switch (tell) {
			case JumpTell::Tell::kStart:
				graph->NotifyAnimationGraphImpl(jumpStart);
				break;
			case JumpTell::Tell::kFall:
				graph->NotifyAnimationGraphImpl(jumpFall);
				break;
			case JumpTell::Tell::kLand:
				graph->NotifyAnimationGraphImpl(jumpLand);
				break;
			default:
				break;
			}
			const bool airToldNow = tell == JumpTell::Tell::kStart || tell == JumpTell::Tell::kFall || (airTold && tell != JumpTell::Tell::kLand);
			const auto applied = static_cast<std::uint8_t>((motion.flags & ~Protocol::kInAir) | (airToldNow ? Protocol::kInAir : 0));

			// Swimming (ActionState.h): a state its graph enters and leaves by an engine action, which nothing performed on an
			// actor with no AI. The start is asked as its owner's state says it swims, and again while refused. The stop is
			// asked once as it no longer does, as the action alone (the graph answers no to every stop, ActionState.h). Not before
			// it has a graph. A mirrored NPC swims by its move mode alone (its state has no swim flag). Its own move mode is its
			// owner's by now (written before the no-AI update), so the reevaluation the stop sets off finds IsSwimming false.
			// A drink from water is entered and left the same way (its stop asked once too, with its bare event if the action
			// is not taken). A mirrored NPC never drinks: only a player holds the activate key on water.
			auto swim = a_puppet.swim;
			auto drink = a_puppet.drink;
			if (kind.family != MirrorGait::Family::kNone) {
				const bool swims = ActionState::Swims((motion.flags & Protocol::kSwimming) != 0, motion.moveMode);
				if (const auto ask = ActionState::Next(swim, swims, now); ask != ActionState::Ask::kNothing) {
					const bool enter = ask == ActionState::Ask::kEnter;
					const bool inArmor = Equipment::InPowerArmor(a_actor);
					const auto how = PerformOrNotify(a_actor, enter ? ActionState::SWIM_START : ActionState::SWIM_STOP,
						enter ? ActionState::SwimStartEvent(humanoid, inArmor, (motion.flags & Protocol::kWeaponDrawn) != 0) : nullptr);
					ActionState::Answer(swim, how != Performed::kNo);
					if (enter) {
						if (ActionLoggable(how != Performed::kNo)) {
							REX::INFO("Puppets: {:08X} asked to start swimming, as its owner swims: {} (try {} of {}; owner's flag={} moveMode={:04X}; {})", a_actor->GetFormID(),
								PerformedName(how), swim.tries, ActionState::MAX_TRIES, (motion.flags & Protocol::kSwimming) != 0 ? 1 : 0, motion.moveMode, SwimSeen(a_actor));
						}
					} else if (ActionLoggable(true)) {
						// The graph's answer is logged as it came: a swim state's modifier takes the stop and answers no.
						REX::INFO("Puppets: {:08X} asked to stop swimming, as its owner no longer does: ActionSwimStop performed, once (the graph answered {}; owner's moveMode={:04X}; {})",
							a_actor->GetFormID(), how == Performed::kAction ? "taken" : "no, as its swim's modifiers take the stop", motion.moveMode, SwimSeen(a_actor));
					}
				}
				const bool drinks = a_puppet.kind == Kind::kPlayer && ActionState::Drinks(a_puppet.drinkUntil, motion.speed > MoveSync::START, (motion.flags & Protocol::kInAir) != 0, now);
				if (const auto ask = ActionState::Next(drink, drinks, now); ask != ActionState::Ask::kNothing) {
					const bool enter = ask == ActionState::Ask::kEnter;
					const auto how = PerformOrNotify(a_actor, enter ? ActionState::DRINK_START : ActionState::DRINK_STOP,
						enter ? ActionState::DrinkStartEvent(swims) : ActionState::DRINK_STOP_EVENT);
					ActionState::Answer(drink, how != Performed::kNo);
					if (ActionLoggable(how != Performed::kNo)) {
						REX::INFO("Puppets: {:08X} asked to {} drinking, as its friend {}: {} (try {} of {})", a_actor->GetFormID(), enter ? "start" : "stop",
							enter ? "drinks" : "no longer does", PerformedName(how), drink.tries, ActionState::MAX_TRIES);
					}
				}
			}

			// The animation runs at the speed the owner reported (the speed their own legs play), and only while the
			// graph is in its moving state; it goes the way they go. Crouched with the weapon away, at the Speed the owner's
			// own graph plays at that pace (Gait::GraphSpeed): the reported speed is far under it there, and slowed that
			// blend all but stops the legs. Away is the engine's kSheathed or kWantToDraw: a weapon on its way out or back is
			// still in the weapon-drawn graph, which is fed the reported speed as its owner's is. Only a friend's stand-in out of
			// power armor (Gait::OwnersSneak, where the line was measured); a mirrored NPC and power armor as before. The engine's
			// Speed channel writes over this one on every animation update (GraphChannels.h): PostChannelsHook writes the same
			// after it, from sneakWeaponAway. Pitch moves nothing on an NPC (its blend is weighted by IsPlayer); it is set so a
			// reading shows what arrived. The arms follow the aim point (Aim).
			const auto weaponState = WeaponStateOf(a_actor);
			const bool weaponAway = weaponState == DrawMatch::State::kSheathed || weaponState == DrawMatch::State::kWantToDraw;
			const bool standIn = a_puppet.kind == Kind::kPlayer;
			// Looked up only for a crouched stand-in (an extra data search).
			const bool inArmor = standIn && sneaking && a_actor->extraList && a_actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kPowerArmor);
			const bool sneakAway = Gait::OwnersSneak(standIn, inArmor, humanoid, sneaking, weaponAway) && sneakSpeed.load(std::memory_order_relaxed);
			graph->SetGraphVariableFloat(speedVar, moving ? Gait::GraphSpeed(motion.speed, sneakAway) : 0.0f);
			graph->SetGraphVariableFloat(directionVar, motion.direction);
			graph->SetGraphVariableFloat(pitchVar, motion.pitch);

			{
				std::uint32_t resyncs = 0;
				{
					std::scoped_lock l{ lock };
					if (const auto entry = Find(a_actor)) {
						entry->nextResync = step.nextResync;
						entry->setOffCheck = step.setOffCheck;
						entry->resyncsTaken += step.resent != nullptr;
						resyncs = entry->resyncsTaken;
						entry->moving = moving;
						entry->gait = gait;
						entry->gaitSpeed = gaitSpeed;
						entry->walkPace = walkPace;
						entry->range = dog && moving ? dogGait.range->id : -1;
						entry->creatureState = creatureState;
						entry->graph = kind;
						entry->gaitAt = now;
						entry->appliedFlags = applied;
						entry->jumpAir = jumpAir;
						entry->wayBackward = backward;
						entry->wayRetell = wayRetell;
						entry->sneakWeaponAway = sneakAway;
						entry->swim = swim;
						entry->drink = drink;
						if (retellSneak) {
							entry->sneakRetell = {};
						}
					}
				}
				if (step.setOffFound) {
					// A set-off its graph refused and acted on all the same (MoveSync::SET_OFF_CHECK: the weapon-drawn relaxed
					// idle's ExitOnMoveStart), found by the check: ms after the refusal, for the rig's standin-relaxed-back.
					const auto found = setOffsFound.fetch_add(1, std::memory_order_relaxed) + 1;
					if (MoveSync::Loggable(found)) {
						const auto after = std::chrono::duration_cast<std::chrono::milliseconds>(now - (a_puppet.setOffCheck - MoveSync::SET_OFF_CHECK)).count();
						REX::INFO("Puppets: {:08X}'s graph set off on a start it refused; found moving {} ms after and started again ({} so far)", a_actor->GetFormID(), after, found);
					}
				} else if (step.resent) {
					if (a_puppet.kind == Kind::kPlayer) {
						standInResyncs.fetch_add(1, std::memory_order_relaxed);
					}
					if (MoveSync::Loggable(resyncs)) {
						REX::INFO("Puppets: {:08X}'s graph was out of step with its owner's copy (moving={}); sent {} again ({} so far)", a_actor->GetFormID(), moving, step.resent, resyncs);
					}
				}
			}
		}

		// AIProcess::GetQueuedModifyInitialAnimationPose (+D343A0): set by AIProcess::DoUpdate3dModel when it rebuilt an
		// actor's 3D (and so its animation graph) before the graph's subgraphs were loaded, so it could not set the graph up.
		constexpr REL::ID QUEUED_INITIAL_POSE{ 0, 0, 2232337 };
		// (+CFDD10) whether the actor's subgraph sets (its middle-high process's three) are loaded, asked at a priority;
		// Actor::Update asks at 7.
		constexpr REL::ID SUBGRAPHS_LOADED{ 0, 0, 2231748 };
		constexpr std::uint32_t SUBGRAPH_PRIORITY = 7;

		// ExtraDataList::OverrideEssential(bool) (+2929C0): the reference's own essential setting, over its base's (see SetDown).
		constexpr REL::ID OVERRIDE_ESSENTIAL{ 0, 0, 2190653 };

		// The two above are 1.11.240's (old-gen and next-gen not read yet): without them a rebuilt graph is left as the
		// engine left it, said once in the log.
		bool GraphSetUpKnown()
		{
			static const Runtime::Feature feature{ "Puppets: rebuilt graph set-up", { QUEUED_INITIAL_POSE, SUBGRAPHS_LOADED } };
			return feature.On();
		}

		// A stand-in is essential through its reference's own override, from the moment it is placed for as long as it is
		// ours. The engine works the essential flag out again from that override, else from the base form (a settler the
		// world's own settlers share, never essential), every frame (ProcessLists) and once more inside every kill
		// (Actor::KillImpl, before it asks CanKillMe), so the kEssential SuppressBehavior sets in our update was gone by the
		// time many hits landed: the RobCo Battlezone's robots killed stand-ins 13 times in three rig runs (2026-11-23), a
		// fresh one again within 2 s, each placed again. Essential, a lethal blow from anything here (an NPC, an explosion, a
		// fall, a trap, a kill move, a script's Kill) only puts it down, and RemotePlayers stands it up at once
		// (DownRules::StandInDown::KnockedDown): its friend's own game says whether they die. The hit itself still lands as
		// before (its HitData and hit event), so what a hit on a stand-in sends its friend is unchanged. Never saved: a
		// stand-in is kept out of saves (SaveGuard). Main thread.
		void MakeEssential(RE::Actor* a_actor)
		{
			// 1.11.240's (old-gen and next-gen not read yet): without it the stand-in is laid down all the same and gets up at
			// once, said once in the log.
			static const Runtime::Feature essential{ "Puppets: downed stand-ins stay down", { OVERRIDE_ESSENTIAL } };
			static Runtime::Relocation<void (*)(RE::ExtraDataList*, bool)> overrideEssential{ OVERRIDE_ESSENTIAL };
			if (a_actor->extraList && essential.On()) {
				overrideEssential(a_actor->extraList.get(), true);
			}
			a_actor->boolFlags.set(RE::Actor::BOOL_FLAGS::kEssential);
		}

		// The essential byte of the reference's ExtraEssentialProtected (extra data 0x17): +0x18, 0 none, 1 essential, 2 not
		// (as Downed.cpp reads our player's).
		constexpr std::size_t ESSENTIAL_OVERRIDE = 0x18;

		bool OverriddenEssential(RE::Actor* a_actor)
		{
			const auto extra = a_actor->extraList.get();
			const auto data = extra ? extra->GetByType(RE::EXTRA_DATA_TYPE::kEssentialProtected) : nullptr;
			return data && reinterpret_cast<const std::uint8_t*>(data)[ESSENTIAL_OVERRIDE] == 1;
		}

		// Stand-ins' rebuilt graphs set up here (SetUpRebuiltGraph): for the dev status line.
		std::atomic<std::uint64_t> graphsSetUp{ 0 };

		// The do-nothing package a mirror is given (Actor::InitiateDoNothingPackage, +C69BF0) is made on the spot:
		// TESPackage of procedure DoNothing, flagged must-complete (packFlags bit 2), handed to Actor::PutCreatedPackage
		// (vtable 0xFA), which puts it in the AI process's current package slot (AIProcess::SetCurrentPackage). No extra
		// data and no package override: the slot alone holds it. Package evaluation (AIProcess::CheckforNewPackage_Priv,
		// +CF6620) keeps a must-complete package until its procedure is done, and DoNothing never is, so evp alone left it.
		// The engine lets go of a made package the way CheckforNewPackage_Priv does when it drops one, and ResetAI's
		// branch of Actor::EvaluatePackage does too: Actor::EndInterruptPackage(false), then, if it is still the current
		// package, the process's data for it cleared and its slot cleared. These two are that clear:
		// AIProcess::ClearCurrentDataforProcess(Actor*) (+D39880; returns at once without a middle-low process) and
		// AIProcess::ClearCurrentPackage(Actor&) (+CF16D0: ActorPackage::Clear on the slot, under its lock).
		constexpr REL::ID CLEAR_PACKAGE_DATA{ 2232435 };
		constexpr REL::ID CLEAR_CURRENT_PACKAGE{ 2231582 };

		// Do-nothing packages let go of on release (ReleaseNpc): for the log and the dev status line.
		std::atomic<std::uint32_t> doNothingsDropped{ 0 };

		// Lets go of the do-nothing package a mirror was given, as the engine would (above), so the evp after picks the
		// NPC's own. A package from the game's data, or another the engine made, is the NPC's own and stays. Main thread.
		void DropDoNothingPackage(RE::Actor* a_actor)
		{
			const auto process = a_actor->currentProcess;
			const auto package = process ? process->currentPackage.package : nullptr;
			if (!package) {
				return;
			}
			const auto packageId = package->GetFormID();
			const auto packType = package->data.packType;
			if (!PackageRelease::IsMirrorsDoNothing(packType, packageId)) {
				// Not ours: logged for the first few, so a rig run shows what a released NPC had instead.
				static std::atomic<std::uint32_t> kept{ 0 };
				if (const auto n = ++kept; MoveSync::Loggable(n)) {
					REX::INFO("Puppets: {:08X} released running package {:08X} (type {}), not a mirror's do-nothing package: left as it is ({} so far)",
						a_actor->GetFormID(), packageId, static_cast<int>(packType), n);
				}
				return;
			}
			static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor*)>  clearData{ CLEAR_PACKAGE_DATA };
			static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor&)> clearPackage{ CLEAR_CURRENT_PACKAGE };
			a_actor->EndInterruptPackage(false);
			if (process->currentPackage.package == package) {
				clearData(process, a_actor);
				clearPackage(process, *a_actor);
			}
			const auto now = process->currentPackage.package;
			if (const auto n = ++doNothingsDropped; MoveSync::Loggable(n)) {
				REX::INFO("Puppets: {:08X} released: dropped the do-nothing package {:08X}, its package now {:08X}; evp picks its own ({} so far)",
					a_actor->GetFormID(), packageId, now ? now->GetFormID() : 0, n);
			}
		}

		// What the tail of the engine's own Actor::Update does and its no-AI update does not: a graph rebuilt before its
		// subgraphs were loaded (DoUpdate3dModel queued its setup) is set up once they are, through the actor's
		// ModifyInitialAnimationStateImpl (BGSAnimationSystemUtils::InitializeActorInstant, then its initial pose). Left
		// alone, such a graph answers its variables and plays its base pose, but takes no "moveStart": a stand-in switched
		// into its frame copy before the power armor subgraphs were cached glided after its friend with its legs still
		// (0.8.7-rc1 soak, 2026-10-15 to 18), while one whose subgraphs were already loaded walked. True if it was set up.
		bool SetUpRebuiltGraph(RE::Actor* a_actor, Puppet& a_puppet)
		{
			const auto process = a_actor->currentProcess;
			if (!process || !process->middleHigh || !GraphSetUpKnown()) {
				return false;
			}
			static Runtime::Relocation<bool (*)(RE::AIProcess*)> queued{ QUEUED_INITIAL_POSE };
			static Runtime::Relocation<bool (*)(RE::AIProcess*, RE::Actor*, std::uint32_t)> loaded{ SUBGRAPHS_LOADED };
			// Asked for (ForceGraphSetUp): set up whatever the engine says, once, as a remedy for a graph that plays nothing.
			const bool forced = a_puppet.forceSetUp;
			const bool wasQueued = queued(process);
			if (!forced) {
				if (!wasQueued) {
					return false;
				}
				if (!loaded(process, a_actor, SUBGRAPH_PRIORITY)) {
					return false;  // asked again next update, as the engine does
				}
			}
			const bool wereLoaded = !forced || loaded(process, a_actor, SUBGRAPH_PRIORITY);
			static_cast<RE::IAnimationGraphManagerHolder*>(a_actor)->ModifyInitialAnimationStateImpl(false);
			// The graph is in its base state now, whatever it was told before (as for GraphRebuilt).
			a_puppet.moving = false;
			a_puppet.appliedFlags = 0;
			ActionState::Reset(a_puppet.swim);
			ActionState::Reset(a_puppet.drink);
			a_puppet.nextResync = {};
			a_puppet.setOffCheck = {};
			a_puppet.idleRelease = {};
			a_puppet.forceSetUp = false;
			a_puppet.engineSwim = false;
			std::uint32_t setUps = 0;
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(a_actor)) {
					entry->moving = false;
					entry->appliedFlags = 0;
					ActionState::Reset(entry->swim);
					ActionState::Reset(entry->drink);
					entry->nextResync = {};
					entry->setOffCheck = {};
					entry->idleRelease = {};
					// A new graph swims no swim the engine started on the old one: asked again (Swim).
					entry->engineSwim = false;
					entry->forceSetUp = false;
					setUps = ++entry->setUps;
				}
			}
			if (a_puppet.kind == Kind::kPlayer) {
				const auto count = graphsSetUp.fetch_add(1, std::memory_order_relaxed) + 1;
				if (forced || MoveSync::Loggable(static_cast<std::uint32_t>(count))) {
					REX::INFO("Puppets: {:08X}'s graph set up {} (queued={} subgraphs loaded={}; {} for it, {} in all)", a_actor->GetFormID(),
						forced ? "as asked" : "once its subgraphs loaded", wasQueued, wereLoaded, setUps, count);
				}
			}
			return true;
		}

		// The rest of the engine's Actor::Update (+C648A0, vtable 0xCF) after the initial pose (SetUpRebuiltGraph): two steps
		// that finish what an animation subgraph load left pending, which its no-AI update (vtable 0xD0, +C66150, a jump to
		// UpdateActor3DPosition) never takes.
		// - (+CB3560, ID 2230557) called with false: once a default-animation switch's subgraph has loaded (+CFE250), the
		//   request is taken (+CFE3C0) and, with the weapon away, the action the switch left pending is played (or an idle).
		// - (+CB37A0, ID 2230558) called with the process's "weapon subgraph not ready" flag (+CFE6D0, ID 2231763: the high
		//   process's byte at 0x594, set by +CFE6B0 when an earlier call found the actor unable to take it): once the weapon's
		//   subgraph has loaded (AIProcess::IsWeaponSubgraphFinishedLoading, +CFE460), or with that flag set and no request
		//   open (+CFE630), the request is taken (+CFE5D0), the flag cleared and, with the weapon drawing or drawn, the
		//   drawn-weapon action played (an idle if refused); with it away, the default-switch step above is done. Either way
		//   the weapon's bones are shown again unless an action holds them.
		// Actor_HandleItemEquip (+C686D0) hides the weapon's bones (AIProcess::SetWeaponBonesCulled(..., 1, 2)) on an equip
		// with the weapon out, asks for the new weapon's subgraph (AIProcess::RequestLoadAnimationsForWeaponChange, +CFE4E0)
		// and leaves the rest to that step. Without it a stand-in that changed weapons drawn stayed empty-handed with its drawn
		// flag set and refused attacks (DESIGN.md, stand-ins' weapons), which RedrawWeapon and DrawMatch work around by putting
		// it away and drawing it again. Called where the engine calls it: on the actor-update job thread, after the actor's
		// update and initial pose.
		constexpr REL::ID FINISH_DEFAULT_SWITCH{ 2230557 };
		constexpr REL::ID FINISH_WEAPON_SWITCH{ 2230558 };
		constexpr REL::ID WEAPON_SUBGRAPH_NOT_READY{ 2231763 };
		// Read around the two steps only to count the switches they finish; all only read. The loaded checks (+CFE250, ID
		// 2231753, and +CFE460) test the subgraph set block's requested sets (middle-high process +0x2B8, counts at +0x38 and
		// +0x78): false while those are empty, but a taken request does not plainly empty them (+D28C50 swaps them), so they
		// may stay true with nothing pending. What a switch keeps open is the actor's own request: the middle-high process's
		// arrays at 0x2F0 (default, count 0x308) and 0x330 (weapon, count 0x348), filled by +CFE2D0 and +CFE4E0 and emptied
		// when a step takes them (+D28C50); +CFE630 (ID 2231760) reads the weapon's count, nothing reads the default's.
		constexpr REL::ID          DEFAULT_SUBGRAPH_LOADED{ 2231753 };
		constexpr REL::ID          WEAPON_REQUEST_OPEN{ 2231760 };
		constexpr std::ptrdiff_t   DEFAULT_REQUEST_COUNT = 0x308;

		// The dev channel's `weapontail [on|off|bare]`: on by default; off as before (no tail), for a test against it; bare:
		// the tail with redrawOff (above MatchWeaponDrawn).
		std::atomic<bool> weaponTail{ true };
		// The switches each step finished (open before the call, taken by the step, nothing of it open after), and the
		// calls that ran a step on an open switch and left its request open (for the dev status line and weapontail). A weapon
		// switch taken by a graph that is not ready is no such one: it waits, as the engine has it wait (SubgraphSwitch.h).
		std::atomic<std::uint32_t> defaultTailRuns{ 0 };
		std::atomic<std::uint32_t> weaponTailRuns{ 0 };
		std::atomic<std::uint32_t> tailLeftOpen{ 0 };
		std::atomic<std::uint32_t> weaponWaits{ 0 };

		// The two steps (above), as Actor::Update ends. Actor-update job thread; only with the graph ready (ReadyForGraph).
		void FinishSubgraphSwitches(RE::Actor* a_actor, const Puppet& a_puppet)
		{
			if (!weaponTail.load(std::memory_order_relaxed)) {
				return;
			}
			const auto process = a_actor->currentProcess;
			if (!process) {
				return;
			}
			static REL::Relocation<void (*)(RE::Actor*, bool)>           finishDefault{ FINISH_DEFAULT_SWITCH };
			static REL::Relocation<void (*)(RE::Actor*, bool)>           finishWeapon{ FINISH_WEAPON_SWITCH };
			static REL::Relocation<bool (*)(RE::AIProcess*)>             notReady{ WEAPON_SUBGRAPH_NOT_READY };
			static REL::Relocation<bool (*)(RE::AIProcess*, RE::Actor*)> defaultLoaded{ DEFAULT_SUBGRAPH_LOADED };
			static REL::Relocation<bool (*)(RE::AIProcess*)>             weaponRequested{ WEAPON_REQUEST_OPEN };
			const auto defaultRequested = [process] {
				const auto middle = reinterpret_cast<const std::uint8_t*>(process->middleHigh);
				return middle && *reinterpret_cast<const std::uint32_t*>(middle + DEFAULT_REQUEST_COUNT) != 0;
			};
			// Each step: open before (its request, or the weapon's not-ready flag), run (the step's own test), open after.
			const bool defaultOpen = defaultRequested();
			const bool defaultRan = defaultLoaded(process, a_actor);
			finishDefault(a_actor, false);
			const bool defaultAfter = defaultRequested();
			const bool retry = notReady(process);
			const SubgraphSwitch::Open weaponBefore{ .requested = weaponRequested(process), .retry = retry };
			const bool                 weaponLoaded = process->IsWeaponSubgraphFinishedLoading(*a_actor);
			const auto state = WeaponStateOf(a_actor);
			finishWeapon(a_actor, retry);
			const SubgraphSwitch::Open weaponAfter{ .requested = weaponRequested(process), .retry = notReady(process) };
			const auto                 weaponThen = SubgraphSwitch::Judge(weaponBefore, weaponLoaded, weaponAfter);
			const bool defaultLeft = defaultOpen && defaultRan && defaultAfter;
			const bool weaponLeft = weaponThen == SubgraphSwitch::Then::kLeftOpen;
			if (SubgraphSwitch::Concerns(a_puppet.switchWait, weaponThen)) {
				auto       say = SubgraphSwitch::Say::kNothing;
				const auto waited = a_puppet.switchWait.calls;
				{
					std::scoped_lock l{ lock };
					if (const auto entry = Find(a_actor)) {
						say = SubgraphSwitch::Note(entry->switchWait, weaponThen, weaponAfter);
					}
				}
				if (say == SubgraphSwitch::Say::kWaits) {
					const auto n = weaponWaits.fetch_add(1, std::memory_order_relaxed) + 1;
					if (a_puppet.kind == Kind::kPlayer || MoveSync::Loggable(n)) {
						REX::INFO("Puppets: {:08X}'s weapon subgraph is taken and its graph is not ready for a weapon yet, as in a seat: its switch waits for that (weapon state {}; {} so far)",
							a_actor->GetFormID(), static_cast<int>(state), n);
					}
				} else if (say == SubgraphSwitch::Say::kOver && a_puppet.kind == Kind::kPlayer) {
					REX::INFO("Puppets: {:08X}'s weapon switch waits no longer, after {} updates (weapon state {})", a_actor->GetFormID(), waited, static_cast<int>(state));
				}
			}
			if (defaultLeft || weaponLeft) {
				const auto n = tailLeftOpen.fetch_add(1, std::memory_order_relaxed) + 1;
				if (MoveSync::Loggable(n)) {
					REX::INFO("Puppets: {:08X}'s {} subgraph switch still open after Actor::Update's tail (weapon state {}, retry={}; {} so far)",
						a_actor->GetFormID(), weaponLeft ? "weapon" : "default", static_cast<int>(state), retry, n);
				}
			}
			if (defaultOpen && defaultRan && !defaultAfter) {
				const auto n = defaultTailRuns.fetch_add(1, std::memory_order_relaxed) + 1;
				if (MoveSync::Loggable(n)) {
					REX::INFO("Puppets: {:08X}'s default animation subgraph loaded; its switch finished as Actor::Update would ({} so far)",
						a_actor->GetFormID(), n);
				}
			}
			if (weaponThen == SubgraphSwitch::Then::kFinished) {
				const auto n = weaponTailRuns.fetch_add(1, std::memory_order_relaxed) + 1;
				if (MoveSync::Loggable(n)) {
					REX::INFO("Puppets: {:08X}'s weapon subgraph loaded (weapon state {}, retry={}); its switch finished as Actor::Update would ({} so far)",
						a_actor->GetFormID(), static_cast<int>(state), retry, n);
				}
			}
		}

		// Dev (trace ... probe): the rows ProbeRow describes, kept until the trace drains them (DrainProbe).
		constexpr std::size_t PROBE_ROWS = 20000;
		std::atomic<bool>     probeOn{ false };
		std::mutex            probeLock;
		std::vector<ProbeRow> probeRows;
		std::uint32_t         probeDropped = 0;  // rows dropped since the last drain, the ring being full

		// The way a step from a_from to a_to goes against a_heading (radians, 0 along +y, a quarter turn along +x), as a
		// fraction of a turn: 0 ahead, 0.25 to its right, 0.5 back, 0.75 to its left (Motion::direction's). -1 for a step
		// under a tenth of a unit: it stands.
		float DirectionOfStep(const RE::NiPoint3& a_from, const RE::NiPoint3& a_to, float a_heading)
		{
			const float dx = a_to.x - a_from.x;
			const float dy = a_to.y - a_from.y;
			if (dx * dx + dy * dy < 0.01f) {
				return -1.0f;
			}
			float turn = (std::atan2(dx, dy) - a_heading) / (2.0f * std::numbers::pi_v<float>);
			turn -= std::floor(turn);
			return turn >= 1.0f ? 0.0f : turn;
		}

		// What the probe reads as a puppet's update begins, before anything is written to it. The graph is read only when
		// it is ready for us (Equipment::ReadyForGraph), as DriveAnimation writes it.
		ProbeRow ProbeBegin(RE::Actor* a_actor, const Puppet& a_puppet, std::chrono::steady_clock::time_point a_now, bool a_graphReady)
		{
			static const RE::BSFixedString& speedVar = *new RE::BSFixedString{ "Speed" };
			static const RE::BSFixedString& directionVar = *new RE::BSFixedString{ "Direction" };
			static const RE::BSFixedString& animationDrivenVar = *new RE::BSFixedString{ "bAnimationDriven" };
			ProbeRow row;
			row.at = a_now;
			row.frameAt = FrameClock::Now();
			row.frameSeconds = FrameClock::Read().realDelta;
			row.formId = a_actor->GetFormID();
			row.kind = a_puppet.kind;
			row.hasPut = a_puppet.putLast && a_puppet.put.has_value();
			if (row.hasPut) {
				row.put = a_puppet.put->position;
			}
			row.found = a_actor->data.location;
			if (const auto root = a_actor->Get3D()) {
				row.hasDrawn = true;
				row.drawn = root->world.translate;
			}
			const auto process = a_actor->currentProcess;
			if (const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr) {
				row.hasController = true;
				row.controllerState = static_cast<std::int32_t>(controller->context.m_currentState);
				row.controllerFlags = controller->flags;
				row.supportCount = controller->supportCount;
				row.outVelocityZ = controller->outVelocity[2];
			}
			if (const auto middle = process ? process->middleHigh : nullptr) {
				row.feedDirection = GraphChannels::DirectionOf(middle->rotation.z);
				row.feedSpeed = middle->desiredSpeed;
			}
			if (const auto high = process ? process->high : nullptr) {
				row.channelsFrozen = high->freezeGraphLocomotionChannels ? 1 : 0;
				row.eventsFrozen = high->freezeGraphLocomotionEvents ? 1 : 0;
			}
			if (a_graphReady) {
				static const RE::BSFixedString& freezeDirectionVar = *new RE::BSFixedString{ "bFreezeDirectionUpdate" };
				static const RE::BSFixedString& freezeSpeedVar = *new RE::BSFixedString{ "bFreezeSpeedUpdate" };
				static const RE::BSFixedString& graphDrivenVar = *new RE::BSFixedString{ "bGraphDriven" };
				static const RE::BSFixedString& forwardStateVar = *new RE::BSFixedString{ "iSyncForwardState" };
				const auto graph = static_cast<const RE::IAnimationGraphManagerHolder*>(a_actor);
				float      value = 0.0f;
				if (graph->GetGraphVariableImplFloat(directionVar, value)) {
					row.directionRead = value;
				}
				if (graph->GetGraphVariableImplFloat(speedVar, value)) {
					row.speedRead = value;
				}
				bool driven = false;
				row.animationDriven = graph->GetGraphVariableImplBool(animationDrivenVar, driven) && driven;
				bool flag = false;
				if (graph->GetGraphVariableImplBool(freezeDirectionVar, flag)) {
					row.freezeDirection = flag ? 1 : 0;
				}
				if (graph->GetGraphVariableImplBool(freezeSpeedVar, flag)) {
					row.freezeSpeed = flag ? 1 : 0;
				}
				if (graph->GetGraphVariableImplBool(graphDrivenVar, flag)) {
					row.graphDriven = flag ? 1 : 0;
				}
				std::int32_t state = 0;
				if (graph->GetGraphVariableImplInt(forwardStateVar, state)) {
					row.forwardState = state;
				}
			}
			row.directionSent = a_puppet.target.direction;
			row.speedSent = a_puppet.target.speed;
			row.flags = a_puppet.target.flags;
			row.engine = a_puppet.engineTally;
			row.engineHeld = engineMove.load(std::memory_order_relaxed) != StandInMove::Mode::kLet;
			// The way the engine walked it since, in its own frame as the engine's movement calls ask it (GraphChannels::LocalWayOf).
			row.engineWay = GraphChannels::LocalWayOf(a_puppet.engineTally.askedX, a_puppet.engineTally.askedY);
			row.legs = legsMode.load(std::memory_order_relaxed);
			row.polls = a_puppet.polls;
			row.heldAtPoll = a_puppet.heldAtPoll;
			row.channelDirection = a_puppet.channelDirection;
			row.channelSpeed = a_puppet.channelSpeed;
			row.actionsQueued = a_puppet.actionsQueued;
			row.moveMode = a_puppet.target.moveMode;
			row.gait = static_cast<std::uint8_t>(a_puppet.gait);
			return row;
		}

		// ... and where the update puts it, how (a_mode, with the drive's a_error) and the Direction its legs play: the row is kept.
		// a_from: where the body was as the update before ended, for one the engine moved (the row has no put then): the way it
		// really went is from there.
		void ProbeEnd(ProbeRow& a_row, const RE::NiPoint3& a_target, float a_heading, MotionDrive::Moved a_mode, float a_error, float a_played,
			std::optional<RE::NiPoint3> a_from = std::nullopt)
		{
			a_row.target = a_target;
			a_row.heading = a_heading;
			a_row.mode = a_mode;
			a_row.error = a_error;
			a_row.directionPlayed = a_played;
			a_row.directionReal = a_from ? DirectionOfStep(*a_from, a_target, a_heading) : a_row.hasPut ? DirectionOfStep(a_row.put, a_target, a_heading) : -1.0f;
			std::scoped_lock l{ probeLock };
			if (probeRows.size() >= PROBE_ROWS) {
				++probeDropped;
				return;
			}
			probeRows.push_back(a_row);
		}

		// Its last update was not ours, or put it nowhere (held, its own AI, a ragdoll): the next one has nothing to compare
		// where it is found with.
		void ForgetPut(RE::Actor* a_actor, const Puppet& a_puppet)
		{
			if (!a_puppet.putLast) {
				return;
			}
			std::scoped_lock l{ lock };
			if (const auto entry = Find(a_actor)) {
				entry->putLast = false;
			}
		}

		// Something in the engine moved it between our updates: found by more than this far from where it was put.
		constexpr float ENGINE_MOVED = 0.5f;
		constexpr float ENGINE_MOVED_SPEED = 10.0f;  // units/second: counted while its target moves faster (still frames are RemotePlayers' offSpot)

		// The engine-driven mode (EngineDrive.h, puppetdrive move on), 1.11.240 by Address Library ID: what each was read for.
		constexpr REL::ID     MOVE_STEP_CALLER{ 2229753 };  // +C66160: the actor's movement and animation step, in its job (+DB9C00)
		constexpr std::size_t MOVE_STEP_CALL = 0x120;       // ... its one call of the movement step, E8 at +C66280
		constexpr REL::ID     MOVE_STEP{ 2229759 };         // +C66910: the movement controller's step, then Actor::ApplyMovementDelta
		constexpr REL::ID     ANIMATION_DRIVEN{ 2229765 };  // +C67430: Actor+0x43C bit 8 as the movement step reads it (its graph moves it)
		constexpr REL::ID     KNOCKED_OR_UP{ 2229912 };     // +C74250: the movement step's test that holds a ragdolled, knocked or rising actor still
		constexpr REL::ID     LOOP_MOVE_STEP{ 2234008 };    // +DA9EE0: the loop over the high actors that calls +C66160 with no Actor::Update after
		constexpr std::size_t LOOP_MOVE_STEP_RETURN = 0x114;  // ... its call's return: the call at +DA9FEF (E8 to +C66160), 5 bytes
		constexpr REL::ID     SET_DESIRED_SPEED{ 2232365 }; // +D35520: (AIProcess*, float) writes MiddleHighProcessData+0x428 (desiredSpeed)
		constexpr REL::ID     SET_MOVE_ANGLE{ 2232369 };    // +D355C0: (AIProcess*, float) writes MiddleHighProcessData+0xC0 (rotation.z)
		constexpr REL::ID     SET_SWIMMING{ 2230399 };      // +CA5F90: (Actor*, bool) the swim bit, and the swim start or stop action as it changes
		constexpr REL::ID     CONTROLLER_RESET{ 2278188 };  // +1894D10: (bhkCharacterController*) its last step's cache cleared (a warp's)
		constexpr std::size_t MOVE_STEP_STUB = 14;          // what a write_call<5> takes of the trampoline

		using MoveStepFn = void (*)(RE::Actor*, float);
		MoveStepFn        originalMoveStep = nullptr;
		std::atomic<bool> moveStepHooked{ false };

		// The legs' speed and movement direction given to a_actor's process with the engine's own setters, where its movement
		// step gives the movement controller's (+C66910 calls +D35520 and +D355C0 with them). The same fields Feed writes.
		void GiveLegs(RE::Actor* a_actor, const Channels& a_channels)
		{
			const auto process = a_actor->currentProcess;
			if (!process) {
				return;
			}
			static REL::Relocation<void (*)(RE::AIProcess*, float)> setSpeed{ SET_DESIRED_SPEED };
			static REL::Relocation<void (*)(RE::AIProcess*, float)> setAngle{ SET_MOVE_ANGLE };
			setSpeed(process, a_channels.speed);
			setAngle(process, a_channels.angle);
		}

		// The engine frame now: its frame timer's last time (FrameClock::Raw::lastTime), the same for every call in one frame.
		std::uint64_t EngineFrameNow()
		{
			return FrameClock::Read().lastTime;
		}

		// The engine's movement step of an actor (+C66910), from its call in +C66160. +C66160 has three callers: the actor's own
		// job (+DB9C42, before its animation update and Actor::Update: UpdateHook), the player's (+C34FFA: not a puppet), and a
		// loop over the process lists' highActorHandles (+DA9EE0, run when ProcessLists+0x215 is set) with no Actor::Update after
		// it. With puppetdrive move on, a live puppet our update drives has the engine's step run as it is (the movement
		// controller, its writes to the process: +D35520/+D355C0 the speed and direction, +D35600/+D35640/+D35680/+D356C0/
		// +D35700 the rest of the rotation and its speed, +D35560 the animation speed at MiddleHighProcessData+0x42C, read by
		// IMovementState slot 6 +CB1AB0 and the save +D02F40; the vtable +0x928 call; +CB0EF0) and only the movement call it
		// makes is given our step (engineAsk, ApplyMovementDeltaHook): the path's velocity times the time since its last step
		// plus a bounded part of how far the body is off its path, in its own frame, with the turn to its path's heading. Its
		// legs are given before and after the call. Actor_Move and the character controller carry the body (collision,
		// step-up, ground, gravity, a real velocity) and our update puts it nowhere. Not while the engine's step holds it still
		// (EngineDrive::Stilled: knocked, getting up, reanimating, sitting), its friend is in the air (EngineDrive::Airborne: the
		// controller drops a step's height there), its graph drives it, a body too far off, or anything else: the engine's own
		// step, and our update places it as before. A second time in one engine frame (the other caller), the engine's step with
		// its movement call skipped: its controller's walk would move it again with nothing of ours to put it back, and a zero
		// step would zero its velocity. Every other
		// actor goes straight to the engine's.
		void MoveStepHook(RE::Actor* a_this, float a_delta)
		{
			if (!engineDriven.load(std::memory_order_relaxed) || puppetCount.load(std::memory_order_relaxed) == 0 || hookedVtable == 0 ||
				*reinterpret_cast<const std::uintptr_t*>(a_this) != hookedVtable || !originalApplyMovement) {
				originalMoveStep(a_this, a_delta);
				return;
			}
			// Only a puppet is read further: any other NPC takes the lock once and nothing of the engine is asked of it.
			const bool isPuppet = [&] {
				std::scoped_lock l{ lock };
				return Find(a_this) != nullptr;
			}();
			if (!isPuppet) {
				originalMoveStep(a_this, a_delta);
				return;
			}
			const auto          now = std::chrono::steady_clock::now();
			const std::uint64_t frame = EngineFrameNow();
			// Called from the loop over the high actors (+DA9EE0) rather than the actor's job: its call's return address among the
			// next frames up (this hook is reached by a jump from the trampoline: +C66160's, then its caller's).
			void*                callers[3]{};
			const auto           seen = RtlCaptureStackBackTrace(1, 3, callers, nullptr);
			static const std::uintptr_t loopReturn = HookChain::Site(LOOP_MOVE_STEP.id(), LOOP_MOVE_STEP_RETURN - 5, MOVE_STEP_CALLER.address()) + 5;
			bool                 fromLoop = false;
			for (unsigned short i = 0; i < seen; ++i) {
				fromLoop = fromLoop || reinterpret_cast<std::uintptr_t>(callers[i]) == loopReturn;
			}
			// What is read of the actor outside the lock (the engine's calls take none of ours): its space (as UpdateHook's glide
			// has it), its graph's hold, whether the engine's step holds it still, death, swim bit, place.
			const auto          parent = a_this->GetParentCell();
			const std::uint32_t cell = !parent ? 0u : parent->IsInterior() ? parent->GetFormID() : parent->worldSpace ? parent->worldSpace->GetFormID() : 0u;
			static REL::Relocation<bool (*)(RE::Actor*)> animationDriven{ ANIMATION_DRIVEN };
			static REL::Relocation<bool (*)(RE::Actor*)> knockedOrUp{ KNOCKED_OR_UP };
			const bool  graphDrives = animationDriven(a_this);
			const auto& state = static_cast<const RE::ActorState&>(*a_this);
			const bool  stilled = EngineDrive::Stilled(knockedOrUp(a_this), state.reanimating != 0, state.knockState, state.lifeState, static_cast<std::int32_t>(a_this->DoGetSitSleepState()));
			const bool  dead = a_this->IsDead(false);
			const bool  swimming = (state.moveMode & EngineDrive::SWIM_BIT) != 0;
			const auto& location = a_this->data.location;
			const MotionDrive::Vec found{ location.x, location.y, location.z };
			// Its body as the engine's step moves it: the character controller (none until its 3D is in, +C5F600).
			const auto        process = a_this->currentProcess;
			const auto* const controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;

			auto              who = EngineDrive::Who::kOurs;
			EngineDrive::Step step;
			MotionDrive::Vec  eased;
			MotionDrive::Vec  target;
			float             heading = 0.0f;
			float             dt = 0.0f;
			std::uint64_t     snaps = 0;
			bool              snapped = false;  // put on its path here, before the engine's step, which makes no movement call
			std::optional<Channels> fed;  // its graph drives it: its legs, given again after the engine's step
			{
				std::scoped_lock l{ lock };
				const auto entry = Find(a_this);
				if (entry) {
					EngineDrive::Facts facts;
					facts.live = entry->hasTarget && !entry->held && !entry->down && now >= entry->aiUntil && !(entry->kind == Kind::kNpc && dead);
					facts.gliding = driveMode.load(std::memory_order_relaxed) == Drive::kGlide && !entry->target.place;
					facts.started = entry->drive.started;  // a new space since is a snap (EngineDrive::Arrival)
					facts.again = (entry->engineStepped && entry->engineFrame.frame == frame) || entry->engineSnapFrame == frame;
					facts.stilled = stilled;
					facts.body = controller && a_this->Get3D();
					auto path = entry->target.path;
					if (path.Empty()) {
						path.Add({ now, entry->target.position.x, entry->target.position.y, entry->target.position.z, entry->target.heading });
					}
					const auto here = path.At(now);
					// A jump or fall its graph was told and has not landed (JumpTell.h): by its friend's height since they left the
					// ground by their states, not by the state, which flickers in and out of the air on flat ground; or a take-off
					// JumpTell has not called yet: the state in the air with their path above the body (EngineDrive::Airborne).
					facts.airborne = EngineDrive::Airborne(entry->takeOff, (entry->appliedFlags & Protocol::kInAir) != 0, (entry->target.flags & Protocol::kInAir) != 0,
						here ? here->z - found.z : 0.0f, now);
					facts.animationDriven = graphDrives;
					who = EngineDrive::Decide(facts);
					engineStats.Placed(who);
					entry->engineCounts.Placed(who);
					if (fromLoop) {
						++engineStats.fromLoop;
						++entry->engineCounts.fromLoop;
					}
					if (who == EngineDrive::Who::kGraph) {
						fed = entry->fed;
					}
					if (who == EngineDrive::Who::kAgain) {
						// It took our step this frame already: the engine's step makes no movement call this time (its movement
						// controller's walk would move it a second time, with no update of ours to put it back; a zero step would set the
						// controller's velocity to nothing and stall it): the body keeps the velocity of the frame's real step.
						entry->engineAsk = EngineAsk{ {}, 0.0f, false };  // move false: the call is skipped
						entry->engineTook = false;
						entry->engineDrives = true;
					}
					if (who == EngineDrive::Who::kEngine) {
						if (!here) {
							who = EngineDrive::Who::kOurs;
						} else {
							const float window = entry->target.lookAhead > 0.0f ? entry->target.lookAhead : MotionDrive::DEFAULT.lookAhead;
							dt = std::chrono::duration<float>(now - entry->drive.at).count();
							eased = EngineDrive::Ease(entry->drive.velocity, MotionDrive::PathVelocity(path, now, window), dt, window);
							target = MotionDrive::Of(*here);
							heading = here->heading;
							// A jump first (a travel, a teleport, a door, a fresh or rebuilt body), then the step's own snaps.
							const auto arrival = EngineDrive::Arrival(found, target, cell == entry->driveCell, controller == entry->engineBody);
							entry->engineBody = controller;
							if (arrival != EngineDrive::Snap::kNone) {
								const auto off = target - found;
								step.snap = arrival;
								step.error = off.LengthXY();
								step.errorZ = std::abs(off.z);
							} else {
								step = EngineDrive::Plan(found, target, eased, dt, swimming);
							}
							if (step.snap != EngineDrive::Snap::kNone) {
								// Put on its path now, before the engine's step (below, outside the lock), and again by UpdateHook after
								// it; the step makes no movement call this frame (as kAgain), so nothing moves it from the old spot.
								entry->engineSnap = true;
								entry->engineSnapFrame = frame;
								entry->engineJump = EngineDrive::Jumped(step.snap);
								entry->engineAsk = EngineAsk{ {}, 0.0f, false };
								entry->engineTook = false;
								entry->engineDrives = true;
								engineStats.Snapped(step);
								entry->engineCounts.Snapped(step);
								snaps = engineStats.Snaps();
								snapped = true;
								who = EngineDrive::Who::kOurs;
							} else {
								entry->engineAsk = EngineAsk{ step.delta, heading };
								entry->engineTook = false;
								entry->engineDrives = true;  // before the call: its move-finish sink runs inside it
							}
						}
					}
				}
			}
			if (snapped) {
				// As our update puts it with the mode off: the reference and its character controller both, the controller's
				// velocity zeroed (Actor::SetPosition(pos, true), +C60B50, ID 2229706: +1894C50 warps the controller, slot 0x34,
				// as the controller's own step warps it inside the engine's step, +1896010, ID 2278207). Then its cache of its last step is
				// cleared as the engine clears it after it sets a controller's transform itself (+1894D10, ID 2278188, called by
				// +1896010 and for every controller by +C00AB0): its collector refs released and ClearPreviousStepCachedDataImpl
				// (slot 0x36), so its next step starts from where it is put.
				a_this->SetPosition(RE::NiPoint3{ target.x, target.y, target.z }, true);
				a_this->SetHeading(heading);
				if (const auto body = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr) {
					static REL::Relocation<void (*)(RE::bhkCharacterController*)> resetController{ CONTROLLER_RESET };
					resetController(body);
				}
				if (MoveSync::Loggable(static_cast<std::uint32_t>(snaps))) {
					REX::INFO("Puppets: {:08X} was {:.0f} u off its path across the ground and {:.0f} up or down ({}): put on it, its character controller with it ({} snaps so far)",
						a_this->GetFormID(), step.error, step.errorZ, EngineDrive::Name(step.snap), snaps);
				}
			}
			originalMoveStep(a_this, a_delta);
			if (who == EngineDrive::Who::kAgain || snapped) {
				std::scoped_lock l{ lock };
				if (const auto entry = Find(a_this)) {
					entry->engineAsk.reset();
					entry->engineTook = false;
					entry->engineDrives = false;
				}
				return;
			}
			if (who != EngineDrive::Who::kEngine) {
				// Its graph driving it, the engine's step asked the movement call nothing, so nothing put its legs back after it.
				if (fed) {
					GiveLegs(a_this, *fed);
				}
				return;
			}
			std::scoped_lock l{ lock };
			const auto       entry = Find(a_this);
			if (!entry) {
				return;
			}
			const bool took = entry->engineTook;
			entry->engineAsk.reset();
			entry->engineTook = false;
			entry->engineDrives = false;
			engineStats.Took(step, dt, took);
			entry->engineCounts.Took(step, dt, took);
			if (!took) {
				return;  // the engine's step made no movement call: our update places it
			}
			// The drive's velocity and time are this step's; its place is where the body is as the update finds it (HandBack).
			entry->drive.velocity = eased;
			entry->drive.at = now;
			entry->engineStepped = true;
			entry->engineFrame = { target, step.velocity, heading, dt, step.error, frame };
		}

		// The engine's movement call with our step (MoveStepHook set engineAsk, and the engine's step called it): in the actor's
		// own frame, with the turn to its path's heading, and its legs given before (Actor_Move reads the desired speed for the
		// controller) and after (the call's motion feedback writes over them). False: no step of ours was set for it.
		bool TakeEngineAsk(RE::Actor* a_this, float a_timeDelta)
		{
			std::optional<EngineAsk> ask;
			std::optional<Channels>  fed;
			{
				std::scoped_lock l{ lock };
				const auto       entry = Find(a_this);
				if (!entry || !entry->engineDrives || !entry->engineAsk) {
					return false;
				}
				ask = entry->engineAsk;
				entry->engineAsk.reset();  // one call takes it
				entry->engineTook = true;
				fed = entry->fed;
				const auto local = EngineDrive::ToLocal(ask->delta, ask->heading);
				// The step asked; what the body really moved by is the update's to measure (it reads the body the call left).
				if (ask->move) {
					entry->engineTally.Add({ local.x, local.y, local.z }, {});
				}
			}
			if (!ask->move) {
				// The frame's second call, skipped: its legs given back over the movement controller's the step wrote.
				if (fed) {
					GiveLegs(a_this, *fed);
				}
				return true;
			}
			if (fed) {
				GiveLegs(a_this, *fed);
			}
			const auto          local = EngineDrive::ToLocal(ask->delta, ask->heading);
			const RE::NiPoint3A delta{ local.x, local.y, local.z };
			const RE::NiPoint3  turn{ 0.0f, 0.0f, EngineDrive::TurnBy(a_this->data.angle.z, ask->heading) };
			originalApplyMovement(a_this, a_timeDelta, delta, turn);
			if (fed) {
				GiveLegs(a_this, *fed);
			}
			return true;
		}

		// Our update's swim for a puppet: with puppetdrive move on (a_on), its friend's move mode with the swim bit the engine's
		// own call last left (EngineDrive::MoveModeOf), and when the friend's swimming differs from that, the engine's own swim
		// start or stop (+CA5F90: sets or clears the bit, performs the swim start or stop action on its graph and refreshes its
		// process); with it off, a stop for a puppet whose swim the engine started while it was on. Then the character
		// controller's wanted state the way Actor::Update (+C648A0) gives it (EngineDrive::WantStateFor), whether or not a stop
		// ran. a_ask false (its graph not ready, lying down): nothing is asked, on a later update. Actor::Update itself is not
		// run for a puppet (UpdateNoAI): it is where the engine would find the water (+4CAE50 against the actor's height) and
		// do this.
		void Swim(RE::Actor* a_actor, const Puppet& a_puppet, bool a_on, bool a_ask)
		{
			auto& state = static_cast<RE::ActorState&>(*a_actor);
			if (a_on) {
				state.moveMode = EngineDrive::MoveModeOf(a_puppet.target.moveMode, a_puppet.engineSwim);
			}
			if (!a_ask) {
				return;
			}
			const bool friendSwims = a_on && EngineDrive::Swims((a_puppet.target.flags & Protocol::kSwimming) != 0, a_puppet.target.moveMode);
			const auto ask = EngineDrive::SwimAskFor(friendSwims, a_puppet.engineSwim);
			if (!a_on && ask == EngineDrive::SwimAsk::kNothing) {
				return;  // off, and nothing of the engine's swim to give back: as before the mode
			}
			bool performed = true;
			if (ask != EngineDrive::SwimAsk::kNothing) {
				static REL::Relocation<bool (*)(RE::Actor*, bool)> setSwimming{ SET_SWIMMING };
				const bool    start = ask == EngineDrive::SwimAsk::kStart;
				performed = setSwimming(a_actor, start);
				std::uint32_t count = 0;
				{
					std::scoped_lock l{ lock };
					engineStats.Swam(start, performed);
					if (const auto entry = Find(a_actor)) {
						entry->engineSwim = start;  // the bit as +CA5F90 left it, the action performed or not
						entry->engineCounts.Swam(start, performed);
					}
					count = start ? engineStats.swimStarts + engineStats.swimStartsRefused : engineStats.swimStops + engineStats.swimStopsRefused;
				}
				if (count == 1 || MoveSync::Loggable(count)) {
					REX::INFO("Puppets: {:08X} {} swimming {} (the engine's swim {} {}; {} so far)", a_actor->GetFormID(), start ? "starts" : "stops",
						!a_on ? "as puppetdrive move goes off" : start ? "as its friend swims" : "as its friend no longer does", start ? "start" : "stop", performed ? "performed" : "refused", count);
				}
			}
			const auto process = a_actor->currentProcess;
			const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
			if (!controller) {
				return;
			}
			const auto current = static_cast<std::int32_t>(controller->context.m_currentState);
			const auto wanted = static_cast<std::int32_t>(controller->wantState.underlying());
			const auto want = EngineDrive::WantStateFor(ask, performed, friendSwims, current, wanted, Equipment::InPowerArmor(a_actor));
			if (want >= 0) {
				controller->wantState = static_cast<RE::hknpCharacterState::hknpCharacterStateType>(want);
			}
		}

		void UpdateHook(RE::Actor* a_this, float a_delta)
		{
			if (puppetCount.load(std::memory_order_relaxed) == 0) {
				originalUpdate(a_this, a_delta);
				return;
			}

			std::optional<Puppet> puppet;
			{
				std::scoped_lock l{ lock };
				if (const auto it = puppets.find(a_this); it != puppets.end() && it->second.formId == a_this->GetFormID()) {
					puppet = it->second;
					it->second.engineTally = {};  // the engine's movement since this update (the probe's)
					it->second.polls = 0;         // ... and what its post-channel functor saw (PostChannelsHook)
					it->second.heldAtPoll = -1;
					it->second.channelDirection = -1.0f;
					it->second.channelSpeed = -1.0f;
					it->second.actionsQueued = 0;
					// Fed again below only by an update that drives its legs: every other way out of this one (a dead mirror,
					// its own AI's turn, furniture, no target yet) leaves the engine's own speed and direction in its process,
					// and the movement call (ApplyMovementDeltaHook) writes none of ours over them.
					it->second.fed.reset();
					// Its friend in the air by the state it is drawn from, or just landed (StandInMove::Air: engine air), or put at a height
					// of its own (a driver on their seat).
					it->second.air.Saw(StandInMove::OwnsHeight((it->second.target.flags & Protocol::kInAir) != 0, it->second.target.ownHeight), std::chrono::steady_clock::now());
					// What the engine's movement step did with it this frame (MoveStepHook), for this update only.
					it->second.engineStepped = false;
					it->second.engineSnap = false;
					it->second.engineJump = false;
				}
			}

			if (!puppet) {
				originalUpdate(a_this, a_delta);
				return;
			}

			// A mirrored NPC that died here ragdolls normally.
			if (puppet->kind == Kind::kNpc && a_this->IsDead(false)) {
				ForgetPut(a_this, *puppet);
				if (puppet->drive.started) {
					Restart(a_this);
				}
				originalUpdate(a_this, a_delta);
				return;
			}
			// A stand-in says nothing of its own, whichever update runs it: its own AI (below) is where its hellos and idle
			// chatter would come from.
			if (puppet->kind == Kind::kPlayer) {
				Quiet(a_this, *puppet);
			}
			// Climbing into or out of power armor is a furniture interaction the AI drives: let it.
			const auto now = std::chrono::steady_clock::now();
			if (now < puppet->aiUntil) {
				ForgetPut(a_this, *puppet);
				if (puppet->drive.started) {
					Restart(a_this);
				}
				originalUpdate(a_this, a_delta);
				return;
			}

			SuppressBehavior(a_this, puppet->kind);
			if (puppet->kind == Kind::kPlayer) {
				KeepHealthy(a_this);
			}
			// Nothing is told its graph (variables, events, draw and holster actions) while the engine has no settled 3D and graph
			// for it: a graph handling an event as it is built or swapped crashed a host as a friend joined (Equipment::ReadyForGraph).
			const bool graphReady = Equipment::ReadyForGraph(a_this, "puppet animation");
			// Held for furniture (Hold): in it, the furniture's own graph and marker place and animate it; on its way in, or
			// left beside it, it stands where it is with its legs stopped. Neither its target's spot nor its locomotion events
			// reach it: the spot is on the seat (followed, it stood on the couch), and "moveStart" and the rest would fight the
			// furniture's graph. Its desired movement is none, or the engine feeds the graph the walk it had.
			if (puppet->held) {
				ForgetPut(a_this, *puppet);
				if (puppet->drive.started) {
					Restart(a_this);  // let go, it glides on from where it stands: the release is blended
				}
				if (const auto process = a_this->currentProcess) {
					if (const auto middle = process->middleHigh) {
						middle->desiredSpeed = 0.0f;
					}
					if (const auto high = process->high) {
						high->pathingDesiredMovementSpeed = {};
						high->pathingCurrentMovementSpeed = {};
					}
				}
				a_this->UpdateNoAI(a_delta);
				if (!graphReady) {
					return;
				}
				SetUpRebuiltGraph(a_this, *puppet);
				FinishSubgraphSwitches(a_this, *puppet);
				if (!OccupiedFurniture(a_this)) {
					auto still = *puppet;
					still.target.speed = 0.0f;
					still.target.flags = static_cast<std::uint8_t>(still.target.flags & ~(Protocol::kInAir | Protocol::kJumping));
					DriveAnimation(a_this, still);
				}
				return;
			}
			// Lying down for its downed friend (SetDown): put where they lie, with no movement, locomotion, aim or draw; the
			// engine's downed pose plays in its graph.
			const float speed = puppet->moving && !puppet->down ? puppet->target.speed : 0.0f;
			std::optional<Channels> feeding;  // its legs' speed and Direction given to its process (Feed): also to its channels (puppetlegs)
			if (puppet->hasTarget) {
				// Dev: read before anything is written (ProbeRow).
				std::optional<ProbeRow> probe;
				if (probeOn.load(std::memory_order_relaxed)) {
					probe = ProbeBegin(a_this, *puppet, now, graphReady);
				}
				// Found elsewhere than its last update put it, while it moves: the engine moved it between our updates.
				std::optional<float> engineMoved;
				if (puppet->putLast && puppet->put && puppet->target.speed > ENGINE_MOVED_SPEED) {
					engineMoved = a_this->data.location.GetDistance(puppet->put->position);
				}
				const bool        glide = driveMode.load(std::memory_order_relaxed) == Drive::kGlide && !puppet->target.place;
				MotionDrive::Step step;
				MotionDrive::Vec  drawn;  // gliding: the way it is drawn going, units a second
				bool              engineStep = false;  // puppetdrive move on: the engine's movement step moved it this frame with our step
				auto              placeAt = now;
				if (glide) {
					// Moved from where it was drawn last frame by its path's velocity, with what it is off its path blended out
					// (MotionDrive.h): every frame steps as far as the time since its last update, however unevenly the states it
					// is drawn from were stamped. Put there instead on its first frame, after a stall, far off, or in another cell
					// than it was driven in (a door, a fast travel). The time is the moment this update runs (GlideClock::kWall):
					// the engine's frame timer (kFrame) gives each frame the length of the frame before it, so on frames of
					// uneven length (the rig's VM: 8 and 69 ms in turn) a 69 ms step was drawn 8 ms after the last and an 8 ms
					// one 69 ms after it, a stall and a leap on every pair once nothing else moved it (StandInMove.h).
					// puppetdrive move on: the time of the update whatever the clock (its engine-moved frames are on it, MoveStepHook), so
					// a placed frame after one the engine moved steps from the same clock.
					const bool engineOn = engineDriven.load(std::memory_order_relaxed);
					placeAt = engineOn || glideClock.load(std::memory_order_relaxed) == GlideClock::kWall ? now : FrameClock::Now();
					// Its space: an interior cell, or the worldspace outdoors (crossing an exterior cell's edge is no new space).
					const auto parent = a_this->GetParentCell();
					const std::uint32_t cell = !parent ? 0u : parent->IsInterior() ? parent->GetFormID() : parent->worldSpace ? parent->worldSpace->GetFormID() : 0u;
					if (cell != puppet->driveCell) {
						Restart(*puppet);
						puppet->driveCell = cell;
					}
					// puppetdrive move on (EngineDrive.h): the engine's movement step earlier in this actor job moved it with our step
					// (MoveStepHook), so its path's place and the way it was driven are that step's and it is put nowhere; or it found
					// the body too far off to catch up with, and it is put on its path here. Only this engine frame's step: one taken
					// by the loop over the high actors (+DA9EE0) in a frame with no update after it is not this update's.
					engineStep = engineOn && puppet->engineStepped && puppet->engineFrame.frame == EngineFrameNow() && puppet->drive.started;
					if (puppet->engineSnap) {
						Restart(*puppet);
					}
					const float dt = engineStep ? puppet->engineFrame.dt : puppet->drive.started ? std::chrono::duration<float>(placeAt - puppet->drive.at).count() : 0.0f;
					auto        path = puppet->target.path;
					if (path.Empty()) {
						path.Add({ placeAt, puppet->target.position.x, puppet->target.position.y, puppet->target.position.z, puppet->target.heading });
					}
					MotionDrive::Tuning tuning;
					tuning.heightFromPath = glideVertical.load(std::memory_order_relaxed) == GlideVertical::kPath;
					if (puppet->target.lookAhead > 0.0f) {
						tuning.lookAhead = puppet->target.lookAhead;
					}
					const auto& found = a_this->data.location;
					// Where the engine left the body is where its glide goes on from, on a frame the engine moved and on a placed
					// one after it (EngineDrive::HandBack): its step's aim is not where a slope or a wall let it get to.
					if ((engineStep || puppet->engineLast) && puppet->drive.started && !puppet->engineSnap) {
						EngineDrive::HandBack(puppet->drive, MotionDrive::Vec{ found.x, found.y, found.z });
					}
					if (engineStep) {
						const auto& frame = puppet->engineFrame;
						step.position = frame.target;
						step.velocity = frame.velocity;
						step.heading = frame.heading;
						step.error = frame.error;
						step.stepped = frame.dt > 0.0f;
					} else if (puppet->engineSnap) {
						step = MotionDrive::Advance(puppet->drive, path, placeAt, tuning);  // not started, no place found: put on its path
						if (puppet->engineJump) {
							// At rest where it is put (EngineDrive::Jumped): across a jump its path's velocity is the jump itself.
							puppet->drive.velocity = {};
							step.velocity = {};
						}
					} else {
						step = MotionDrive::Advance(puppet->drive, path, placeAt, tuning, MotionDrive::Vec{ found.x, found.y, found.z });
					}
					puppet->target.position = { step.position.x, step.position.y, step.position.z };
					puppet->target.heading = step.heading;
					drawn = step.stepped ? step.velocity : puppet->drive.velocity;
					// A person's legs play the way it is drawn going, not the way its owner's legs played: the two part where
					// the owner's graph's Direction is not the way they went (a strafe it blends late, the sideways run on a
					// forward run), and the legs could only show the drawn way. A creature's graph turns it to go where it goes.
					if (!puppet->down && puppet->graph.family == MirrorGait::Family::kPerson && legsFrom.load(std::memory_order_relaxed) == LegsFrom::kDrawn) {
						puppet->target.direction = puppet->legs.Next(drawn, step.heading, puppet->target.direction, step.stepped ? dt : 0.0f);
					}
				} else {
					// Where its path (MotionPath.h) is at the time of the frame the engine moves all else by (FrameClock.h): not
					// where it was when our frame's work last ran, nor at the moment this update runs, which comes up to a frame
					// off that pace in a game that skips frames unevenly. So it steps as far each frame as everything else drawn
					// with it.
					placeAt = FrameClock::PlaceAt(now);
					if (const auto at = puppet->target.path.At(placeAt)) {
						puppet->target.position = { at->x, at->y, at->z };
						puppet->target.heading = at->heading;
					}
				}
				if (probe) {
					// How it was moved, and the Direction its legs play this update (DriveAnimation writes target.direction:
					// gliding, the one Legs gave from the way it is drawn going, not the sender's ProbeBegin read). -1: none is
					// written (down, or its graph not ready).
					const auto mode = engineStep ? MotionDrive::Moved::kEngine : MotionDrive::MovedBy(glide, step);
					const float played = puppet->down || !graphReady ? -1.0f : puppet->target.direction;
					if (engineStep) {
						// Moved by the engine: the row's place and heading are the body's as the engine left it (found), not its
						// path's, and what the engine applied is how far the body really went since the update before (where that
						// one left it), in its own frame: against what was asked (ApplyMovementDeltaHook), the frame conversion's
						// check. Its direction is the way the body went.
						const auto& body = a_this->data.location;
						const float facing = a_this->data.angle.z;
						std::optional<RE::NiPoint3> from;
						if (puppet->engineLast) {
							from = puppet->bodyLast;
							const auto real = EngineDrive::ToLocal({ body.x - from->x, body.y - from->y, body.z - from->z }, puppet->engineFrame.heading);
							probe->engine.applied = real.LengthXY();
							probe->engine.appliedZ = real.z;
							probe->realX = real.x;
							probe->realY = real.y;
						}
						ProbeEnd(*probe, body, facing, mode, step.error, played, from);
					} else {
						ProbeEnd(*probe, puppet->target.position, puppet->target.heading, mode, glide ? step.error : 0.0f, played);
					}
				}
				// The teleport path (Actor::SetPosition(pos, true), +C60B50: the controller warped, its velocity zeroed), so only
				// when our update moves it: not after the engine's movement step carried it (engineStep).
				if (!engineStep) {
					a_this->SetPosition(puppet->target.position, true);
					a_this->SetHeading(puppet->target.heading);
				}
				{
					std::scoped_lock l{ lock };
					if (const auto entry = Find(a_this)) {
						entry->engineLast = engineStep;
						entry->bodyLast = engineStep ? a_this->data.location : puppet->target.position;
						if (engineStep) {
							entry->putLast = false;  // put nowhere: the engine has it
						} else {
							entry->put = Put{ now, puppet->target.position, placeAt, FrameClock::Now(), FrameClock::Previous() };
							entry->putLast = true;
						}
						if (engineMoved) {
							auto& moves = entry->engineMoves;
							++moves.frames;
							if (*engineMoved > ENGINE_MOVED) {
								++moves.moved;
								moves.worst = (std::max)(moves.worst, *engineMoved);
							}
						}
						if (glide) {
							entry->drive = puppet->drive;
							entry->legs = puppet->legs;
							entry->driveCell = puppet->driveCell;
							entry->placements += step.placed;
							entry->driveError = step.error;
						} else if (entry->drive.started) {
							Restart(*entry);  // placed (or switching frames): glided on afresh from where it is
						}
					}
				}
				// Its friend's move mode, wholesale; with puppetdrive move on, all but the swim bit, which the engine's own swim start
				// and stop sets as it performs the action and gives its controller the swim state (Swim, EngineDrive.h). Copied
				// with the rest, the bit was set first and the engine's call found nothing to change: the graph never swam. With
				// it off, a swim the engine started while it was on is stopped first.
				if (engineDriven.load(std::memory_order_relaxed)) {
					Swim(a_this, *puppet, true, graphReady && !puppet->down);
				} else {
					if (puppet->engineSwim) {
						Swim(a_this, *puppet, false, graphReady && !puppet->down);
					}
					static_cast<RE::ActorState&>(*a_this).moveMode = puppet->target.moveMode;
				}
				if (!puppet->down && graphReady) {
					MatchWeaponDrawn(a_this, *puppet);
				}
				// The engine feeds its locomotion graph from the actor's desired movement, which for an
				// actor with no AI is a stale walk; tell it what the stand-in really does so the run
				// cycle matches the ground covered. Gliding, the way and speed it is drawn going.
				// The graph's Speed and Direction are written over on every animation update by the engine's channels, from this
				// process's desired speed and movement direction (GraphChannels.h): the legs' Direction goes there too, or a
				// stand-in going backwards or sideways played a forward run (the rig, 2026-11-29). Kept for the movement
				// feedback to be undone (ApplyMovementDeltaHook).
				std::optional<Channels> fed;
				if (const auto process = a_this->currentProcess) {
					// Placed, the way its friend goes: their heading turned by the legs' Direction they sent against it (a strafe, a
					// backpedal), not their heading, which is where they face (BodyFacing.h) and goes the same way only running forward.
					const float  way = puppet->target.heading + GraphChannels::AngleOf(puppet->target.direction);
					RE::NiPoint3 velocity{ std::sin(way) * speed, std::cos(way) * speed, 0.0f };
					float        desired = speed;
					if (glide && speed > 0.0f) {
						velocity = { drawn.x, drawn.y, 0.0f };
						desired = drawn.LengthXY();
					}
					if (const auto middle = process->middleHigh) {
						middle->desiredSpeed = desired;
						if (!puppet->down) {
							fed = Channels{ desired, GraphChannels::AngleOf(puppet->target.direction) };
						}
					}
					if (const auto high = process->high) {
						high->pathingDesiredMovementSpeed = velocity;
						high->pathingCurrentMovementSpeed = velocity;
					}
					// The legs' Direction (Feed).
					if (fed) {
						Feed(a_this, *fed);
					}
				}
				feeding = fed;
				{
					std::scoped_lock l{ lock };
					if (const auto entry = Find(a_this)) {
						entry->fed = fed;
					}
				}
			}
			// The no-AI update only places the actor's 3D (Actor::UpdateActor3DPosition): it writes neither
			// the desired speed above nor the graph's variables, which DriveAnimation sets below.
			a_this->UpdateNoAI(a_delta);
			if (!graphReady) {
				return;
			}
			SetUpRebuiltGraph(a_this, *puppet);
			// Then the rest of Actor::Update's tail: a weapon equipped drawn is shown and its drawn action played once its
			// subgraph has loaded (FinishSubgraphSwitches).
			FinishSubgraphSwitches(a_this, *puppet);
			if (puppet->hasTarget && !puppet->down) {
				DriveAnimation(a_this, *puppet);
				// How the legs reach its graph beyond its process (GraphChannels::Legs): kept in its channels, or (a4c3feb28) its
				// graph's freeze variables off.
				if (feeding) {
					const auto legs = legsMode.load(std::memory_order_relaxed);
					if (GraphChannels::Thaws(legs)) {
						Thaw(a_this);
					}
					if (GraphChannels::KeepsChannels(legs)) {
						KeepChannels(a_this, *feeding);
					}
				}
				Aim(a_this, *puppet);
				// It has just asked a standing graph to move; a refusal means an idle holds it.
				if (!puppet->moving && puppet->target.speed > MoveSync::START) {
					ReleaseIdle(a_this);
				}
			}
		}

		// The engine's per-actor job (on its job threads, not the main thread) steps every actor's animation through this
		// slot with the world's frame time: BSTimer's delta, which has the game's time multiplier in it. A stand-in is placed
		// on real time, so while our game alone runs slowed its legs cycled slowly under a body that moved at full speed, and
		// it glided. And a friend whose game alone runs slowed (their Jet) sends the speeds of their slowed game for ground
		// covered on real time: their stand-in's legs, and those of the NPCs their game runs, cycled too fast for it. A live
		// puppet's step is scaled to the time its owner's game runs it by (StandInTime.h): the rate its target was given
		// (Motion::rate) while any friend's differs, the rate friends' games run at else; every other actor, a dead mirrored NPC
		// (it ragdolls) and a puppet the AI drives for a while (AllowAI: getting into power armor) get the engine's step.
		// Puppets::UpdateHook's UpdateNoAI never stepped the graph: slot 0xD0 is Actor::UpdateActor3DPosition, the float unused.
		void UpdateAnimationHook(RE::Actor* a_this, float a_delta)
		{
			const HavokGuard::Animating whose{ a_this };
			if (puppetCount.load(std::memory_order_relaxed) == 0) {
				originalUpdateAnimation(a_this, a_delta);
				return;
			}
			// Our game at the rate its friends' games run at, and no friend's at a rate of its own (no puppet's step changes
			// then): no lookup. That rate is the group's VATS slow motion while it is in effect, when every game is slowed
			// alike and the stand-in's legs are to stay on the slowed time, and 1 else (RealTime::FriendsRate, StandInTime.h).
			const auto  timer = FrameClock::Read();
			const float friendsRate = RealTime::FriendsRate();
			const bool  differ = RealTime::FriendsDiffer();
			if (!timer.read || (!differ && StandInTime::Scale(timer.delta, timer.realDelta, friendsRate) == 1.0f)) {
				if (scaledInSpell.load(std::memory_order_relaxed)) {
					scaledInSpell.store(false, std::memory_order_relaxed);
					scaleSpell.fetch_add(1, std::memory_order_relaxed);
				}
				originalUpdateAnimation(a_this, a_delta);
				return;
			}

			bool          puppet = false;
			bool          live = false;
			std::uint32_t formId = 0;
			float         rate = friendsRate;
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(a_this)) {
					puppet = true;
					live = std::chrono::steady_clock::now() >= entry->aiUntil;
					formId = entry->formId;
					// The rate its owner's game runs it at, while any friend's differs from the rest (else nobody's was looked at).
					if (differ && entry->hasTarget && StandInTime::Usable(entry->target.rate)) {
						rate = entry->target.rate;
					}
				}
			}
			if (!puppet) {
				originalUpdateAnimation(a_this, a_delta);
				return;
			}
			const float scale = live && !a_this->IsDead(false) ? StandInTime::Scale(timer.delta, timer.realDelta, rate) : 1.0f;

			// What was done with its step, for the log and the dev commands. A scale is logged once in a spell, and again
			// when it has changed by a twentieth.
			bool          say = false;
			std::uint32_t ownSteps = 0;
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(a_this)) {
					entry->stepScale = scale;
					const auto spell = scaleSpell.load(std::memory_order_relaxed);
					if (entry->loggedSpell != spell || scale == 1.0f) {
						entry->loggedSpell = spell;
						entry->loggedScale = 1.0f;
					}
					if (scale != 1.0f) {
						ownSteps = ++entry->scaledSteps;
						if (std::abs(scale - entry->loggedScale) > 0.05f * entry->loggedScale) {
							entry->loggedScale = scale;
							say = true;
						}
					}
				}
			}
			if (scale == 1.0f) {
				originalUpdateAnimation(a_this, a_delta);
				return;
			}

			const float step = StandInTime::Step(a_delta, timer.delta, timer.realDelta, rate);
			const auto  steps = scaledSteps.fetch_add(1, std::memory_order_relaxed) + 1;
			lastScale.store(scale, std::memory_order_relaxed);
			lastStep.store(step, std::memory_order_relaxed);
			scaledInSpell.store(true, std::memory_order_relaxed);
			if (say) {
				const auto changes = scaleChanges.fetch_add(1, std::memory_order_relaxed) + 1;
				if (MoveSync::Loggable(changes)) {
					REX::INFO("Puppets: our game runs at x{:.2f}, its owner's runs it at x{:.2f}: {:08X}'s animation is stepped x{:.2f} ({:.4f} s for the engine's {:.4f}; {} of its steps scaled, {} of all, change {})",
						timer.delta / timer.realDelta, rate, formId, scale, step, a_delta, ownSteps, steps, changes);
				}
			}
			originalUpdateAnimation(a_this, step);
		}

		// The animation's step, then what is laid on top of what it wrote: a downed friend's crawl (CrawlPose.h) and an arm held at
		// a place (ArmPose.h). Nothing while there is neither.
		void AnimationHook(RE::Actor* a_this, float a_delta)
		{
			UpdateAnimationHook(a_this, a_delta);
			CrawlPose::AfterAnimation(a_this, a_delta);
			ArmPose::AfterAnimation(a_this);
		}

		// The engine's combat update, on its job threads, for an actor in a fight. A puppet is driven by us and its fight is its
		// owner's game's (PuppetCombat.h): the behaviour tree that would aim its gun, sight a foe and throw a grenade by performing
		// actions on its animation graph, off the main thread, is not run. Most of the call's time is the lookup: any other actor
		// goes straight to the engine's.
		void UpdateCombatHook(RE::Actor* a_this)
		{
			if (puppetCount.load(std::memory_order_relaxed) != 0) {
				bool puppet = false;
				bool aiAllowed = false;
				{
					std::scoped_lock l{ lock };
					if (const auto it = puppets.find(a_this); it != puppets.end() && it->second.formId == a_this->GetFormID()) {
						puppet = true;
						aiAllowed = std::chrono::steady_clock::now() < it->second.aiUntil;
					}
				}
				if (!PuppetCombat::Runs(puppet, aiAllowed)) {
					if (const auto n = combatKeptOut.fetch_add(1, std::memory_order_relaxed) + 1; n == 1 || n % 500 == 0) {
						REX::INFO("Puppets: the engine's combat update of puppet {:08X} was not run ({} so far): a puppet's fight is its owner's game's", a_this->GetFormID(), n);
					}
					return;
				}
			}
			originalUpdateCombat(a_this);
		}

		// The engine's movement controller walks an actor through this slot (StandInMove.h): for a puppet our update places, it
		// walked the body forward along its heading at the desired speed we give its legs, between our update and the frame's
		// drawing. Held (puppetdrive engine hold), such a puppet keeps only the vertical part, and all held (engine all) not that
		// either (in the air it is the fall that drops the body under its arc); held in the air (engine air), not that while its
		// friend is off the ground (StandInMove::Air), the footing on our ground kept else; every other actor, a puppet
		// furniture holds, one its own AI drives for a while and a dead mirror get the engine's delta. The delta of every
		// puppet is tallied for the probe either way.
		//
		// One a vertibird carries by the controller on its 3D alone (Carry) is not moved at all. Its reference was put on the seat with
		// the last 3D update, and Actor_Move (+C76FE0, ID 2229934) would end by putting it where its character controller is
		// (the sink +CAC7D0 by +E1C7F0, ID 2236495). For an actor in a sit state Actor_Move does the opposite and puts the character
		// controller where the reference is, so that is done here (+1894CC0, ID 2278186, as Update3DPosition +C616D0 does it).
		void ApplyMovementDeltaHook(RE::Actor* a_this, float a_timeDelta, const RE::NiPoint3A& a_delta, const RE::NiPoint3& a_angleDelta)
		{
			if (puppetCount.load(std::memory_order_relaxed) == 0) {
				originalApplyMovement(a_this, a_timeDelta, a_delta, a_angleDelta);
				return;
			}
			// puppetdrive move on: the engine's movement step called it for a puppet it moves with our step (MoveStepHook).
			if (engineDriven.load(std::memory_order_relaxed) && TakeEngineAsk(a_this, a_timeDelta)) {
				return;
			}
			const StandInMove::Delta asked{ a_delta.x, a_delta.y, a_delta.z };
			const auto               mode = engineMove.load(std::memory_order_relaxed);
			bool                     hold = false;
			bool                     puppet = false;
			StandInMove::Delta       kept = asked;
			std::optional<Channels>  fed;
			bool                     mirror = false;
			bool                     carried = false;
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(a_this)) {
					puppet = true;
					carried = entry->held && entry->carried;
					mirror = entry->kind == Kind::kNpc;
					const auto now = std::chrono::steady_clock::now();
					const bool aiAllowed = now < entry->aiUntil;
					hold = StandInMove::Holds(mode, entry->putLast, aiAllowed);
					kept = StandInMove::Kept(asked, hold ? mode : StandInMove::Mode::kLet, entry->air.Airborne(now));
					entry->engineTally.Add(asked, kept);
					if (StandInMove::FeedsBack(entry->fed.has_value(), aiAllowed, entry->held, false)) {
						fed = entry->fed;
					}
				}
			}
			if (carried) {
				static REL::Relocation<void (*)(RE::bhkCharacterController*, const RE::NiPoint3A*)> bring{ REL::ID(2278186) };
				const auto process = a_this->currentProcess;
				const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
				if (controller) {
					bring(controller, &a_this->data.location);
				}
				return;
			}
			// A mirrored NPC that died since its update: it ragdolls on the engine's own (UpdateHook's dead branch).
			if (fed && mirror && !StandInMove::FeedsBack(true, false, false, a_this->IsDead(false))) {
				fed.reset();
			}
			// The call ends by writing the process's speed and movement direction from how the body moved under its clip (its
			// "motion feedback"): the channels would give the graph that on its next update, a forward clip's forward, so a
			// puppet whose legs we drive gets ours back (GraphChannels.h).
			if (!hold) {
				if (puppet) {
					engineLetCalls.fetch_add(1, std::memory_order_relaxed);
				}
				originalApplyMovement(a_this, a_timeDelta, a_delta, a_angleDelta);
				if (fed) {
					Feed(a_this, *fed);
				}
				return;
			}
			engineHeldCalls.fetch_add(1, std::memory_order_relaxed);
			// Across the ground none; up or down the engine's (hold, air on the ground) or none (all, air in the air: its
			// height is the friend's, StandInMove.h).
			RE::NiPoint3A applied = a_delta;
			applied.x = kept.x;
			applied.y = kept.y;
			applied.z = kept.z;
			originalApplyMovement(a_this, a_timeDelta, applied, a_angleDelta);
			if (fed) {
				Feed(a_this, *fed);
			}
		}

		// The actor's post-channel functor, on the animation update's thread, right after the engine's channels wrote its graph's
		// Speed and Direction and before the actions they queued are performed (GraphChannels.h). For a puppet whose legs our
		// update fed: what the channels gave the graph and whether the movement controller held them, for the probe; puppetlegs
		// action and all queue the move actions the Direction poll would (the graph has no iSyncForwardState for it to); post,
		// all and events write the graph's Speed and Direction after it all. Any other actor goes straight to the engine's.
		std::uintptr_t PostChannelsHook(RE::IPostAnimationChannelUpdateFunctor* a_this)
		{
			if (puppetCount.load(std::memory_order_relaxed) == 0) {
				return originalPostChannels(a_this);
			}
			const auto actor = static_cast<RE::Actor*>(a_this);
			std::optional<Channels> fed;
			bool                    found = false;
			bool                    backward = false;
			float                   before = 0.0f;
			bool                    sneakAway = false;
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(actor)) {
					found = true;
					fed = entry->fed;
					sneakAway = entry->sneakWeaponAway;
					backward = entry->actionBackward;
					before = entry->actionDirection;
				}
			}
			if (!found || !fed) {
				return originalPostChannels(a_this);
			}
			const auto  legs = legsMode.load(std::memory_order_relaxed);
			const bool  probe = probeOn.load(std::memory_order_relaxed);
			const float direction = GraphChannels::DirectionOf(fed->angle);
			const auto  process = actor->currentProcess;
			std::int8_t held = -1;
			float       channelDirection = -1.0f;
			float       channelSpeed = -1.0f;
			if (probe) {
				if (const auto high = process ? process->high : nullptr) {
					held = high->freezeGraphLocomotionChannels ? 1 : 0;
				}
				WithLegChannels(actor, [&](LegChannels& a_found) {
					if (a_found.direction) {
						channelDirection = a_found.direction->value;
					}
					if (a_found.speed) {
						channelSpeed = a_found.speed->value;
					}
				});
			}
			std::uint32_t queued = 0;
			if (GraphChannels::QueuesActions(legs) && process) {
				const auto actions = GraphChannels::MoveActionsFor(backward, fed->speed > GraphChannels::ACTION_FAST, before, direction);
				for (const auto action : { actions.forwardBack, actions.side }) {
					if (action >= 0) {
						QueueAction(process, action);
						++queued;
					}
				}
				backward = actions.backward;
				before = direction;
			}
			const auto result = originalPostChannels(a_this);
			if (GraphChannels::WritesAfterChannels(legs)) {
				static const RE::BSFixedString& speedVar = *new RE::BSFixedString{ "Speed" };
				static const RE::BSFixedString& directionVar = *new RE::BSFixedString{ "Direction" };
				const auto graph = static_cast<RE::IAnimationGraphManagerHolder*>(actor);
				graph->SetGraphVariableFloat(directionVar, direction);
				// The speed it is fed, but crouched with its weapon away the Speed its owner's own graph plays at that pace: fed the
				// speed, that blend all but stopped its legs (Gait::GraphSpeed).
				graph->SetGraphVariableFloat(speedVar, Gait::GraphSpeed(fed->speed, sneakAway));
			}
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(actor)) {
					++entry->polls;
					entry->heldAtPoll = held;
					entry->channelDirection = channelDirection;
					entry->channelSpeed = channelSpeed;
					entry->actionsQueued += queued;
					entry->actionBackward = backward;
					entry->actionDirection = before;
				}
			}
			return result;
		}

		void InstallPostChannelsHook(RE::Actor* a_actor)
		{
			const auto functor = static_cast<RE::IPostAnimationChannelUpdateFunctor*>(a_actor);
			const auto vtable = *reinterpret_cast<std::uintptr_t*>(functor);
			if (hookedPostChannelsVtable == vtable) {
				return;
			}
			if (hookedPostChannelsVtable != 0) {
				REX::WARN("Puppets: actor {:08X} uses an unhooked post-channel vtable", a_actor->GetFormID());
				return;
			}
			const auto slot = vtable + sizeof(void*) * POST_CHANNELS_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "Puppets: the post-channel update");
			originalPostChannels = *reinterpret_cast<PostChannelsFn*>(slot);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&PostChannelsHook));
			hookedPostChannelsVtable = vtable;
			const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
			REX::INFO("Puppets: hooked the actor's post-channel functor (vtable {:X}, +{:X})", vtable, reinterpret_cast<std::uintptr_t>(originalPostChannels) - base);
		}

		// The Character's MagicTarget::AddTarget (MagicTarget slot 1; Actor's, which Character keeps, is +CE1F20 in 1.11.240),
		// which every magic effect landing on an NPC goes through, a spell's, an enchantment's, a poison's or a perk's alike: one
		// of StandInSpells' class (pacify, calm, fear, frenzy, command) on a friend's stand-in is refused there with false, the
		// way Actor::AddTarget itself refuses one, so no script of it runs (GitHub #713). Its data, as Actor::AddTarget reads it:
		// the caster at +0, the spell at +8, the effect item at +0x10, the source (a weapon, a chem) at +0x18.
		constexpr std::size_t ADD_TARGET_INDEX = 1;
		struct AddTargetData
		{
			RE::Actor*          caster;
			RE::MagicItem*      spell;
			RE::EffectItem*     effect;
			RE::TESBoundObject* source;
		};
		using AddTargetFn = bool (*)(RE::MagicTarget*, AddTargetData*);
		std::uintptr_t             hookedMagicVtable = 0;
		AddTargetFn                originalAddTarget = nullptr;
		std::atomic<std::uint32_t> effectsRefused{ 0 };
		std::atomic<std::uint32_t> replayedEffectsRefused{ 0 };  // effects a stand-in or a mirrored NPC put on somebody else, refused (StandInEffects)
		std::atomic<std::uint32_t> replayedEffectsLanded{ 0 };   // ... and those that landed (a freeze, a stagger)

		bool NamesHealth(const RE::EffectSetting* a_setting)
		{
			const auto values = RE::ActorValue::GetSingleton();
			const auto is = [&](const RE::ActorValueInfo* a_value) { return a_value && (a_value == values->health || a_value == values->rads); };
			return values && (is(a_setting->data.primaryAV) || is(a_setting->data.secondaryAV));
		}

		StandInEffects::Caster CasterOf(const RE::Actor* a_caster)
		{
			if (IsPuppet(a_caster)) {
				return StandInEffects::Caster::kStandIn;
			}
			return IsRegistered(a_caster) ? StandInEffects::Caster::kMirrored : StandInEffects::Caster::kAnyone;
		}

		// An effect a stand-in or a mirrored NPC put on somebody else (StandInEffects::Refused).
		bool RefuseReplayed(RE::Actor* a_target, const AddTargetData& a_data, const RE::EffectSetting* a_setting)
		{
			const auto by = a_data.caster;
			if (!by || by == a_target || by->IsPlayerRef()) {
				return false;
			}
			const auto caster = CasterOf(by);
			if (caster == StandInEffects::Caster::kAnyone) {
				return false;
			}
			using Flag = RE::EffectSetting::EffectSettingData::Flag;
			const StandInEffects::Effect effect{
				.health = NamesHealth(a_setting),
				.hostile = a_setting->data.flags.any(Flag::kHostile),
				.detrimental = a_setting->data.flags.any(Flag::kDetrimental),
			};
			const auto target = a_target->IsPlayerRef() ? StandInEffects::Target::kOurPlayer :
			                    IsPuppet(a_target)      ? StandInEffects::Target::kStandIn :
			                                              StandInEffects::Target::kNpc;
			const bool refused = StandInEffects::Refused(caster, target, effect, WorldSync::FriendlyFire());
			const auto count = (refused ? replayedEffectsRefused : replayedEffectsLanded).fetch_add(1, std::memory_order_relaxed) + 1;
			if (MoveSync::Loggable(count)) {
				REX::INFO("Puppets: {} {:08X}'s effect {:08X} '{}' of {:08X} on {:08X}{} {} ({} so far)", caster == StandInEffects::Caster::kStandIn ? "stand-in" : "mirrored NPC", by->GetFormID(),
					a_setting->GetFormID(), RE::TESFullName::GetFullName(*a_setting), a_data.spell ? a_data.spell->GetFormID() : 0, a_target->GetFormID(),
					target == StandInEffects::Target::kOurPlayer ? " (our player)" : "", refused ? "refused" : "landed", count);
			}
			return refused;
		}

		// Any thread: magic lands on the one that applies it.
		bool AddTargetHook(RE::MagicTarget* a_this, AddTargetData* a_data)
		{
			const auto item = a_data ? a_data->effect : nullptr;
			const auto setting = item ? item->effectSetting : nullptr;
			if (setting) {
				const StandInSpells::Effect effect{
					.archetype = std::to_underlying(setting->data.archetype.get()),
					.formId = setting->GetFormID(),
					.holdupKeyword = setting->HasKeywordID(StandInSpells::HOLDUP_KEYWORD),
				};
				// The class first: the lock IsPuppet takes is asked only for the few effects of it.
				if (StandInSpells::OfTheClass(effect)) {
					const auto actor = static_cast<RE::Actor*>(a_this);
					if (StandInSpells::Refuse(effect, IsPuppet(actor))) {
						const auto count = effectsRefused.fetch_add(1, std::memory_order_relaxed) + 1;
						if (MoveSync::Loggable(count)) {
							const auto spell = a_data->spell;
							const auto caster = a_data->caster;
							REX::INFO("Puppets: stand-in {:08X} refused the {} effect {:08X} '{}' of {:08X} from {:08X} ({} so far)", actor->GetFormID(),
								StandInSpells::Name(StandInSpells::Classify(effect)), effect.formId, RE::TESFullName::GetFullName(*setting),
								spell ? spell->GetFormID() : 0, caster ? caster->GetFormID() : 0, count);
						}
						return false;
					}
				}
				if (RefuseReplayed(static_cast<RE::Actor*>(a_this), *a_data, setting)) {
					return false;
				}
			}
			return originalAddTarget(a_this, a_data);
		}

		// Our player's magic target: a vtable of its own, the same function in it on 1.11.240, but each slot's original is kept by
		// itself, as another plugin may have hooked one of them.
		std::uintptr_t hookedPlayerMagicVtable = 0;
		AddTargetFn    originalPlayerAddTarget = nullptr;

		bool PlayerAddTargetHook(RE::MagicTarget* a_this, AddTargetData* a_data)
		{
			const auto item = a_data ? a_data->effect : nullptr;
			const auto setting = item ? item->effectSetting : nullptr;
			if (setting && RefuseReplayed(static_cast<RE::Actor*>(a_this), *a_data, setting)) {
				return false;
			}
			return originalPlayerAddTarget(a_this, a_data);
		}

		void InstallPlayerMagicHook()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || hookedPlayerMagicVtable != 0) {
				return;
			}
			const auto vtable = *reinterpret_cast<std::uintptr_t*>(static_cast<RE::MagicTarget*>(player));
			if (vtable == hookedMagicVtable) {
				return;  // the NPCs' own: hooked already
			}
			const auto slot = vtable + sizeof(void*) * ADD_TARGET_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "Puppets: our player's magic target's AddTarget");
			originalPlayerAddTarget = *reinterpret_cast<AddTargetFn*>(slot);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&PlayerAddTargetHook));
			hookedPlayerMagicVtable = vtable;
			const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
			REX::INFO("Puppets: hooked our player's magic target (vtable {:X}, AddTarget +{:X}): a friend's stand-in puts nothing on them with friendly fire off", vtable,
				reinterpret_cast<std::uintptr_t>(originalPlayerAddTarget) - base);
		}

		// The engine's last word on an actor's place each frame (+E1BE80, ID 2236494, for each actor in a list of its own, on a
		// worker thread, after the actor's update and so after ours): where the character controller is, blended or not, goes into
		// the reference by the call at +E1C3F4 (Actor's place setter, +513DB0). An NPC's controller is a rigid body (+C5F600, ID
		// 2229704), pushed about by what it stands in whether or not the actor's own collision is off: a driver's stand-in on a
		// motorcycle, inside the bike's solid body and with nothing under its feet, was put 2 to 10 units lower after each of our
		// updates (traced 2026-12-30: this call was the last write of all 320 frames). Only the call is left out for one of those:
		// what follows it there turns the controller, not the actor.
		constexpr REL::ID     CONTROLLER_PLACE{ 2236494 };
		constexpr std::size_t CONTROLLER_PLACE_CALL = 0x574;
		constexpr REL::ID     SET_LOCATION{ 2201138 };
		using SetLocationFn = void (*)(RE::TESObjectREFR*, const float*);
		SetLocationFn originalSetLocation = nullptr;

		void ControllerPlaceHook(RE::TESObjectREFR* a_this, const float* a_place)
		{
			if (puppetCount.load(std::memory_order_relaxed) != 0) {
				// The function is the actors' own: its caller hands it nothing else.
				const auto       actor = static_cast<RE::Actor*>(a_this);
				std::scoped_lock l{ lock };
				const auto       entry = Find(actor);
				if (entry && entry->put && StandInMove::KeepsPlace(entry->target.ownHeight, entry->putLast, std::chrono::steady_clock::now() < entry->aiUntil, entry->held)) {
					++entry->pushes.kept;
					entry->pushes.up = a_place[2] - entry->put->position.z;
					return;
				}
			}
			originalSetLocation(a_this, a_place);
		}

		void InstallMagicHook(RE::Actor* a_actor)
		{
			const auto target = static_cast<RE::MagicTarget*>(a_actor);
			const auto vtable = *reinterpret_cast<std::uintptr_t*>(target);
			if (hookedMagicVtable == vtable) {
				return;
			}
			if (hookedMagicVtable != 0) {
				REX::WARN("Puppets: actor {:08X} uses an unhooked magic target vtable", a_actor->GetFormID());
				return;
			}
			const auto slot = vtable + sizeof(void*) * ADD_TARGET_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "Puppets: a magic target's AddTarget");
			originalAddTarget = *reinterpret_cast<AddTargetFn*>(slot);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&AddTargetHook));
			hookedMagicVtable = vtable;
			const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
			REX::INFO("Puppets: hooked the actor's magic target (vtable {:X}, AddTarget +{:X}): stand-ins refuse pacify, calm, fear, frenzy and command effects, and what they put on others takes no health", vtable,
				reinterpret_cast<std::uintptr_t>(originalAddTarget) - base);
		}

		void InstallHook(RE::Actor* a_actor)
		{
			InstallPostChannelsHook(a_actor);
			InstallMagicHook(a_actor);
			InstallPlayerMagicHook();
			const auto vtable = *reinterpret_cast<std::uintptr_t*>(a_actor);
			if (hookedVtable == vtable) {
				return;
			}
			if (hookedVtable != 0) {
				// A different actor class (e.g. a creature) would need its own hook.
				REX::WARN("Puppets: actor {:08X} uses an unhooked vtable", a_actor->GetFormID());
				return;
			}

			const auto slot = vtable + sizeof(void*) * UPDATE_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "Puppets: an actor's update");
			originalUpdate = *reinterpret_cast<UpdateFn*>(slot);
			const auto hook = reinterpret_cast<std::uintptr_t>(&UpdateHook);
			// The animation update's slot is read before either is written, so neither original is ever our own hook.
			const auto animationSlot = vtable + sizeof(void*) * UPDATE_ANIMATION_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(animationSlot), 0), "Puppets: an actor's animation update");
			originalUpdateAnimation = *reinterpret_cast<UpdateFn*>(animationSlot);
			const auto combatSlot = vtable + sizeof(void*) * UPDATE_COMBAT_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(combatSlot), 0), "Puppets: an actor's combat update");
			originalUpdateCombat = *reinterpret_cast<UpdateCombatFn*>(combatSlot);
			const auto movementSlot = vtable + sizeof(void*) * APPLY_MOVEMENT_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(movementSlot), 0), "Puppets: an actor's ApplyMovementDelta");
			originalApplyMovement = *reinterpret_cast<ApplyMovementFn*>(movementSlot);
			REL::WriteSafeData(slot, hook);
			REL::WriteSafeData(animationSlot, reinterpret_cast<std::uintptr_t>(&AnimationHook));
			REL::WriteSafeData(combatSlot, reinterpret_cast<std::uintptr_t>(&UpdateCombatHook));
			REL::WriteSafeData(movementSlot, reinterpret_cast<std::uintptr_t>(&ApplyMovementDeltaHook));
			hookedVtable = vtable;
			const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));  // the game's image, to log the RVA
			REX::INFO("Puppets: hooked actor update (vtable {:X}), its animation update (+{:X}), its combat update (+{:X}) and its movement (+{:X})", vtable,
				reinterpret_cast<std::uintptr_t>(originalUpdateAnimation) - base, reinterpret_cast<std::uintptr_t>(originalUpdateCombat) - base,
				reinterpret_cast<std::uintptr_t>(originalApplyMovement) - base);
		}

		// Activation (pressing E) is handled by the base form. Puppets must not start the
		// base NPC's dialogue or show an activation prompt.
		constexpr std::size_t ACTIVATE_INDEX = 0x40;       // TESForm::Activate
		constexpr std::size_t ACTIVATE_TEXT_INDEX = 0x60;  // TESBoundObject::GetActivateText

		using ActivateFn = bool (*)(RE::TESForm*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t);
		using ActivateTextFn = bool (*)(RE::TESBoundObject*, RE::TESObjectREFR*, RE::BSString&);
		std::uintptr_t hookedBaseVtable = 0;
		ActivateFn     originalActivate = nullptr;
		ActivateTextFn originalActivateText = nullptr;

		bool IsPuppetRef(RE::TESObjectREFR* a_ref)
		{
			const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
			return actor && IsPuppet(actor);
		}

		// A living copy of a friend's NPC (a mirrored one: its AI off here, its owner's game runs it) that is hostile to our
		// player. The game's prompt over an NPC (TESNPC::GetActivateText, +656D60, ID 2207443) reads no hostility: past the
		// dead body's Search, a command's Attack and a sneak's Pickpocket or Steal, it offers Talk to any NPC that may talk
		// (+C72960, ID 2229888: ExtraCanTalkToPlayer, else a flag of its base). Only stand-ins had the hook's name alone
		// (IsPuppet is theirs), so our copy of a raider the other game runs read "Talk" while it fought there (seen in
		// play). Hostility as the engine works it out (Actor::GetHostileToActor, +C7BBA0, ID 2229968: its aggression and
		// its factions' reactions to our player). Dead, it is left to the game (Search). One let go to its own AI here is
		// no puppet then, and the game's own.
		bool IsHostileCopyRef(RE::TESObjectREFR* a_ref)
		{
			const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return false;
			}
			{
				std::scoped_lock l{ lock };
				const auto entry = Find(actor);
				if (!entry || entry->kind != Kind::kNpc) {
					return false;
				}
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && !actor->IsDead(false) && actor->GetHostileToActor(player);
		}

		// Our E on a friend's stand-in goes on to the door the look meant behind it (PressPast.h). On by default; the dev
		// channel's `presspast off` switches it off for a test of the old way.
		std::atomic<bool>          pressPast{ true };
		std::atomic<std::uint32_t> pressesOnStandIns{ 0 };  // our player's E on a friend's stand-in
		std::uint32_t              pressedPast = 0;          // ...that went on to a door behind it (main thread)
		std::uint32_t              noDoorBehind = 0;         // ...with no door meant behind it (main thread)

		// The main thread, the frame after our E on stand-in a_standIn: the door along our look within reach, activated by our
		// player as their E would (ActivateRef: the door's scripts, its lock and its teleport are the engine's own).
		void PressPastStandIn(std::uint32_t a_standIn)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto tes = RE::TES::GetSingleton();
			if (!player || !tes || player->IsDead(false) || !player->GetParentCell()) {
				return;
			}
			if (Rides::PressOn(SaveGuard::LookUp<RE::Actor>(a_standIn))) {
				return;  // they sit in a vertibird, or our player does: the press was for the bird
			}
			RE::NiPoint3 eye{}, looking{};
			player->GetEyeVector(eye, looking, false);
			if (eye.x == 0.0f && eye.y == 0.0f && eye.z == 0.0f) {
				eye = { player->data.location.x, player->data.location.y, player->data.location.z + 120.0f };
			}
			const auto                    look = Party::LookNow(player);  // the crosshair's ray: from the camera (behind the eye in third person)
			std::vector<PressPast::Door>  doors;
			std::vector<RE::TESObjectREFR*> refs;
			tes->ForEachReferenceInRange(eye, PressPast::SEARCH_RADIUS, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				const auto root = base && base->Is(RE::ENUM_FORM_ID::kDOOR) && !a_ref->IsDisabled() && !a_ref->IsDeleted() ? a_ref->Get3D() : nullptr;
				if (root && doors.size() < 256) {
					const auto& c = root->worldBound.center;
					doors.push_back({ { c.x, c.y, c.z }, root->worldBound.fRadius });
					refs.push_back(a_ref);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			const auto pick = PressPast::DoorAlong(look, { eye.x, eye.y, eye.z }, doors);
			if (!pick) {
				const bool trade = Trades::OpenWith(a_standIn);  // no door meant: the press was for the friend (giving them an item)
				if (++noDoorBehind <= 5) {
					REX::INFO("Puppets: our E on friend's stand-in {:08X}: no door along our look behind it ({} doors near); {}", a_standIn, doors.size(),
						trade ? "the window to give them something opens" : "nothing done");
				}
				return;
			}
			const auto door = refs[*pick];
			const bool done = door->ActivateRef(player, nullptr, 1, false, false, false);
			++pressedPast;
			if (pressedPast <= 20 || pressedPast % 50 == 0) {
				REX::INFO("Puppets: our E on friend's stand-in {:08X} went on to door {:08X} behind it (activated={}; {} so far)", a_standIn, door->GetFormID(), done,
					pressedPast);
			}
		}

		bool ActivateHook(RE::TESForm* a_this, RE::TESObjectREFR* a_itemActivated, RE::TESObjectREFR* a_actionRef, RE::TESBoundObject* a_objectToGet, std::int32_t a_count)
		{
			if (IsPuppetRef(a_itemActivated)) {
				// Our player's E at a friend was meant for a door behind them, or for them (Trades): taken on the next frame
				// (never here, inside ActivateRef with its lock held).
				if (a_actionRef && a_actionRef->IsPlayerRef()) {
					++pressesOnStandIns;
					if (pressPast.load()) {
						const auto id = a_itemActivated->GetFormID();
						MainThread::Post([id] { PressPastStandIn(id); });
					}
				}
				return false;
			}
			// A hostile copy of a friend's NPC: no conversation with one that fights us (IsHostileCopyRef).
			if (a_actionRef && a_actionRef->IsPlayerRef() && IsHostileCopyRef(a_itemActivated)) {
				return false;
			}
			return originalActivate(a_this, a_itemActivated, a_actionRef, a_objectToGet, a_count);
		}

		bool ActivateTextHook(RE::TESBoundObject* a_this, RE::TESObjectREFR* a_itemActivated, RE::BSString& a_result)
		{
			// A stand-in: its name, and that E gives them something while it does. A hostile copy of a friend's NPC: its name, and
			// no verb to press E for.
			if (IsPuppetRef(a_itemActivated) || IsHostileCopyRef(a_itemActivated)) {
				const char* name = a_itemActivated->GetDisplayFullName();
				auto        text = std::string{ name ? name : "" };
				if (pressPast.load() && !PassengerSeat::Offers() && Trades::Offers(a_itemActivated->GetFormID())) {
					text += "\n" + Text::Get("trade.prompt");
				}
				a_result.Set(text.c_str(), text.size());
				return true;
			}
			return originalActivateText(a_this, a_itemActivated, a_result);
		}

		void InstallActivationHooks(RE::Actor* a_actor)
		{
			const auto base = a_actor->GetObjectReference();
			if (!base) {
				return;
			}
			const auto vtable = *reinterpret_cast<std::uintptr_t*>(base);
			if (hookedBaseVtable == vtable) {
				return;
			}
			if (hookedBaseVtable != 0) {
				REX::WARN("Puppets: base form of {:08X} uses an unhooked vtable", a_actor->GetFormID());
				return;
			}

			const auto activateSlot = vtable + sizeof(void*) * ACTIVATE_INDEX;
			const auto textSlot = vtable + sizeof(void*) * ACTIVATE_TEXT_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(activateSlot), 0), "Puppets: a base form's Activate");
			originalActivate = *reinterpret_cast<ActivateFn*>(activateSlot);
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(textSlot), 0), "Puppets: a base form's activate text");
			originalActivateText = *reinterpret_cast<ActivateTextFn*>(textSlot);
			REL::WriteSafeData(activateSlot, reinterpret_cast<std::uintptr_t>(&ActivateHook));
			REL::WriteSafeData(textSlot, reinterpret_cast<std::uintptr_t>(&ActivateTextHook));
			hookedBaseVtable = vtable;
			REX::INFO("Puppets: hooked NPC activation (vtable {:X})", vtable);
		}
	}

	std::string SetPressPast(std::string_view a_mode)
	{
		if (a_mode == "on" || a_mode == "off") {
			pressPast = a_mode == "on";
		} else if (!a_mode.empty()) {
			return "error: usage: presspast [on|off]";
		}
		return std::format("presspast={} pressesOnStandIns={} wentToDoor={} noDoorBehind={}", pressPast.load() ? "on" : "off", pressesOnStandIns.load(), pressedPast,
			noDoorBehind);
	}

	std::string SetWeaponTail(std::string_view a_mode)
	{
		if (a_mode == "on" || a_mode == "off" || a_mode == "bare") {
			weaponTail = a_mode != "off";
			redrawOff = a_mode == "bare";
			REX::INFO("Puppets: the tail of Actor::Update (subgraph switches finished) {}{}", a_mode == "off" ? "not run (as before)" : "run for puppets",
				a_mode == "bare" ? ", with no holster-and-redraw after an equip" : "");
		} else if (!a_mode.empty()) {
			return "error: usage: weapontail [on|off|bare]";
		}
		const char* mode = !weaponTail.load() ? "off" : redrawOff.load() ? "bare" : "on";
		return std::format("weapontail={} defaultSwitches={} weaponSwitches={} leftOpen={} waits={} bareSkips={}", mode, defaultTailRuns.load(std::memory_order_relaxed),
			weaponTailRuns.load(std::memory_order_relaxed), tailLeftOpen.load(std::memory_order_relaxed), weaponWaits.load(std::memory_order_relaxed), bareSkips.load(std::memory_order_relaxed));
	}

	void Register(RE::Actor* a_actor, Kind a_kind)
	{
		if (!a_actor) {
			return;
		}
		InstallHook(a_actor);
		// For a copy of a friend's NPC too: one hostile to us shows no Talk (IsHostileCopyRef), even before any stand-in is placed.
		InstallActivationHooks(a_actor);
		const auto originalFlags = a_actor->boolFlags.underlying() & SUPPRESSED_BEHAVIOR;
		SuppressBehavior(a_actor, a_kind);
		if (a_kind == Kind::kPlayer) {
			MakeEssential(a_actor);
		}
		SetAttackDamage(a_actor, 0.0f);
		a_actor->InitiateDoNothingPackage();

		std::scoped_lock l{ lock };
		puppets.insert_or_assign(a_actor, Puppet{
			.kind = a_kind,
			.formId = a_actor->GetFormID(),
			.originalFlags = originalFlags,
			.nextIdleRefresh = std::chrono::steady_clock::now() + IDLE_REFRESH,
		});
		puppetCount = puppets.size();
	}

	void Unregister(const RE::Actor* a_actor, std::uint32_t a_formId)
	{
		CrawlPose::Forget(a_formId);
		// The actor may be freed already (its owner noticed it gone), so it is never read here; the
		// entry goes only if it is still that actor's, not a newer actor's at the same address.
		std::scoped_lock l{ lock };
		if (const auto it = puppets.find(a_actor); it != puppets.end() && it->second.formId == a_formId) {
			puppets.erase(it);
		}
		puppetCount = puppets.size();
	}


	bool IsPuppet(const RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		const auto it = puppets.find(a_actor);
		return it != puppets.end() && it->second.kind == Kind::kPlayer && it->second.formId == a_actor->GetFormID();
	}

	bool IsRegistered(const RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		return Find(a_actor) != nullptr;
	}

	bool IsHeld(const RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		const auto       entry = Find(a_actor);
		return entry && entry->held;
	}

	bool InFurniture(const RE::Actor* a_actor)
	{
		return a_actor && OccupiedFurniture(a_actor) != nullptr;
	}

	std::optional<OwnerAim> AimOf(const RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		const auto it = puppets.find(a_actor);
		if (it == puppets.end() || it->second.formId != a_actor->GetFormID()) {
			return std::nullopt;
		}
		const auto& target = it->second.target;
		if (it->second.kind == Kind::kPlayer) {
			return OwnerAim{ .heading = target.heading, .pitch = target.pitch };
		}
		return OwnerAim{ .heading = target.ownerAim ? AimPoint::AimHeading(target.heading, target.ownerTurn) : target.heading, .pitch = target.ownerAim.value_or(0.0f) };
	}

	namespace
	{
		// The reference's essential override byte as it stands (0 none: no ExtraEssentialProtected, or one with none set).
		std::uint8_t EssentialOverrideOf(RE::Actor* a_actor)
		{
			const auto extra = a_actor->extraList.get();
			const auto data = extra ? extra->GetByType(RE::EXTRA_DATA_TYPE::kEssentialProtected) : nullptr;
			return data ? reinterpret_cast<const std::uint8_t*>(data)[ESSENTIAL_OVERRIDE] : 0;
		}

		// Puts the essential override back as it was (a_before: the byte EssentialOverrideOf read), and has the engine work
		// the flags out again from it (Actor::CalculateEssentialProtected, as WorldSync::KillNamingNoKiller does after its lift).
		void PutEssentialBack(RE::Actor* a_actor, std::uint8_t a_before)
		{
			static REL::Relocation<void (*)(RE::Actor*)> calculate{ REL::ID(2229621) };  // Actor::CalculateEssentialProtected +C5B2B0
			const auto                                   extra = a_actor->extraList.get();
			if (const auto data = extra ? extra->GetByType(RE::EXTRA_DATA_TYPE::kEssentialProtected) : nullptr) {
				reinterpret_cast<std::uint8_t*>(data)[ESSENTIAL_OVERRIDE] = a_before;
			}
			if (a_before != 1) {
				a_actor->boolFlags.reset(RE::Actor::BOOL_FLAGS::kEssential);
			}
			calculate(a_actor);
		}
	}

	std::uint8_t GuardEssential(RE::Actor* a_actor)
	{
		auto before = EssentialOverrideOf(a_actor);
		{
			std::scoped_lock l{ lock };
			if (const auto entry = Find(a_actor); entry && entry->npcOverride) {
				before = std::exchange(*entry->npcOverride, std::uint8_t{ 1 });
			}
		}
		MakeEssential(a_actor);
		return before;
	}

	void UnguardEssential(RE::Actor* a_actor, std::uint8_t a_before)
	{
		{
			std::scoped_lock l{ lock };
			if (const auto entry = Find(a_actor); entry && entry->npcOverride) {
				entry->npcOverride = a_before;  // it lies down for its runner's: essential until it is up, then as it was
				return;
			}
		}
		// Down, or at no health, it would be dead the moment it is essential no more, and in the save made next: on its feet first.
		KeepHealthy(a_actor);
		if (DownRules::IsDownState(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState))) {
			a_actor->boolFlags.reset(RE::Actor::BOOL_FLAGS::kNoBleedoutRecovery);
			a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
		}
		PutEssentialBack(a_actor, a_before);
	}

	bool GuardedEssential(RE::Actor* a_actor)
	{
		return OverriddenEssential(a_actor);
	}

	void ReleaseNpc(RE::Actor* a_actor)
	{
		if (!a_actor || a_actor->IsDeleted()) {
			return;
		}
		std::uint32_t               originalFlags = 0;
		bool                        wasBackward = false;
		std::optional<std::uint8_t> npcOverride;
		{
			std::scoped_lock l{ lock };
			const auto entry = Find(a_actor);
			if (!entry) {
				return;  // not ours (a freed actor's address reused): leave its flags alone
			}
			originalFlags = entry->originalFlags;
			wasBackward = entry->wayBackward;
			npcOverride = std::exchange(entry->npcOverride, std::nullopt);
		}
		// Laid down with its runner's (SetNpcDown) and let go before it got up (NpcSync stands it up first where it can): its
		// essential override is put back, never left in a save.
		if (npcOverride) {
			a_actor->boolFlags.reset(RE::Actor::BOOL_FLAGS::kNoBleedoutRecovery);
			PutEssentialBack(a_actor, *npcOverride);
		}
		// Unregistered first: Tick gives only registered puppets the do-nothing package again.
		Unregister(a_actor, a_actor->GetFormID());
		// Its own AI's moves start their machines the way iSyncDirection says, and nothing of the game's sets it for an NPC:
		// one let go while it backed away (puppetlegs events) would start every walk and run after it backwards.
		{
			static const RE::BSFixedString& syncDirectionVar = *new RE::BSFixedString{ GraphChannels::SYNC_DIRECTION_VARIABLE };
			static const RE::BSFixedString& moveForwardEvent = *new RE::BSFixedString{ GraphChannels::MOVE_FORWARD_EVENT };
			const auto                     graph = static_cast<RE::IAnimationGraphManagerHolder*>(a_actor);
			graph->SetGraphVariableInt(syncDirectionVar, 0);
			if (wasBackward) {
				graph->NotifyAnimationGraphImpl(moveForwardEvent);
			}
		}
		// Clear only what we set; a script may have blocked the NPC on purpose.
		a_actor->boolFlags.reset(static_cast<RE::Actor::BOOL_FLAGS>(SUPPRESSED_BEHAVIOR & ~originalFlags));
		SetAttackDamage(a_actor, 1.0f);
		// Drop the do-nothing package (evp alone keeps it: see DropDoNothingPackage) and pick the NPC's own again. A corpse
		// runs no package (the engine evaluates none for the dead), so one is left as it is.
		if (!a_actor->IsDead(false)) {
			DropDoNothingPackage(a_actor);
		}
		ConsoleQueue::Run(std::format("{:08X}.evp", a_actor->GetFormID()));
	}

	// May become unnecessary now that the hooked update finishes the weapon's subgraph switch itself (FinishSubgraphSwitches,
	// dev `weapontail`), as does DrawMatch's asking again: both kept until a rig run shows a stand-in draws its new weapon
	// without them. Dev `weapontail bare` skips it and DrawMatch's asking again (MatchWeaponDrawn), for that run.
	void RedrawWeapon(RE::Actor* a_actor)
	{
		if (redrawOff.load(std::memory_order_relaxed)) {
			return;
		}
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			entry->redraw = true;
			entry->nextDrawAttempt = std::max(entry->nextDrawAttempt, std::chrono::steady_clock::now() + 1s);  // let the equipping finish
		}
	}

	void HoldDraw(RE::Actor* a_actor, std::chrono::steady_clock::duration a_for)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			entry->nextDrawAttempt = std::max(entry->nextDrawAttempt, std::chrono::steady_clock::now() + a_for);
		}
	}

	void SetDrinking(RE::Actor* a_actor, bool a_drinks)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			entry->drinkUntil = a_drinks ? std::chrono::steady_clock::now() + ActionState::HOLD : std::chrono::steady_clock::time_point{};
		}
	}

	void AllowAI(RE::Actor* a_actor, std::chrono::milliseconds a_for)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			entry->aiUntil = std::chrono::steady_clock::now() + a_for;
		}
	}

	bool AIAllowed(RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		const auto       entry = Find(a_actor);
		return entry && std::chrono::steady_clock::now() < entry->aiUntil;
	}

	void Hold(RE::Actor* a_actor, bool a_hold)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			if (entry->held && !a_hold) {
				// Its graph is in its base state again, or still standing where it was held: what DriveAnimation sent before
				// is sent again (the sneak) and tested (the start) as it follows its target once more.
				entry->appliedFlags = 0;
				ActionState::Reset(entry->swim);
				ActionState::Reset(entry->drink);
				entry->nextResync = {};
				entry->setOffCheck = {};
				Restart(*entry);  // it glides on from where it was left standing
			}
			entry->held = a_hold;
			entry->carried = entry->carried && a_hold;
		}
	}

	void Carry(RE::Actor* a_actor, bool a_carry)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			entry->carried = a_carry;
		}
	}

	void ForceGraphSetUp(RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			entry->forceSetUp = true;
		}
	}

	std::string DescribeGraphSetUp(RE::Actor* a_actor)
	{
		const auto process = a_actor ? a_actor->currentProcess : nullptr;
		if (!process || !process->middleHigh) {
			return "setup=no process";
		}
		if (!GraphSetUpKnown()) {
			return "setup=not known on " + Runtime::Describe();
		}
		static Runtime::Relocation<bool (*)(RE::AIProcess*)> queued{ QUEUED_INITIAL_POSE };
		static Runtime::Relocation<bool (*)(RE::AIProcess*, RE::Actor*, std::uint32_t)> loaded{ SUBGRAPHS_LOADED };
		std::uint32_t setUps = 0;
		{
			std::scoped_lock l{ lock };
			if (const auto entry = Find(a_actor)) {
				setUps = entry->setUps;
			}
		}
		return std::format("setup queued={} subgraphs loaded={} setUps={}", queued(process), loaded(process, a_actor, SUBGRAPH_PRIORITY), setUps);
	}

	bool KeepEssential(RE::Actor* a_actor)
	{
		if (!a_actor || OverriddenEssential(a_actor)) {
			return false;
		}
		MakeEssential(a_actor);
		return true;
	}

	void SetDown(RE::Actor* a_actor, bool a_down)
	{
		{
			std::scoped_lock l{ lock };
			const auto entry = Find(a_actor);
			if (!entry) {
				return;
			}
			if (!a_down) {
				// Up from the engine's downed pose into its base state: told again whether it moves, its sneak and its draw. Also
				// for one a blow here put down (not laid down by us: RemotePlayers' KnockedDown), whose graph played the same pose.
				entry->moving = false;
				entry->appliedFlags = 0;
				ActionState::Reset(entry->swim);
				ActionState::Reset(entry->drink);
				entry->nextResync = {};
				entry->setOffCheck = {};
				entry->idleRelease = {};
				entry->redraw = true;
				entry->nextDrawAttempt = std::chrono::steady_clock::now() + 1s;  // the get-up plays first
				entry->sneakRetell = std::chrono::steady_clock::now() + 2s;      // and is over by then
			}
			if (a_down) {
				entry->sneakRetell = {};
			}
			entry->down = a_down;
		}
		// As the engine downs an essential character: its life state, which plays the graph's bleedout start or stop through
		// the default bleedout actions (Actor::SetLifeState), and, as our own player's while down (Downed.cpp), no recovery
		// of its own.
		// Essential through its reference's own override (ExtraDataList::OverrideEssential; true is 1, false 2, "not
		// essential"): the engine's per-frame actor update (ProcessLists, +C63BC0, apart from the Actor::Update we replace)
		// sets the essential and protected flags anew from that override or the base every frame, then stands an actor in
		// essential-down that is neither back up at once (SetLifeState alive). The kEssential that SuppressBehavior sets
		// was gone by then: laid down, the stand-in got up 20 ms later, every time (rig, 2026-10-20). Its base is a settler
		// the world's own settlers share, never made essential itself. The override stays essential as it gets up too
		// (MakeEssential): it used to be set to "not essential" then, which left a stand-in that had once lain down for its
		// downed friend killable by anything here.
		MakeEssential(a_actor);
		using BoolFlag = RE::Actor::BOOL_FLAGS;
		if (a_down) {
			a_actor->boolFlags.set(BoolFlag::kNoBleedoutRecovery);
			a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kEssentialDown);
		} else {
			// Its health back first: stood up at none, the engine would put it down again at once.
			KeepHealthy(a_actor);
			a_actor->boolFlags.reset(BoolFlag::kNoBleedoutRecovery);
			a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
		}
	}

	bool SetNpcDown(RE::Actor* a_actor, bool a_down)
	{
		if (!a_actor || a_actor->IsDeleted()) {
			return false;
		}
		std::optional<std::uint8_t> putBack;
		bool                        hold = false;  // an override of ours to put on (or on again)
		{
			std::scoped_lock l{ lock };
			const auto entry = Find(a_actor);
			if (!entry || entry->kind != Kind::kNpc) {
				return false;
			}
			if (a_down) {
				// Kept from the first lay-down: one already ours (laid down again after a save let it up) keeps the first.
				if (!entry->npcOverride) {
					entry->npcOverride = EssentialOverrideOf(a_actor);
				}
				hold = true;
				entry->sneakRetell = {};
			} else {
				putBack = std::exchange(entry->npcOverride, std::nullopt);
				// Up from the downed pose into its base state, told again whether it moves, its sneak and its draw (as SetDown).
				entry->moving = false;
				entry->appliedFlags = 0;
				entry->nextResync = {};
				entry->setOffCheck = {};
				entry->idleRelease = {};
				entry->redraw = true;
				entry->nextDrawAttempt = std::chrono::steady_clock::now() + 1s;
				entry->sneakRetell = std::chrono::steady_clock::now() + 2s;
			}
			entry->down = a_down;
		}
		using BoolFlag = RE::Actor::BOOL_FLAGS;
		if (hold) {
			// Down as the engine downs an essential character (SetDown): essential through the reference's override while it
			// lies there, or the engine's per-frame update stands an actor in essential-down that is neither essential nor
			// protected back up at once (a friend's copy of a protected NPC is protected here too; of their companion, often
			// neither), and no recovery of its own: its runner's game says when it gets up.
			MakeEssential(a_actor);
			a_actor->boolFlags.set(BoolFlag::kNoBleedoutRecovery);
			if (!DownRules::IsDownState(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState))) {
				a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kEssentialDown);
			}
			return true;
		}
		// Its health back first: stood up at none, the engine would put it down again at once. Its runner's next report sets
		// it to the health it got up with there (NpcSync tells CopyWatch it stands at this).
		KeepHealthy(a_actor);
		a_actor->boolFlags.reset(BoolFlag::kNoBleedoutRecovery);
		if (putBack) {
			PutEssentialBack(a_actor, *putBack);
		}
		if (DownRules::IsDownState(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState))) {
			a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
		}
		return true;
	}

	bool IsNpcDown(const RE::Actor* a_actor)
	{
		if (!a_actor) {
			return false;
		}
		{
			std::scoped_lock l{ lock };
			const auto entry = Find(a_actor);
			if (!entry || entry->kind != Kind::kNpc || !entry->down) {
				return false;
			}
		}
		return DownRules::IsDownState(static_cast<std::int32_t>(static_cast<const RE::ActorState&>(*a_actor).lifeState));
	}

	bool StandUpOwnDown(RE::Actor* a_actor)
	{
		if (!a_actor || a_actor->IsDeleted() || !DownRules::IsDownState(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState))) {
			return false;
		}
		bool registered = false;
		{
			std::scoped_lock l{ lock };
			const auto entry = Find(a_actor);
			registered = entry && entry->kind == Kind::kNpc;
		}
		if (registered) {
			return SetNpcDown(a_actor, false);  // told again whether it moves, its sneak and its draw, as any get-up of a mirror's
		}
		// As SetNpcDown's get-up: its health back first (stood up at none, the engine would put it down again at once).
		KeepHealthy(a_actor);
		a_actor->boolFlags.reset(RE::Actor::BOOL_FLAGS::kNoBleedoutRecovery);
		a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
		return true;
	}

	void EndNpcHold(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return;
		}
		std::optional<std::uint8_t> putBack;
		{
			std::scoped_lock l{ lock };
			const auto entry = Find(a_actor);
			if (!entry || entry->kind != Kind::kNpc) {
				return;
			}
			putBack = std::exchange(entry->npcOverride, std::nullopt);
		}
		if (putBack) {
			a_actor->boolFlags.reset(RE::Actor::BOOL_FLAGS::kNoBleedoutRecovery);
			PutEssentialBack(a_actor, *putBack);
		}
	}

	void GraphRebuilt(RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			// What the old graph was told is nothing to the new one: it stands, not sneaking, in its base state. A stand-in
			// switched into its frame mid-walk kept moving=true, and the fresh graph was told "moveStart" only by the resync
			// half a second on (0.8.7-rc1 soak: moving=true, Speed=312, legs still).
			entry->moving = false;
			entry->appliedFlags = 0;
			ActionState::Reset(entry->swim);
			ActionState::Reset(entry->drink);
			entry->nextResync = {};
			entry->setOffCheck = {};
			entry->idleRelease = {};
			entry->engineSwim = false;  // a swim the engine started on the old graph is asked again (Swim)
			Restart(*entry);
		}
	}

	namespace
	{
		// What Actor.SnapIntoInteraction does once its own checks are past (the native at +10FBB20, which calls nothing else):
		// a free marker looked for, and the actor put in it at once (Actor's slot 0xCD, PutActorInChairBedQuick). True if it
		// is in, or was already. The same work StopInteractingQuick undoes, which StandUp calls from here too.
		constexpr REL::ID SNAP_INTO_INTERACTION{ 2227202 };  // (Actor*, TESObjectREFR*) (+BB33A0)
	}

	bool Enter(RE::Actor* a_actor, RE::TESObjectREFR* a_furniture, Entry a_way)
	{
		if (!a_actor || !a_furniture || !IsRegistered(a_actor)) {
			return false;
		}
		bool asked = false;
		if (a_way == Entry::kSnap) {
			// The engine's own function, not the script call that ends in it: after a load that call was queued and did nothing,
			// six tries of six and unsaid, while the console's put the same copy in the same bed every time (the rig, 2026-12-28).
			// This one runs now and answers. The native's checks come first: both have their 3D, and the actor is no ragdoll.
			static const Runtime::Feature snap{ "Puppets: straight into furniture", { SNAP_INTO_INTERACTION, KNOCKED_OR_UP } };
			if (snap.On()) {
				static Runtime::Relocation<bool (*)(RE::Actor*, RE::TESObjectREFR*)> snapInto{ SNAP_INTO_INTERACTION };
				static Runtime::Relocation<bool (*)(RE::Actor*)>                      knockedOrUp{ KNOCKED_OR_UP };
				asked = a_actor->currentProcess && a_actor->Get3D() && a_furniture->Get3D() && !knockedOrUp(a_actor) && snapInto(a_actor, a_furniture);
			} else {
				// Both ends need a script object, and a stand-in or a plain chair is bound to none until one is made for it
				// (as LooksMenu does for a stand-in). The VM runs the call a frame or more later.
				const auto self = Papyrus::BoundObject(a_actor, "Actor", true);
				const auto target = Papyrus::BoundObject(a_furniture, "ObjectReference", true);
				asked = self && target && Papyrus::CallOn(self, "SnapIntoInteraction", [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
					a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 1 };
					a_out[0] = target;
				});
			}
		} else {
			// Only plain furniture (a seat, a bed): a workbench or a terminal activated by anyone but the player is left to the
			// snap, rather than risk the engine opening its menu.
			const auto base = a_furniture->GetObjectReference();
			const auto furniture = base && base->GetFormType() == RE::ENUM_FORM_ID::kFURN ? static_cast<const RE::TESFurniture*>(base) : nullptr;
			if (furniture && furniture->wbData.type == RE::WorkbenchData::Type::kNone) {
				ConsoleQueue::Run(std::format("{:08X}.activate {:08X}", a_furniture->GetFormID(), a_actor->GetFormID()));
				asked = true;
			}
		}
		if (asked) {
			Hold(a_actor, true);
		}
		return asked;
	}

	bool StandUp(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return false;
		}
		const auto furniture = OccupiedFurniture(a_actor);
		const bool inArmor = a_actor->extraList && a_actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kPowerArmor);
		// Never a power armor frame (letting go would take the armor's state off it) nor a seat on another actor, and
		// not one with no AI process left (its cell went): the engine works on that process to let go.
		const bool stood = furniture && !furniture->As<RE::Actor>() && !inArmor && a_actor->currentProcess;
		if (stood) {
			a_actor->StopInteractingQuick(true, false, true);
		}
		Hold(a_actor, false);
		return stood;
	}

	RE::NiPointer<RE::TESObjectREFR> FurnitureOf(const RE::Actor* a_actor)
	{
		return a_actor ? OccupiedFurniture(a_actor) : RE::NiPointer<RE::TESObjectREFR>{};
	}

	void SetTarget(RE::Actor* a_actor, const Motion& a_motion)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			entry->target = a_motion;
			entry->hasTarget = true;
		}
	}

	std::optional<Put> LastPut(const RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		const auto entry = Find(a_actor);
		return entry ? entry->put : std::nullopt;
	}

	void SetProbe(bool a_on)
	{
		probeOn.store(a_on, std::memory_order_relaxed);
		if (!a_on) {
			std::scoped_lock l{ probeLock };
			probeRows.clear();
			probeDropped = 0;
		}
	}

	bool ProbeOn() { return probeOn.load(std::memory_order_relaxed); }

	std::vector<ProbeRow> DrainProbe()
	{
		std::vector<ProbeRow> out;
		std::uint32_t         dropped = 0;
		{
			std::scoped_lock l{ probeLock };
			out.swap(probeRows);
			dropped = std::exchange(probeDropped, 0);
		}
		if (dropped) {
			REX::INFO("Puppets: the probe dropped {} rows between two drains (more than {} kept)", dropped, PROBE_ROWS);
		}
		return out;
	}

	EngineMoves EngineMovesOf(const RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		const auto entry = Find(a_actor);
		return entry ? entry->engineMoves : EngineMoves{};
	}

	Pushes PushesOf(const RE::Actor* a_actor)
	{
		std::scoped_lock l{ lock };
		const auto       entry = Find(a_actor);
		return entry ? entry->pushes : Pushes{};
	}

	const RE::BSFixedString& VariableName(const char* a_name)
	{
		// Every name a gait sends: made once, the first time any is asked for (the language guards a function-local
		// static's making, and nothing of ours locks on the way through after that). A name outside the table would be
		// a programming error: it is logged once and the graph is sent an empty name, which it refuses.
		struct Entry
		{
			const char*       name;
			RE::BSFixedString fixed;
		};
		static const auto& names = *new auto([] {
			std::vector<const char*> list{
				Gait::Event(Gait::Kind::kWalk), Gait::Event(Gait::Kind::kRun),
				Gait::WeaponEvent(Gait::Kind::kWalk), Gait::WeaponEvent(Gait::Kind::kRun),
				Gait::SneakEvent(Gait::Kind::kWalk), Gait::SneakEvent(Gait::Kind::kRun),
				CreatureGait::RANGE_VARIABLE, CreatureGait::MARKER_VARIABLE,
				MirrorGait::PERSON_MARKER, MirrorGait::GAIT_VARIABLE, MirrorGait::WEAPON_GAIT_VARIABLE,
				MirrorGait::WALK_RATE, MirrorGait::RUN_RATE, MirrorGait::WEAPON_WALK_RATE, MirrorGait::WEAPON_RUN_RATE,
				MirrorGait::IDLE_VARIABLE
			};
			for (const auto& range : CreatureGait::RANGES) {
				list.push_back(range.event);
				list.push_back(range.rateVariable);
			}
			for (const auto variable : MirrorGait::CREATURE_VARIABLES) {
				list.push_back(variable);
			}
			for (const auto event : { MoveSync::Event::kStart, MoveSync::Event::kStop, MoveSync::Event::kStillMoving }) {
				for (const bool sneaking : { false, true }) {
					const auto sent = MoveSync::NamesOf(event, sneaking);
					list.push_back(sent.first);
					list.push_back(sent.second);
				}
			}
			// The swim start's bare events (ActionState.h, PerformOrNotify). The swim's stop is never sent bare.
			for (const bool person : { false, true }) {
				for (const bool armor : { false, true }) {
					for (const bool weaponOut : { false, true }) {
						list.push_back(ActionState::SwimStartEvent(person, armor, weaponOut));
					}
				}
			}
			// The drink's bare events, its start's and its stop's.
			for (const auto name : { ActionState::DrinkStartEvent(false), ActionState::DrinkStartEvent(true), ActionState::DRINK_STOP_EVENT }) {
				list.push_back(name);
			}
			std::vector<Entry> table;
			for (const auto name : list) {
				if (name) {
					table.push_back({ name, RE::BSFixedString{ name } });
				}
			}
			return table;
		}());
		static const RE::BSFixedString& none = *new RE::BSFixedString{};

		// By address first: the names given are the same constants the table was built from. By text for one that is
		// not (the same literal in another translation unit).
		for (const auto& entry : names) {
			if (entry.name == a_name) {
				return entry.fixed;
			}
		}
		for (const auto& entry : names) {
			if (a_name && std::strcmp(entry.name, a_name) == 0) {
				return entry.fixed;
			}
		}
		static std::atomic<bool> warned{ false };
		if (!warned.exchange(true)) {
			REX::WARN("Puppets: VariableName asked for a name outside its table: '{}'", a_name ? a_name : "(null)");
		}
		return none;
	}

	GaitGraph GaitGraphOf(const RE::Actor* a_actor)
	{
		static const RE::BSFixedString& personVar = *new RE::BSFixedString{ MirrorGait::PERSON_MARKER };
		static const RE::BSFixedString& dogVar = *new RE::BSFixedString{ CreatureGait::MARKER_VARIABLE };
		static const auto& creatureVars = *new std::array<RE::BSFixedString, 2>{ RE::BSFixedString{ MirrorGait::CREATURE_VARIABLES[0] }, RE::BSFixedString{ MirrorGait::CREATURE_VARIABLES[1] } };
		static_assert(std::extent_v<decltype(MirrorGait::CREATURE_VARIABLES)> == std::tuple_size_v<std::remove_cvref_t<decltype(creatureVars)>>);

		const auto   graph = static_cast<const RE::IAnimationGraphManagerHolder*>(a_actor);
		float        f = 0.0f;
		std::int32_t n = 0;
		if (graph->GetGraphVariableImplFloat(personVar, f)) {
			return { MirrorGait::Family::kPerson };
		}
		int creature = -1;
		for (int i = 0; i < static_cast<int>(std::size(creatureVars)) && creature < 0; ++i) {
			if (graph->GetGraphVariableImplInt(creatureVars[i], n)) {
				creature = i;
			}
		}
		const auto family = MirrorGait::Identify(false, creature == 0 && graph->GetGraphVariableImplFloat(dogVar, f), creature);
		return { family, family == MirrorGait::Family::kCreature ? MirrorGait::CREATURE_VARIABLES[creature] : nullptr };
	}

	std::string Describe(const RE::Actor* a_actor)
	{
		Puppet puppet;
		{
			std::scoped_lock l{ lock };
			const auto entry = Find(a_actor);
			if (!entry) {
				return "puppet=no";
			}
			puppet = *entry;
		}
		const auto furniture = OccupiedFurniture(a_actor);
		constexpr const char* FAMILIES[] = { "none", "person", "dog", "creature" };
		auto       out = std::format("puppet: moving={} speed={:.0f} idleStops={} taken={} resyncs={} sit={} furniture={:08X} seatExits={} held={} ownerGait={} played={} graph: family={}", puppet.moving, puppet.target.speed, puppet.idleStops,
			puppet.idleStopsTaken, puppet.resyncsTaken, static_cast<int>(a_actor->DoGetSitSleepState()), furniture ? furniture->GetFormID() : 0, puppet.seatExits, puppet.held,
			(puppet.target.flags & Protocol::kOwnGait) ? std::format("{}@{:.2f}", puppet.target.gait, CreatureGait::UnpackRate(puppet.target.gaitRate)) : std::string{ "none" }, puppet.range,
			FAMILIES[std::to_underlying(GaitGraphOf(a_actor).family)]);
		// What the locomotion graph holds: a dog that refuses to move shows bForceIdleStop (sitting or
		// lying), and one that runs shows its gait in iSyncLocomotionRangeID (3 is the run, CreatureGait.h) and the rate
		// each clip plays at (played= is the gait a dog's copy was last told, -1 standing: not ownerGait's when the speed
		// rules that one out, CreatureGait::Fits); a person's gait is iSyncLocomotionSpeed (0 walk, 1 jog, 2 run), and
		// iSyncIdleLocomotion is 1 while a graph moves; iIsInSneak and iSyncSneakWalkRun are what a sneaking one was told.
		const auto graph = static_cast<const RE::IAnimationGraphManagerHolder*>(a_actor);
		for (const auto name : { "Speed", "iSyncLocomotionRangeID", "iSyncLocomotionSpeed", "iSyncIdleLocomotion", "iIsInSneak", "iSyncSneakWalkRun", "fWalkClipMult", "fTrotClipMult", "fTrotFastClipMult", "fRunClipMult", "bAnimationDriven", "bForceIdleStop" }) {
			const RE::BSFixedString var{ name };
			float                   f = 0.0f;
			std::int32_t            n = 0;
			bool                    b = false;
			// The float getter copies any variable's raw bits, so an int or a bool read through it showed 0.
			if (name[0] == 'i' && graph->GetGraphVariableImplInt(var, n)) {
				out += std::format(" {}={}", name, n);
			} else if (name[0] == 'b' && graph->GetGraphVariableImplBool(var, b)) {
				out += std::format(" {}={}", name, b);
			} else if (name[0] == 'f' && graph->GetGraphVariableImplFloat(var, f)) {
				out += std::format(" {}={:.2f}", name, f);  // a clip's rate
			} else if (graph->GetGraphVariableImplFloat(var, f)) {
				out += std::format(" {}={:.0f}", name, f);
			}
		}
		// The animation steps scaled to its owner's time while our game, or its owner's, ran slowed on its own: all puppets',
		// with the last scale and step, then this one's: the rate its owner's game runs it at (0: not said), its steps
		// scaled and the scale of its last step.
		out += std::format(" animScaled={} x{:.2f} step={:.4f}", scaledSteps.load(std::memory_order_relaxed), lastScale.load(std::memory_order_relaxed),
			lastStep.load(std::memory_order_relaxed));
		out += std::format(" ownerRate={:.2f} ownScaled={} ownScale=x{:.2f}", puppet.target.rate, puppet.scaledSteps, puppet.stepScale);
		// Its drive (puppetdrive): the mode, whether it glides now, how far off its path it was last update, how often it was
		// put on its path rather than glided, and the Direction its legs were last given from the way it went (-1 none).
		out += std::format(" drive={} gliding={} driveErr={:.1f} placements={} legs={:.2f}", GetDrive() == Drive::kGlide ? "glide" : "place", puppet.drive.started,
			puppet.driveError, puppet.placements, puppet.legs.direction.value_or(-1.0f));
		// The swim and the drink its graph was asked into (ActionState.h): whether it is taken to be in, then asks/taken/given up.
		out += std::format(" swim={} {}/{}/{} drink={} {}/{}/{}", puppet.swim.in, puppet.swim.asks, puppet.swim.taken, puppet.swim.giveUps, puppet.drink.in, puppet.drink.asks, puppet.drink.taken,
			puppet.drink.giveUps);
		return out + " " + DescribeAim(a_actor);
	}

	std::string DescribeAim(const RE::Actor* a_actor)
	{
		const auto&           at = a_actor->data.location;
		const AimPoint::Point from{ at.x, at.y, at.z };
		auto                  out = std::format("angleX={:.1f} angleZ={:.1f}", a_actor->data.angle.x * AimPoint::TO_DEGREES, a_actor->data.angle.z * AimPoint::TO_DEGREES);
		if (const auto point = GetAimPoint(a_actor)) {
			// shoulderPitch: the pitch from AimPoint::MIRROR_HEIGHT, which NpcSync sends for an NPC this game runs and a
			// mirrored copy is aimed from.
			out += std::format(" aimPoint=({:.0f},{:.0f},{:.0f}) aimPitch={:.1f} aimHeading={:.1f} shoulderPitch={:.1f}", point->x, point->y, point->z,
				AimPoint::PitchTo(from, *point), AimPoint::HeadingTo(from, *point) * AimPoint::TO_DEGREES, AimPoint::OwnerPitch(from, *point).value_or(0.0f));
		} else {
			out += CanAim(a_actor) ? " aimPoint=none" : " aimPoint=- (no mover)";
		}
		{
			std::scoped_lock l{ lock };
			if (const auto entry = Find(a_actor); entry && entry->kind == Kind::kPlayer) {
				out += std::format(" ownerPitch={:.0f}", entry->target.pitch);
			} else if (entry) {
				// A mirrored NPC: the pitch its owner's copy aims at, as received (none: it aims at nothing there).
				out += entry->target.ownerAim ? std::format(" ownerAim={:.0f} ownerTurn={:.0f}", *entry->target.ownerAim, entry->target.ownerTurn * AimPoint::TO_DEGREES) : std::string{ " ownerAim=none" };
			}
		}
		// What the weapon behaviour's aim modifier makes of it: bAimActive while it turns the arms, its offsets
		// from the point, and its limits.
		const auto graph = static_cast<const RE::IAnimationGraphManagerHolder*>(a_actor);
		for (const auto name : { "bAimActive", "bAimEnabled" }) {
			bool b = false;
			if (graph->GetGraphVariableImplBool(RE::BSFixedString{ name }, b)) {
				out += std::format(" {}={}", name, b);
			}
		}
		for (const auto name : { "IsPlayer", "Pitch", "AimPitchCurrent", "AimHeadingCurrent", "fDirectAtSavedGain", "AimPitchMaxUp", "AimPitchMaxDown" }) {
			float f = 0.0f;
			if (graph->GetGraphVariableImplFloat(RE::BSFixedString{ name }, f)) {
				out += std::format(" {}={:.2f}", name, f);
			}
		}
		return out;
	}

	std::string AimAt(RE::Actor* a_actor, std::optional<float> a_pitch)
	{
		if (!CanAim(a_actor)) {
			return "error: the actor has no mover yet";
		}
		if (a_pitch) {
			const auto& at = a_actor->data.location;
			SetAimPoint(a_actor, AimPoint::Along({ at.x, at.y, at.z }, a_actor->data.angle.z, *a_pitch));
		} else {
			ClearAimPoint(a_actor);
		}
		return DescribeAim(a_actor);
	}

	std::optional<RE::NiPoint3> AimPointOf(const RE::Actor* a_actor)
	{
		const auto point = GetAimPoint(a_actor);
		return point ? std::optional<RE::NiPoint3>{ RE::NiPoint3{ point->x, point->y, point->z } } : std::nullopt;
	}

	void SetVoiceMode(std::uint32_t a_mode)
	{
		voiceMode.store(a_mode, std::memory_order_relaxed);
	}

	std::uint32_t VoiceMode()
	{
		return voiceMode.load(std::memory_order_relaxed);
	}

	void SetDrive(Drive a_drive)
	{
		if (driveMode.exchange(a_drive, std::memory_order_relaxed) != a_drive) {
			REX::INFO("Puppets: drive {}", a_drive == Drive::kGlide ? "glide" : "place");
		}
	}

	Drive GetDrive()
	{
		return driveMode.load(std::memory_order_relaxed);
	}

	void SetLegsFrom(LegsFrom a_from)
	{
		legsFrom.store(a_from, std::memory_order_relaxed);
	}

	void SetLegs(GraphChannels::Legs a_legs)
	{
		legsMode.store(a_legs, std::memory_order_relaxed);
		REX::INFO("Puppets: legs mode {} (puppetlegs)", GraphChannels::NameOf(a_legs));
	}

	void SetSneakWalk(bool a_owners)
	{
		sneakSpeed.store(a_owners, std::memory_order_relaxed);
		REX::INFO("Puppets: sneak walk speed {} (sneakwalk)", a_owners ? "owners" : "reported");
	}

	std::string DescribeSneakWalk()
	{
		return std::format("speed={}", sneakSpeed.load(std::memory_order_relaxed) ? "owners" : "reported");
	}

	GraphChannels::Legs GetLegs()
	{
		return legsMode.load(std::memory_order_relaxed);
	}

	std::string DescribeLegs()
	{
		return std::format("legs={} wayTold={} wayTaken={} setOffsFound={}", GraphChannels::NameOf(legsMode.load(std::memory_order_relaxed)), wayTold.load(std::memory_order_relaxed),
			wayTaken.load(std::memory_order_relaxed), setOffsFound.load(std::memory_order_relaxed));
	}

	LegsFrom GetLegsFrom()
	{
		return legsFrom.load(std::memory_order_relaxed);
	}

	void SetEngineMove(StandInMove::Mode a_mode)
	{
		if (engineMove.exchange(a_mode, std::memory_order_relaxed) != a_mode) {
			REX::INFO("Puppets: the engine's walk of a puppet we place is {}", a_mode == StandInMove::Mode::kAll ? "held, and its fall" : a_mode == StandInMove::Mode::kAir ? "held, and its fall while its friend is in the air" : a_mode == StandInMove::Mode::kHold ? "held" : "let through");
		}
	}

	StandInMove::Mode GetEngineMove()
	{
		return engineMove.load(std::memory_order_relaxed);
	}

	void SetGlideClock(GlideClock a_clock)
	{
		if (glideClock.exchange(a_clock, std::memory_order_relaxed) != a_clock) {
			REX::INFO("Puppets: gliding on the {}", a_clock == GlideClock::kWall ? "time of the update" : "engine frame timer's time");
		}
	}

	GlideClock GetGlideClock()
	{
		return glideClock.load(std::memory_order_relaxed);
	}

	void SetGlideVertical(GlideVertical a_vertical)
	{
		if (glideVertical.exchange(a_vertical, std::memory_order_relaxed) != a_vertical) {
			REX::INFO("Puppets: gliding, its height {}", a_vertical == GlideVertical::kPath ? "from its path" : "glided with the rest");
		}
	}

	GlideVertical GetGlideVertical()
	{
		return glideVertical.load(std::memory_order_relaxed);
	}

	void InstallMoveStep()
	{
		if (moveStepHooked.load(std::memory_order_relaxed)) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < MOVE_STEP_STUB) {
			REX::WARN("Puppets: no room for the movement step's hook ({} bytes free); puppetdrive move stays off", trampoline.free_size());
			return;
		}
		const auto site = HookChain::Site(MOVE_STEP_CALLER.id(), MOVE_STEP_CALL, MOVE_STEP.address());
		// The engine's movement step, or another plugin's hook of this call (ours goes in front of it and calls it, docs/HOOKS.md).
		if (!HookChain::Note(HookChain::AtCall(site, MOVE_STEP.address()), "Puppets: the actor's movement step")) {
			REX::WARN("Puppets: the actor's step doesn't call the movement step where 1.11.240 does (another plugin's patch?); left as it is, puppetdrive move stays off");
			return;
		}
		originalMoveStep = reinterpret_cast<MoveStepFn>(trampoline.write_call<5>(site, &MoveStepHook));
		moveStepHooked.store(true, std::memory_order_relaxed);
		REX::INFO("Puppets: hooked the actor's movement step (+{:X}+{:X} -> +{:X}); puppetdrive move is {}", MOVE_STEP_CALLER.offset(), MOVE_STEP_CALL, MOVE_STEP.offset(),
			engineDriven.load(std::memory_order_relaxed) ? "on" : "off");
	}

	void InstallControllerPlace()
	{
		if (originalSetLocation) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < MOVE_STEP_STUB) {
			REX::WARN("Puppets: no room for the hook of an actor's place after the physics ({} bytes free); a friend's stand-in bobs on the seat it drives from", trampoline.free_size());
			return;
		}
		const auto site = HookChain::Site(CONTROLLER_PLACE.id(), CONTROLLER_PLACE_CALL, SET_LOCATION.address());
		const auto found = HookChain::AtCall(site, SET_LOCATION.address());
		if (!HookChain::Note(found, "Puppets: an actor's place after the physics")) {
			REX::WARN("Puppets: the engine doesn't put an actor where its character controller is where 1.11.240 does (another plugin's patch?); left as it is, a friend's stand-in bobs on the seat it drives from");
			return;
		}
		originalSetLocation = reinterpret_cast<SetLocationFn>(found.target);  // first: a worker thread may run the call as it is written
		trampoline.write_call<5>(site, &ControllerPlaceHook);
		REX::INFO("Puppets: hooked an actor's place after the physics (+{:X}+{:X}): a driver's stand-in stays on the seat", CONTROLLER_PLACE.offset(), CONTROLLER_PLACE_CALL);
	}

	bool SetEngineDriven(bool a_on)
	{
		if (a_on && !moveStepHooked.load(std::memory_order_relaxed)) {
			REX::WARN("Puppets: puppetdrive move on refused: the movement step is not hooked");
			return false;
		}
		// Each switch, either way, counts afresh: a rig run reads only its own mode's counts. A swim the engine started is
		// stopped by the next update with the mode off (Swim), and asked again from the engine's own flag with it on.
		{
			std::scoped_lock l{ lock };
			engineStats = {};
			for (auto& [actor, puppet] : puppets) {
				puppet.engineCounts = {};
			}
		}
		if (engineDriven.exchange(a_on, std::memory_order_relaxed) != a_on) {
			REX::INFO("Puppets: a live puppet is {}", a_on ? "moved by the engine's own movement step with our step (puppetdrive move on)" : "put on its path by our update (puppetdrive move off)");
		}
		return true;
	}

	bool GetEngineDriven()
	{
		return engineDriven.load(std::memory_order_relaxed);
	}

	std::string DescribeEngineMove()
	{
		std::string out = std::format("engine={} engineHeld={} engineLet={}", StandInMove::Name(engineMove.load(std::memory_order_relaxed)),
			engineHeldCalls.load(std::memory_order_relaxed), engineLetCalls.load(std::memory_order_relaxed));
		return out + " " + DescribeEngineDriven(true);
	}

	namespace
	{
		std::string DescribeCounts(const EngineDrive::Counts& a_counts)
		{
			// snaps: stall/far/farUp, then jump/space/fresh (EngineDrive::Arrival).
			return std::format("moved={} still={} notTaken={} again={} fromLoop={} corrected={} snaps={}/{}/{} jumps={}/{}/{} placedAir={} placedGraph={} placedStill={} "
							   "placedNoBody={} maxErr={:.1f}/{:.1f} snapErr={:.1f}/{:.1f} swimStarts={}/{} swimStops={}/{}",
				a_counts.moved, a_counts.still, a_counts.notTaken, a_counts.again, a_counts.fromLoop, a_counts.corrected, a_counts.snapStall, a_counts.snapFar, a_counts.snapFarUp,
				a_counts.snapJump, a_counts.snapSpace, a_counts.snapFresh, a_counts.placedAir, a_counts.placedGraph, a_counts.placedStill, a_counts.placedNoBody,
				a_counts.maxError, a_counts.maxErrorZ, a_counts.maxSnapError, a_counts.maxSnapErrorZ,
				a_counts.swimStarts, a_counts.swimStartsRefused, a_counts.swimStops, a_counts.swimStopsRefused);
		}
	}

	std::string DescribeEngineDriven(bool a_always)
	{
		const bool                                                     on = engineDriven.load(std::memory_order_relaxed);
		EngineDrive::Counts                                            stats;
		std::vector<std::pair<std::uint32_t, EngineDrive::Counts>> each;
		{
			std::scoped_lock l{ lock };
			stats = engineStats;
			if (a_always) {
				for (const auto& [actor, puppet] : puppets) {
					if (puppet.engineCounts.Any()) {
						each.emplace_back(puppet.formId, puppet.engineCounts);
					}
				}
			}
		}
		if (!a_always && !on && !stats.Any()) {
			return {};
		}
		std::string out = std::format("move={} {}", !moveStepHooked.load(std::memory_order_relaxed) ? "unhooked" : on ? "on" : "off", DescribeCounts(stats));
		std::sort(each.begin(), each.end(), [](const auto& a_a, const auto& a_b) { return a_a.first < a_b.first; });
		for (const auto& [formId, counts] : each) {
			out += std::format(" | {:08X} {}", formId, DescribeCounts(counts));
		}
		return out;
	}

	std::string Describe()
	{
		const auto resyncs = standInResyncs.load(std::memory_order_relaxed);
		const auto setUp = graphsSetUp.load(std::memory_order_relaxed);
		std::string out;
		if (resyncs != 0) {
			out = std::format("graphResyncs={}", resyncs);
		}
		if (setUp != 0) {
			out += std::format("{}graphsSetUp={}", out.empty() ? "" : " ", setUp);
		}
		if (const auto asks = drawAsks.load(std::memory_order_relaxed); asks != 0) {
			out += std::format("{}draws={}/{}", out.empty() ? "" : " ", asks, drawGiveUps.load(std::memory_order_relaxed));
		}
		if (const auto restarts = drawRestarts.load(std::memory_order_relaxed); restarts != 0) {
			out += std::format("{}drawRestarts={}", out.empty() ? "" : " ", restarts);
		}
		// The weapon and default subgraph switches Actor::Update's tail finished (FinishSubgraphSwitches), then the calls that
		// left one open; "(off)" when switched off, "(bare)" with the holster-and-redraw off.
		if (const auto weapon = weaponTailRuns.load(std::memory_order_relaxed), def = defaultTailRuns.load(std::memory_order_relaxed),
			left = tailLeftOpen.load(std::memory_order_relaxed);
			weapon != 0 || def != 0 || left != 0 || !weaponTail.load(std::memory_order_relaxed) || redrawOff.load(std::memory_order_relaxed)) {
			out += std::format("{}weaponTail={}/{}/{}{}", out.empty() ? "" : " ", weapon, def, left,
				!weaponTail.load(std::memory_order_relaxed) ? "(off)" : redrawOff.load(std::memory_order_relaxed) ? "(bare)" : "");
		}
		if (const auto dropped = doNothingsDropped.load(std::memory_order_relaxed); dropped != 0) {
			out += std::format("{}doNothingsDropped={}", out.empty() ? "" : " ", dropped);
		}
		// The engine-driven mode, while it is on or once it moved anything (puppetdrive move): the rig compares modes by it.
		if (const auto driven = DescribeEngineDriven(false); !driven.empty()) {
			out += std::format("{}{}", out.empty() ? "" : " ", driven);
		}
		out += std::format("{}replayedEffectsRefused={} replayedEffectsLanded={}", out.empty() ? "" : " ", replayedEffectsRefused.load(std::memory_order_relaxed), replayedEffectsLanded.load(std::memory_order_relaxed));
		if (const auto refused = effectsRefused.load(std::memory_order_relaxed); refused != 0) {
			out += std::format("{}effectsRefused={}", out.empty() ? "" : " ", refused);
		}
		if (const auto seen = linesSeen.load(std::memory_order_relaxed); seen != 0 || voiceMode.load(std::memory_order_relaxed) != StandInVoice::DEFAULT) {
			out += std::format("{}ownLines={}/{} voiceMode={}", out.empty() ? "" : " ", seen, linesEnded.load(std::memory_order_relaxed), voiceMode.load(std::memory_order_relaxed));
		}
		return out;
	}

	void Tick()
	{
		const auto now = std::chrono::steady_clock::now();

		std::vector<std::pair<const RE::Actor*, std::uint32_t>> due;
		{
			std::scoped_lock l{ lock };
			for (auto& [actor, puppet] : puppets) {
				// Not while its own AI runs (a climb into or out of power armor): a new package mid-climb can
				// break off the furniture use the AI is in the middle of. It gets one as soon as that is over.
				// Nor while it is held for furniture (Hold): a new package can make the engine take it out of its seat.
				if (now >= puppet.nextIdleRefresh && now >= puppet.aiUntil && !puppet.held) {
					puppet.nextIdleRefresh = now + IDLE_REFRESH;
					due.emplace_back(actor, puppet.formId);
				}
			}
		}

		// The owners (RemotePlayers, NpcSync) unregister actors the game deleted, but only on their
		// next update; never touch an actor that may already be gone.
		for (const auto& [actor, formId] : due) {
			const auto live = SaveGuard::LookUp<RE::Actor>(formId);
			// Still ours: one released since the list was made (ReleaseNpc) never gets it back, or it would stand still in
			// the game that now runs it.
			if (live == actor && !live->IsDead(false) && IsRegistered(live)) {
				live->InitiateDoNothingPackage();
			}
		}
	}
}
