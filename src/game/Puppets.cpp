#include "game/Puppets.h"

#include "game/ActorFilter.h"
#include "game/AimPoint.h"
#include "game/ClickWatch.h"
#include "game/CreatureGait.h"
#include "game/DrawMatch.h"
#include "game/Equipment.h"
#include "game/DownRules.h"
#include "game/FrameClock.h"
#include "game/Gait.h"
#include "game/GraphChannels.h"
#include "game/IdleRelease.h"
#include "game/JumpTell.h"
#include "game/MotionDrive.h"
#include "game/MoveSync.h"
#include "game/PackageRelease.h"
#include "game/PressPast.h"
#include "game/PuppetCombat.h"
#include "game/Papyrus.h"
#include "game/RealTime.h"
#include "game/SaveGuard.h"
#include "game/StandInTime.h"
#include "game/StandInMove.h"
#include "game/StandInSpells.h"
#include "game/StandInVoice.h"

#include "MainThread.h"
#include "Protocol.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <numbers>
#include <optional>
#include <vector>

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
			static const RE::BSFixedString freezeSpeedVar{ "bFreezeSpeedUpdate" };
			static const RE::BSFixedString freezeDirectionVar{ "bFreezeDirectionUpdate" };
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
			std::uint32_t                         seatExits = 0;     // stood up out of furniture (see ReleaseIdle)
			bool                                  held = false;      // held for furniture: neither placed nor driven (see Hold)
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
			StandInMove::Finish                   finish;       // the controller's step ends since our last update (MoveFinishHook; the probe's)
			Seen3D                                seen;         // its 3D since our last update (the probe's: Seen3D)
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
		};

		std::mutex                                    lock;
		std::unordered_map<const RE::Actor*, Puppet> puppets;
		std::atomic<std::size_t>                      puppetCount{ 0 };
		// The puppets' addresses for the engine hooks every actor goes through, asked with no lock (RebuildFilter).
		ActorFilter                                   puppetFilter;
		std::atomic<Drive>                            driveMode{ Drive::kGlide };    // SetDrive
		std::atomic<LegsFrom>                         legsFrom{ LegsFrom::kDrawn };  // SetLegsFrom
		std::atomic<StandInMove::Mode>                engineMove{ StandInMove::Mode::kAir };  // SetEngineMove
		std::atomic<GlideClock>                       glideClock{ GlideClock::kWall };       // SetGlideClock
		std::atomic<GlideVertical>                    glideVertical{ GlideVertical::kPath };  // SetGlideVertical
		std::atomic<std::uint64_t>                    engineHeldCalls{ 0 };  // dev: the engine's movement calls on puppets, held ...
		std::atomic<std::uint64_t>                    engineLetCalls{ 0 };   // ... and let through
		// Whether the height the character controller's step leaves a puppet at is ours where it should be (StandInMove::KeepsHeight,
		// MoveFinishHook; SetHeight), and the step ends of puppets kept at their height and let through so far (dev).
		std::atomic<StandInMove::Height>              heightMode{ StandInMove::Height::kOurs };
		std::atomic<std::uint64_t>                    heightKept{ 0 };
		std::atomic<std::uint64_t>                    heightLet{ 0 };

		// The filter again from the map, as a puppet is added or removed (lock held by the caller).
		void RebuildFilter()
		{
			std::vector<std::uintptr_t> members;
			members.reserve(puppets.size());
			for (const auto& [actor, entry] : puppets) {
				members.push_back(reinterpret_cast<std::uintptr_t>(actor));
			}
			puppetFilter.Rebuild(members);
		}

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
		constexpr REL::ID SET_LOOK_AT{ 2230283 };
		constexpr REL::ID LOOK_AT_POINT{ 2230288 };
		constexpr REL::ID CLEAR_LOOK_AT{ 2230291 };

		// The engine reaches the point through the actor's mover and movement controller, which it does not
		// check for: an actor without them (no 3D yet) is left alone.
		bool CanAim(const RE::Actor* a_actor)
		{
			return a_actor->actorMover != nullptr && a_actor->movementController.get() != nullptr;
		}

		void SetAimPoint(RE::Actor* a_actor, const AimPoint::Point& a_point)
		{
			if (!CanAim(a_actor)) {
				return;
			}
			static REL::Relocation<void (*)(RE::Actor*, RE::NiPoint3&, float, float, float)> setLookAt{ SET_LOOK_AT };
			RE::NiPoint3 point{ a_point.x, a_point.y, a_point.z };
			setLookAt(a_actor, point, std::numeric_limits<float>::min(), 1.0f, 1.0f);
		}

		std::optional<AimPoint::Point> GetAimPoint(const RE::Actor* a_actor)
		{
			if (!CanAim(a_actor)) {
				return std::nullopt;
			}
			static REL::Relocation<bool (*)(const RE::Actor*, RE::NiPoint3&)> lookAtPoint{ LOOK_AT_POINT };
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
			static REL::Relocation<void (*)(RE::Actor*)> clearLookAt{ CLEAR_LOOK_AT };
			clearLookAt(a_actor);
		}

		// A stand-in aims where its owner aims (AimPoint.h), from where it stands now. A mirrored NPC aims at the
		// pitch its owner's copy aims at, and lowers its gun when that copy aims at nothing (AimPoint::ForMirror).
		void Aim(RE::Actor* a_actor, const Puppet& a_puppet)
		{
			const auto&           at = a_actor->data.location;
			const AimPoint::Point feet{ at.x, at.y, at.z };
			if (a_puppet.kind == Kind::kNpc) {
				const auto order = AimPoint::ForMirror(a_puppet.target.ownerAim, GetAimPoint(a_actor).has_value(), feet, a_puppet.target.heading);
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
			static const RE::BSFixedString idleStop{ "IdleStop" };
			static const RE::BSFixedString turnStop{ "turnStop" };
			static const RE::BSFixedString doNotInterrupt{ "bDoNotInterrupt" };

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

		// The actor's weapon state as the engine keeps it, not as GetWeaponMagicDrawn reads it (DrawMatch::StateOf: a weapon
		// on its way to the holster read as away).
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
				stalledFor = now - entry->draw.seenSince;
				what = DrawMatch::Next(entry->draw, wantDrawn, state, entry->redraw, entry->nextDrawAttempt, now);
				if (entry->draw.giveUps != giveUps) {
					drawGiveUps.fetch_add(1, std::memory_order_relaxed);
					if (MoveSync::Loggable(drawGiveUps.load(std::memory_order_relaxed))) {
						REX::INFO("Puppets: {:08X} did not take {} in {} asks; let be until its friend's weapon or its gear changes", a_actor->GetFormID(), wantDrawn ? "a draw" : "a holster",
							DrawMatch::MAX_TRIES);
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

		// With AI off nothing feeds the animation graph, so we do: Speed/Direction every frame,
		// moveStart/moveStop when the remote player starts or stops, and jump events when they
		// leave or reach the ground.
		void DriveAnimation(RE::Actor* a_actor, const Puppet& a_puppet)
		{
			static const RE::BSFixedString speedVar{ "Speed" };
			static const RE::BSFixedString directionVar{ "Direction" };
			static const RE::BSFixedString pitchVar{ "Pitch" };
			static const RE::BSFixedString idleLocomotionVar{ "iSyncIdleLocomotion" };
			static const RE::BSFixedString jumpStart{ "jumpStart" };
			static const RE::BSFixedString jumpFall{ "jumpFall" };
			static const RE::BSFixedString jumpLand{ "jumpLand" };
			static const RE::BSFixedString sneakStart{ "sneakStart" };
			static const RE::BSFixedString sneakStop{ "sneakStop" };

			static const RE::BSFixedString walkMultVar{ MirrorGait::WALK_RATE };
			static const RE::BSFixedString runMultVar{ MirrorGait::RUN_RATE };
			static const RE::BSFixedString weaponWalkMultVar{ MirrorGait::WEAPON_WALK_RATE };
			static const RE::BSFixedString weaponRunMultVar{ MirrorGait::WEAPON_RUN_RATE };
			static const RE::BSFixedString gaitSyncVar{ MirrorGait::GAIT_VARIABLE };
			static const RE::BSFixedString weaponGaitVar{ MirrorGait::WEAPON_GAIT_VARIABLE };
			static const RE::BSFixedString sneakGaitVar{ MirrorGait::SNEAK_GAIT_VARIABLE };
			static const RE::BSFixedString inSneakVar{ "iIsInSneak" };
			static const RE::BSFixedString rangeVar{ CreatureGait::RANGE_VARIABLE };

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
				static const RE::BSFixedString syncDirectionVar{ GraphChannels::SYNC_DIRECTION_VARIABLE };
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
				static const RE::BSFixedString moveForwardEvent{ GraphChannels::MOVE_FORWARD_EVENT };
				static const RE::BSFixedString moveBackwardEvent{ GraphChannels::MOVE_BACKWARD_EVENT };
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
		constexpr REL::ID QUEUED_INITIAL_POSE{ 2232337 };
		// (+CFDD10) whether the actor's subgraph sets (its middle-high process's three) are loaded, asked at a priority;
		// Actor::Update asks at 7.
		constexpr REL::ID SUBGRAPHS_LOADED{ 2231748 };
		constexpr std::uint32_t SUBGRAPH_PRIORITY = 7;

		// ExtraDataList::OverrideEssential(bool) (+2929C0): the reference's own essential setting, over its base's (see SetDown).
		constexpr REL::ID OVERRIDE_ESSENTIAL{ 2190653 };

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
			static REL::Relocation<void (*)(RE::ExtraDataList*, bool)> overrideEssential{ OVERRIDE_ESSENTIAL };
			if (a_actor->extraList) {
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
			if (!process || !process->middleHigh) {
				return false;
			}
			static REL::Relocation<bool (*)(RE::AIProcess*)> queued{ QUEUED_INITIAL_POSE };
			static REL::Relocation<bool (*)(RE::AIProcess*, RE::Actor*, std::uint32_t)> loaded{ SUBGRAPHS_LOADED };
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
			a_puppet.nextResync = {};
			a_puppet.setOffCheck = {};
			a_puppet.idleRelease = {};
			a_puppet.forceSetUp = false;
			std::uint32_t setUps = 0;
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(a_actor)) {
					entry->moving = false;
					entry->appliedFlags = 0;
					entry->nextResync = {};
					entry->setOffCheck = {};
					entry->idleRelease = {};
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
			static const RE::BSFixedString speedVar{ "Speed" };
			static const RE::BSFixedString directionVar{ "Direction" };
			static const RE::BSFixedString animationDrivenVar{ "bAnimationDriven" };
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
				row.drawnLocalZ = root->local.translate.z;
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
				static const RE::BSFixedString freezeDirectionVar{ "bFreezeDirectionUpdate" };
				static const RE::BSFixedString freezeSpeedVar{ "bFreezeSpeedUpdate" };
				static const RE::BSFixedString graphDrivenVar{ "bGraphDriven" };
				static const RE::BSFixedString forwardStateVar{ "iSyncForwardState" };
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
			row.finish = a_puppet.finish;
			row.seen = a_puppet.seen;
			row.height = heightMode.load(std::memory_order_relaxed);
			return row;
		}

		// ... and where the update puts it, how (a_mode, with the drive's a_error) and the Direction its legs play: the row is kept.
		void ProbeEnd(ProbeRow& a_row, const RE::NiPoint3& a_target, float a_heading, MotionDrive::Moved a_mode, float a_error, float a_played)
		{
			a_row.target = a_target;
			a_row.heading = a_heading;
			a_row.mode = a_mode;
			a_row.error = a_error;
			a_row.directionPlayed = a_played;
			a_row.directionReal = a_row.hasPut ? DirectionOfStep(a_row.put, a_target, a_heading) : -1.0f;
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

		// Where a rider's spot in its vehicle is at a_at (Motion::Mount): the vehicle's own placing at that moment when it is a
		// puppet too (our copy of a friend's vertibird, which this same pass puts on its path), turned by the vehicle's 3D as
		// RemotePlayers last read it. One that is no puppet (our own game's bird, flown by our scene, which a quest alias
		// named) is read where it is now, by its handle, so the rider keeps up with it between their states. None for one
		// gone or without usable 3D: the spot RemotePlayers worked out stands. A puppet vehicle is found by its address and
		// form ID under the lock and never read itself: it may be gone.
		// Where MountedAt puts a rider, and the vehicle's heading then (a seated stand-in is turned with it: StandInRideSeat).
		struct MountPose
		{
			RE::NiPoint3 at;
			float        vehicleHeading = 0.0f;
		};

		std::optional<MountPose> MountedAt(const Motion::Mount& a_mount, std::chrono::steady_clock::time_point a_at)
		{
			StandInRide::Frame frame = a_mount.frame;
			float              heading = 0.0f;
			bool               puppet = false;
			{
				std::scoped_lock l{ lock };
				const auto it = puppets.find(a_mount.vehicle);
				if (it != puppets.end() && it->second.formId == a_mount.vehicleId) {
					if (!it->second.hasTarget) {
						return std::nullopt;
					}
					puppet = true;
					const auto& target = it->second.target;
					const auto  at = target.path.At(a_at);
					frame.translate = at ? StandInRide::Vec{ at->x, at->y, at->z } : StandInRide::Vec{ target.position.x, target.position.y, target.position.z };
					heading = at ? at->heading : target.heading;
				}
			}
			if (!puppet) {
				const auto ref = a_mount.handle.get();
				const auto vehicle = ref ? ref->As<RE::Actor>() : nullptr;
				const auto root = vehicle && vehicle->GetFormID() == a_mount.vehicleId && !vehicle->IsDeleted() && !vehicle->IsDisabled() ? vehicle->Get3D() : nullptr;
				if (!root) {
					return std::nullopt;
				}
				frame = StandInRide::FrameOf(root->world);
				frame.translate = { vehicle->data.location.x, vehicle->data.location.y, vehicle->data.location.z };
				heading = vehicle->data.angle.z;
				if (!StandInRide::Usable(frame)) {
					return std::nullopt;
				}
			}
			const auto spot = StandInRide::ToWorld(frame, a_mount.local);
			return MountPose{ RE::NiPoint3{ spot.x, spot.y, spot.z }, heading };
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
					it->second.finish = {};       // ... and its controller's step ends (MoveFinishHook)
					it->second.seen = {};         // ... and its 3D (the probe's)
					it->second.polls = 0;         // ... and what its post-channel functor saw (PostChannelsHook)
					it->second.heldAtPoll = -1;
					it->second.channelDirection = -1.0f;
					it->second.channelSpeed = -1.0f;
					it->second.actionsQueued = 0;
					// Fed again below only by an update that drives its legs: every other way out of this one (a dead mirror,
					// its own AI's turn, furniture, no target yet) leaves the engine's own speed and direction in its process,
					// and the movement call (ApplyMovementDeltaHook) writes none of ours over them.
					it->second.fed.reset();
					// Its friend in the air by the state it is drawn from, or just landed (StandInMove::Air: engine air).
					it->second.air.Saw((it->second.target.flags & Protocol::kInAir) != 0, std::chrono::steady_clock::now());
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
				// Riding (StandInRideSeat.h): held on its way into a seat of our copy of the actor its friend rides, it is kept at
				// their spot in that copy, however it flies; in that seat it is left to the seat, and kept at the seat's own spot,
				// turned as the seat is, only once the seat was found not to carry it (Mount::carry). In other furniture (which
				// RemotePlayers stands it up from) it is not moved.
				if (puppet->target.riding && puppet->target.mount) {
					const auto& mount = *puppet->target.mount;
					const auto  in = OccupiedFurniture(a_this);
					const bool  inIt = in && in->GetFormID() == mount.vehicleId;
					if ((!in && !mount.seated) || (inIt && mount.seated && mount.carry)) {
						if (const auto pose = MountedAt(mount, FrameClock::PlaceAt(now))) {
							a_this->SetPosition(pose->at, true);
							if (inIt) {
								a_this->SetHeading(pose->vehicleHeading + mount.seatYaw);
							}
						}
					}
				}
				a_this->UpdateNoAI(a_delta);
				if (!graphReady) {
					return;
				}
				SetUpRebuiltGraph(a_this, *puppet);
				if (!OccupiedFurniture(a_this)) {
					auto still = *puppet;
					still.target.speed = 0.0f;
					still.target.flags = static_cast<std::uint8_t>(still.target.flags & ~(Protocol::kInAir | Protocol::kJumping));
					DriveAnimation(a_this, still);
				}
				return;
			}
			// Riding an actor for its friend (StandInRide.h): put at its spot with its legs still, on no ground and in no water,
			// whatever the speed and flags its states carry (the bird's speed, a seated player's character state). Aimed and
			// drawn as ever: a rider shoots from the door.
			if (puppet->target.riding) {
				puppet->target.speed = 0.0f;
				puppet->target.direction = 0.0f;
				puppet->target.flags = StandInRide::RideFlags(puppet->target.flags);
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
				const auto mounted = puppet->target.position;  // with a mount: its spot in our copy of the vehicle (RemotePlayers)
				// A rider is put at its spot in its vehicle every update (Motion::riding), never glided.
				const bool        glide = driveMode.load(std::memory_order_relaxed) == Drive::kGlide && !puppet->target.place && !puppet->target.riding;
				MotionDrive::Step step;
				MotionDrive::Vec  drawn;  // gliding: the way it is drawn going, units a second
				auto              placeAt = now;
				if (glide) {
					// Moved from where it was drawn last frame by its path's velocity, with what it is off its path blended out
					// (MotionDrive.h): every frame steps as far as the time since its last update, however unevenly the states it
					// is drawn from were stamped. Put there instead on its first frame, after a stall, far off, or in another cell
					// than it was driven in (a door, a fast travel). The time is the moment this update runs (GlideClock::kWall):
					// the engine's frame timer (kFrame) gives each frame the length of the frame before it, so on frames of
					// uneven length (the rig's VM: 8 and 69 ms in turn) a 69 ms step was drawn 8 ms after the last and an 8 ms
					// one 69 ms after it, a stall and a leap on every pair once nothing else moved it (StandInMove.h).
					placeAt = glideClock.load(std::memory_order_relaxed) == GlideClock::kWall ? now : FrameClock::Now();
					// Its space: an interior cell, or the worldspace outdoors (crossing an exterior cell's edge is no new space).
					const auto parent = a_this->GetParentCell();
					const std::uint32_t cell = !parent ? 0u : parent->IsInterior() ? parent->GetFormID() : parent->worldSpace ? parent->worldSpace->GetFormID() : 0u;
					if (cell != puppet->driveCell) {
						Restart(*puppet);
						puppet->driveCell = cell;
					}
					const float dt = puppet->drive.started ? std::chrono::duration<float>(placeAt - puppet->drive.at).count() : 0.0f;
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
					step = MotionDrive::Advance(puppet->drive, path, placeAt, tuning, MotionDrive::Vec{ found.x, found.y, found.z });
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
					const auto mode = MotionDrive::MovedBy(glide, step);
					const float played = puppet->down || !graphReady ? -1.0f : puppet->target.direction;
					ProbeEnd(*probe, puppet->target.position, puppet->target.heading, mode, glide ? step.error : 0.0f, played);
				}
				// Riding in our copy of the vehicle: at its spot in the copy's frame, the copy's place read off the copy's own path
				// at the same moment, so the two are drawn together however fast the bird goes. The heading stays its friend's.
				if (puppet->target.riding && puppet->target.mount) {
					const auto pose = MountedAt(*puppet->target.mount, placeAt);
					puppet->target.position = pose ? pose->at : mounted;
				}
				a_this->SetPosition(puppet->target.position, true);
				a_this->SetHeading(puppet->target.heading);
				{
					std::scoped_lock l{ lock };
					if (const auto entry = Find(a_this)) {
						entry->put = Put{ now, puppet->target.position, placeAt, FrameClock::Now(), FrameClock::Previous() };
						entry->putLast = true;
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
				static_cast<RE::ActorState&>(*a_this).moveMode = puppet->target.moveMode;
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
			// Dev: where its 3D is as our update leaves it (Seen3D).
			if (probeOn.load(std::memory_order_relaxed) && puppet->hasTarget) {
				if (const auto root = a_this->Get3D()) {
					const float world = root->world.translate.z;
					const float local = root->local.translate.z;
					std::scoped_lock l{ lock };
					if (const auto entry = Find(a_this)) {
						entry->seen.endWorld = world;
						entry->seen.endLocal = local;
					}
				}
			}
			if (!graphReady) {
				return;
			}
			SetUpRebuiltGraph(a_this, *puppet);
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
		void StepAnimation(RE::Actor* a_this, float a_delta);

		// With the probe on, a puppet's 3D is read around its step (Seen3D): the animation step is the engine's last work on its
		// 3D in a frame that could move it apart from where our update put it.
		void UpdateAnimationHook(RE::Actor* a_this, float a_delta)
		{
			if (!probeOn.load(std::memory_order_relaxed) || puppetCount.load(std::memory_order_relaxed) == 0 || !puppetFilter.MayHold(reinterpret_cast<std::uintptr_t>(a_this))) {
				StepAnimation(a_this, a_delta);
				return;
			}
			const auto root = a_this->Get3D();
			const float before = root ? root->world.translate.z : std::numeric_limits<float>::quiet_NaN();
			StepAnimation(a_this, a_delta);
			const auto  rootAfter = a_this->Get3D();
			const float after = rootAfter ? rootAfter->world.translate.z : std::numeric_limits<float>::quiet_NaN();
			const float local = rootAfter ? rootAfter->local.translate.z : std::numeric_limits<float>::quiet_NaN();
			const float place = a_this->data.location.z;
			std::scoped_lock l{ lock };
			if (const auto entry = Find(a_this)) {
				auto& seen = entry->seen;
				++seen.anims;
				seen.animBefore = before;
				seen.animAfter = after;
				seen.animLocal = local;
				seen.animPlace = place;
			}
		}

		void StepAnimation(RE::Actor* a_this, float a_delta)
		{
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
		void ApplyMovementDeltaHook(RE::Actor* a_this, float a_timeDelta, const RE::NiPoint3A& a_delta, const RE::NiPoint3& a_angleDelta)
		{
			// Every actor's movement comes through here: an ordinary NPC leaves with no lock taken (ActorFilter).
			if (puppetCount.load(std::memory_order_relaxed) == 0 || !puppetFilter.MayHold(reinterpret_cast<std::uintptr_t>(a_this))) {
				originalApplyMovement(a_this, a_timeDelta, a_delta, a_angleDelta);
				return;
			}
			const StandInMove::Delta asked{ a_delta.x, a_delta.y, a_delta.z };
			const auto               mode = engineMove.load(std::memory_order_relaxed);
			bool                     hold = false;
			bool                     puppet = false;
			StandInMove::Delta       kept = asked;
			std::optional<Channels>  fed;
			bool                     mirror = false;
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(a_this)) {
					puppet = true;
					mirror = entry->kind == Kind::kNpc;
					const auto now = std::chrono::steady_clock::now();
					const bool aiAllowed = now < entry->aiUntil;
					// A rider (Motion::riding) is held whole: its height is its spot in the vehicle (StandInMove::ModeFor).
					const auto heldIn = StandInMove::ModeFor(mode, entry->target.riding);
					hold = StandInMove::Holds(heldIn, entry->putLast, aiAllowed);
					kept = StandInMove::Kept(asked, hold ? heldIn : StandInMove::Mode::kLet, entry->air.Airborne(now));
					entry->engineTally.Add(asked, kept);
					if (StandInMove::FeedsBack(entry->fed.has_value(), aiAllowed, entry->held, false)) {
						fed = entry->fed;
					}
				}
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

		// Actor's sink of its character controller's bhkCharacterMoveFinishEvent (BSTEventSink at Actor+0x150, its vtable's slot
		// 1: ProcessEvent): the end of the controller's physics step hands the actor the place the controller got to
		// (StandInMove::KeepsHeight has the code it goes through). Hooked only when the code is as read (StandInMove::FinishCode).
		constexpr std::uintptr_t MOVE_FINISH_SINK_OFFSET = 0x150;
		constexpr std::size_t    MOVE_FINISH_INDEX = 1;
		constexpr REL::ID        MOVE_FINISH_VTABLE{ 193789 };  // Actor's vtable of that sink, 0x142569100 in 1.11.240
		constexpr REL::ID        MOVE_FINISH_SINK{ 2230474 };   // the sink, 0x140CAC7D0
		constexpr REL::ID        MOVE_FINISH_WRITE{ 2236495 };  // what it hands the event to, 0x140E1C7F0
		using MoveFinishFn = std::uint32_t (*)(void*, const float*, void*);
		std::uintptr_t hookedMoveFinishVtable = 0;
		MoveFinishFn   originalMoveFinish = nullptr;
		bool           moveFinishRefused = false;  // its code was not as read: never hooked (logged once)

		// Its controller's Havok state (hknpCharacterState: 0 on the ground, 1 jumping, 2 in the air, ...), -1 with none: where the
		// sink itself reads it (the controller's context at +0x2A0, its state at +0x20 there).
		static_assert(offsetof(RE::bhkCharacterController, context) == 0x2A0);
		static_assert(offsetof(RE::hknpCharacterContext, m_currentState) == 0x20);
		std::int32_t ControllerState(const RE::Actor* a_actor)
		{
			const auto process = a_actor->currentProcess;
			const auto middle = process ? process->middleHigh : nullptr;
			const auto controller = middle ? middle->charController.get() : nullptr;
			return controller ? static_cast<std::int32_t>(controller->context.m_currentState) : -1;
		}

		// The event's first 12 bytes are the controller's place, and all the engine reads of it (StandInMove::KeepsHeight): a
		// puppet whose height is ours gets them with its own z in place of the controller's, the way the engine's own list
		// keeps an actor's z. Every other actor, and a puppet's step that keeps nothing, goes to the engine's sink as it is.
		std::uint32_t MoveFinishHook(void* a_this, const float* a_event, void* a_source)
		{
			const auto actor = reinterpret_cast<RE::Actor*>(reinterpret_cast<std::uintptr_t>(a_this) - MOVE_FINISH_SINK_OFFSET);
			// Every actor's controller steps through here: an ordinary NPC (most of them) leaves with no lock taken (ActorFilter).
			if (puppetCount.load(std::memory_order_relaxed) == 0 || !a_event || !puppetFilter.MayHold(reinterpret_cast<std::uintptr_t>(actor))) {
				return originalMoveFinish(a_this, a_event, a_source);
			}
			const auto mode = engineMove.load(std::memory_order_relaxed);
			const auto height = heightMode.load(std::memory_order_relaxed);
			const float was = actor->data.location.z;
			const float step = a_event[2];
			bool        puppet = false;
			bool        keep = false;
			bool        mirror = false;
			std::int32_t state = -1;
			float        rise = 0.0f;
			{
				std::scoped_lock l{ lock };
				if (const auto entry = Find(actor)) {
					puppet = true;
					mirror = entry->kind == Kind::kNpc;
					const auto now = std::chrono::steady_clock::now();
					const bool aiAllowed = now < entry->aiUntil;
					const bool held = StandInMove::Holds(mode, entry->putLast, aiAllowed) && !entry->held;
					if (held) {
						state = ControllerState(actor);
						// How fast its friend's path goes up or down as it is drawn now (StandInMove::Climbing).
						rise = MotionDrive::VerticalSpeed(entry->target.path, now, StandInMove::VERTICAL_WINDOW);
						keep = StandInMove::KeepsHeight(mode, true, entry->air.Airborne(now), state, was, step, rise, height);
					}
				}
			}
			if (!puppet) {
				return originalMoveFinish(a_this, a_event, a_source);
			}
			// A mirrored NPC that died since its update ragdolls on the engine's own.
			if (keep && mirror && actor->IsDead(false)) {
				keep = false;
			}
			std::uint32_t result = 0;
			if (keep) {
				alignas(16) float moved[4]{ a_event[0], a_event[1], was, 0.0f };
				result = originalMoveFinish(a_this, moved, a_source);
				heightKept.fetch_add(1, std::memory_order_relaxed);
			} else {
				result = originalMoveFinish(a_this, a_event, a_source);
				heightLet.fetch_add(1, std::memory_order_relaxed);
			}
			const float after = actor->data.location.z;
			if (probeOn.load(std::memory_order_relaxed)) {
				if (state == -1) {
					state = ControllerState(actor);
				}
				// Where its 3D is as the write is done (the sink itself has just read the same 3D): the write moves only the
				// actor's place, so this says whether what is drawn follows it here or is placed apart from it.
				float drawnZ = std::numeric_limits<float>::quiet_NaN();
				float localZ = std::numeric_limits<float>::quiet_NaN();
				if (const auto root = actor->Get3D()) {
					drawnZ = root->world.translate.z;
					localZ = root->local.translate.z;
				}
				std::scoped_lock l{ lock };
				if (const auto entry = Find(actor)) {
					entry->finish.Add(was, step, after, keep, state, rise);
					entry->finish.drawnZ = drawnZ;
					entry->finish.localZ = localZ;
				}
			}
			return result;
		}

		// The sink's vtable is Actor's (MOVE_FINISH_VTABLE), its slot the engine's sink, and the sink and what it hands the event
		// to as read (StandInMove::FinishCode); else left as it is, logged once.
		void InstallMoveFinishHook(RE::Actor* a_actor)
		{
			const auto vtable = *reinterpret_cast<std::uintptr_t*>(reinterpret_cast<std::uintptr_t>(a_actor) + MOVE_FINISH_SINK_OFFSET);
			if (hookedMoveFinishVtable == vtable || moveFinishRefused) {
				return;
			}
			if (hookedMoveFinishVtable != 0) {
				REX::WARN("Puppets: actor {:08X} uses an unhooked move-finish vtable", a_actor->GetFormID());
				return;
			}
			const auto slot = vtable + sizeof(void*) * MOVE_FINISH_INDEX;
			const auto sink = MOVE_FINISH_SINK.address();
			const auto write = MOVE_FINISH_WRITE.address();
			const auto current = *reinterpret_cast<const std::uintptr_t*>(slot);
			const auto site = sink + StandInMove::FinishCode::SITE_AT;
			const bool asRead = vtable == MOVE_FINISH_VTABLE.address() && current == sink &&
			                    StandInMove::FinishCode::AsRead({ reinterpret_cast<const std::uint8_t*>(sink), StandInMove::FinishCode::SINK_HEAD.size() },
										{ reinterpret_cast<const std::uint8_t*>(site), StandInMove::FinishCode::SITE_SIZE }, site, write,
										{ reinterpret_cast<const std::uint8_t*>(write), StandInMove::FinishCode::WRITE_BACK_HEAD.size() });
			if (!asRead) {
				moveFinishRefused = true;
				const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
				REX::WARN("Puppets: the actor's move-finish sink is not as 1.11.240 has it (vtable +{:X}, slot +{:X}; another version or plugin?): a stand-in's "
						  "height after its controller's step is left to the engine",
					vtable - base, current - base);
				return;
			}
			originalMoveFinish = reinterpret_cast<MoveFinishFn>(current);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&MoveFinishHook));
			hookedMoveFinishVtable = vtable;
			const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
			REX::INFO("Puppets: hooked the actor's move-finish sink (vtable +{:X}, +{:X}): a stand-in's controller does not take it under the height we put it at",
				vtable - base, current - base);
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
				static const RE::BSFixedString speedVar{ "Speed" };
				static const RE::BSFixedString directionVar{ "Direction" };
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
			}
			return originalAddTarget(a_this, a_data);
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
			originalAddTarget = *reinterpret_cast<AddTargetFn*>(slot);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&AddTargetHook));
			hookedMagicVtable = vtable;
			const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
			REX::INFO("Puppets: hooked the actor's magic target (vtable {:X}, AddTarget +{:X}): stand-ins refuse pacify, calm, fear, frenzy and command effects", vtable,
				reinterpret_cast<std::uintptr_t>(originalAddTarget) - base);
		}

		void InstallHook(RE::Actor* a_actor)
		{
			InstallPostChannelsHook(a_actor);
			InstallMagicHook(a_actor);
			InstallMoveFinishHook(a_actor);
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
			originalUpdate = *reinterpret_cast<UpdateFn*>(slot);
			const auto hook = reinterpret_cast<std::uintptr_t>(&UpdateHook);
			// The animation update's slot is read before either is written, so neither original is ever our own hook.
			const auto animationSlot = vtable + sizeof(void*) * UPDATE_ANIMATION_INDEX;
			originalUpdateAnimation = *reinterpret_cast<UpdateFn*>(animationSlot);
			const auto combatSlot = vtable + sizeof(void*) * UPDATE_COMBAT_INDEX;
			originalUpdateCombat = *reinterpret_cast<UpdateCombatFn*>(combatSlot);
			const auto movementSlot = vtable + sizeof(void*) * APPLY_MOVEMENT_INDEX;
			originalApplyMovement = *reinterpret_cast<ApplyMovementFn*>(movementSlot);
			REL::WriteSafeData(slot, hook);
			REL::WriteSafeData(animationSlot, reinterpret_cast<std::uintptr_t>(&UpdateAnimationHook));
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
			RE::NiPoint3 eye{}, looking{};
			player->GetEyeVector(eye, looking, false);
			if (eye.x == 0.0f && eye.y == 0.0f && eye.z == 0.0f) {
				eye = { player->data.location.x, player->data.location.y, player->data.location.z + 120.0f };
			}
			PingRules::Vec from{ eye.x, eye.y, eye.z };
			if (const auto camera = RE::PlayerCamera::GetSingleton(); camera && camera->cameraRoot) {
				const auto& at = camera->cameraRoot->world.translate;
				if (std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z) && (at.x != 0.0f || at.y != 0.0f || at.z != 0.0f)) {
					from = { at.x, at.y, at.z };  // the crosshair's ray starts at the camera (behind the eye in third person)
				}
			}
			const auto                    look = PingRules::LookRay(from, player->data.angle.z, player->data.angle.x);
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
				if (++noDoorBehind <= 5) {
					REX::INFO("Puppets: our E on friend's stand-in {:08X}: no door along our look behind it ({} doors near); nothing done, as before", a_standIn,
						doors.size());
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
				// A friend has nothing to open. Our player's E at them was meant for what is behind them: a door is taken on
				// the next frame (never here, inside ActivateRef with its lock held).
				if (a_actionRef && a_actionRef->IsPlayerRef()) {
					++pressesOnStandIns;
					if (pressPast.load()) {
						const auto id = a_itemActivated->GetFormID();
						MainThread::Post([id] { PressPastStandIn(id); });
					}
				}
				return false;
			}
			return originalActivate(a_this, a_itemActivated, a_actionRef, a_objectToGet, a_count);
		}

		bool ActivateTextHook(RE::TESBoundObject* a_this, RE::TESObjectREFR* a_itemActivated, RE::BSString& a_result)
		{
			if (IsPuppetRef(a_itemActivated)) {
				const char* name = a_itemActivated->GetDisplayFullName();
				name = name ? name : "";
				a_result.Set(name, std::strlen(name));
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
			originalActivate = *reinterpret_cast<ActivateFn*>(activateSlot);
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

	void Register(RE::Actor* a_actor, Kind a_kind)
	{
		if (!a_actor) {
			return;
		}
		InstallHook(a_actor);
		if (a_kind == Kind::kPlayer) {
			InstallActivationHooks(a_actor);
		}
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
		RebuildFilter();
		puppetCount = puppets.size();
	}

	void Unregister(const RE::Actor* a_actor, std::uint32_t a_formId)
	{
		// The actor may be freed already (its owner noticed it gone), so it is never read here; the
		// entry goes only if it is still that actor's, not a newer actor's at the same address.
		std::scoped_lock l{ lock };
		if (const auto it = puppets.find(a_actor); it != puppets.end() && it->second.formId == a_formId) {
			puppets.erase(it);
			RebuildFilter();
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
		return OwnerAim{ .heading = target.heading, .pitch = it->second.kind == Kind::kPlayer ? target.pitch : target.ownerAim.value_or(0.0f) };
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
			static const RE::BSFixedString syncDirectionVar{ GraphChannels::SYNC_DIRECTION_VARIABLE };
			static const RE::BSFixedString moveForwardEvent{ GraphChannels::MOVE_FORWARD_EVENT };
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
		RE::Console::ExecuteCommand(std::format("{:08X}.evp", a_actor->GetFormID()).c_str());
	}

	void RedrawWeapon(RE::Actor* a_actor)
	{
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

	void AllowAI(RE::Actor* a_actor, std::chrono::milliseconds a_for)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			entry->aiUntil = std::chrono::steady_clock::now() + a_for;
		}
	}

	void Hold(RE::Actor* a_actor, bool a_hold)
	{
		std::scoped_lock l{ lock };
		if (const auto entry = Find(a_actor)) {
			if (entry->held && !a_hold) {
				// Its graph is in its base state again, or still standing where it was held: what DriveAnimation sent before
				// is sent again (the sneak) and tested (the start) as it follows its target once more.
				entry->appliedFlags = 0;
				entry->nextResync = {};
				entry->setOffCheck = {};
				Restart(*entry);  // it glides on from where it was left standing
			}
			entry->held = a_hold;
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
		static REL::Relocation<bool (*)(RE::AIProcess*)> queued{ QUEUED_INITIAL_POSE };
		static REL::Relocation<bool (*)(RE::AIProcess*, RE::Actor*, std::uint32_t)> loaded{ SUBGRAPHS_LOADED };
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
			entry->nextResync = {};
			entry->setOffCheck = {};
			entry->idleRelease = {};
			Restart(*entry);
		}
	}

	namespace
	{
		// What the engine answered each puppet's last SnapIntoInteraction (by form ID), set on one of the VM's threads.
		std::mutex                              snapAnswersLock;
		std::unordered_map<std::uint32_t, bool> snapAnswers;
		constexpr std::size_t                   MAX_SNAP_ANSWERS = 64;

		class SnapAnswer final :
			public RE::BSScript::IStackCallbackFunctor
		{
		public:
			explicit SnapAnswer(std::uint32_t a_actor) :
				actor(a_actor)
			{}

			void CallQueued() override {}
			void CallCanceled() override {}
			void StartMultiDispatch() override {}
			void EndMultiDispatch() override {}
			void operator()(RE::BSScript::Variable a_result) override
			{
				const bool took = a_result.is<bool>() && RE::BSScript::get<bool>(a_result);
				std::scoped_lock l{ snapAnswersLock };
				if (snapAnswers.size() < MAX_SNAP_ANSWERS || snapAnswers.contains(actor)) {
					snapAnswers[actor] = took;
				}
			}

		private:
			std::uint32_t actor = 0;
		};
	}

	std::optional<bool> TakeSnapAnswer(const RE::Actor* a_actor)
	{
		if (!a_actor) {
			return std::nullopt;
		}
		std::scoped_lock l{ snapAnswersLock };
		const auto       it = snapAnswers.find(a_actor->GetFormID());
		if (it == snapAnswers.end()) {
			return std::nullopt;
		}
		const bool took = it->second;
		snapAnswers.erase(it);
		return took;
	}

	void ForgetSnapAnswer(std::uint32_t a_actor)
	{
		std::scoped_lock l{ snapAnswersLock };
		snapAnswers.erase(a_actor);
	}

	bool Enter(RE::Actor* a_actor, RE::TESObjectREFR* a_furniture, Entry a_way)
	{
		if (!a_actor || !a_furniture || !IsRegistered(a_actor)) {
			return false;
		}
		bool asked = false;
		if (a_way == Entry::kSnap) {
			// Both ends need a script object, and a stand-in or a plain chair is bound to none until one is made for it
			// (as LooksMenu does for a stand-in). The VM runs the call a frame or more later, and tells SnapAnswer what
			// the engine answered (TakeSnapAnswer).
			const auto self = Papyrus::BoundObject(a_actor, "Actor", true);
			const auto target = Papyrus::BoundObject(a_furniture, "ObjectReference", true);
			const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> answer{ new SnapAnswer(a_actor->GetFormID()) };
			asked = self && target && Papyrus::CallOn(self, "SnapIntoInteraction", [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 1 };
				a_out[0] = target;
			}, answer);
		} else {
			// Only plain furniture (a seat, a bed): a workbench or a terminal activated by anyone but the player is left to the
			// snap, rather than risk the engine opening its menu.
			const auto base = a_furniture->GetObjectReference();
			const auto furniture = base && base->GetFormType() == RE::ENUM_FORM_ID::kFURN ? static_cast<const RE::TESFurniture*>(base) : nullptr;
			if (furniture && furniture->wbData.type == RE::WorkbenchData::Type::kNone) {
				RE::Console::ExecuteCommand(std::format("{:08X}.activate {:08X}", a_furniture->GetFormID(), a_actor->GetFormID()).c_str());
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
		bool       standIn = false;
		{
			std::scoped_lock l{ lock };
			const auto entry = Find(a_actor);
			standIn = entry && entry->kind == Kind::kPlayer;
		}
		// Never a power armor frame (letting go would take the armor's state off it), nor a seat on another actor but a
		// stand-in's (StandInRideSeat put it there; a mirrored NPC on a vertibird's seat is its owner's game's to move), and
		// not one with no AI process left (its cell went): the engine works on that process to let go.
		const bool stood = furniture && (!furniture->As<RE::Actor>() || standIn) && !inArmor && a_actor->currentProcess;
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
		static const auto names = [] {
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
			std::vector<Entry> table;
			for (const auto name : list) {
				if (name) {
					table.push_back({ name, RE::BSFixedString{ name } });
				}
			}
			return table;
		}();
		static const RE::BSFixedString none;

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
		static const RE::BSFixedString personVar{ MirrorGait::PERSON_MARKER };
		static const RE::BSFixedString dogVar{ CreatureGait::MARKER_VARIABLE };
		static const RE::BSFixedString creatureVars[] = { RE::BSFixedString{ MirrorGait::CREATURE_VARIABLES[0] }, RE::BSFixedString{ MirrorGait::CREATURE_VARIABLES[1] } };
		static_assert(std::extent_v<decltype(MirrorGait::CREATURE_VARIABLES)> == std::extent_v<decltype(creatureVars)>);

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
				out += entry->target.ownerAim ? std::format(" ownerAim={:.0f}", *entry->target.ownerAim) : std::string{ " ownerAim=none" };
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

	void SetHeight(StandInMove::Height a_height)
	{
		if (heightMode.exchange(a_height, std::memory_order_relaxed) != a_height) {
			REX::INFO("Puppets: a puppet's height as its controller's step ends is {}", a_height == StandInMove::Height::kOurs ? "ours in the air, off the ground and while its friend goes up or down" :
			                                                                            a_height == StandInMove::Height::kFall ? "ours in the air and off the ground" :
			                                                                                                                     "the controller's");
		}
	}

	StandInMove::Height GetHeight()
	{
		return heightMode.load(std::memory_order_relaxed);
	}

	std::string DescribeEngineMove()
	{
		return std::format("engine={} engineHeld={} engineLet={} height={} heightKept={} heightLet={}{}", StandInMove::Name(engineMove.load(std::memory_order_relaxed)),
			engineHeldCalls.load(std::memory_order_relaxed), engineLetCalls.load(std::memory_order_relaxed), StandInMove::Name(heightMode.load(std::memory_order_relaxed)),
			heightKept.load(std::memory_order_relaxed), heightLet.load(std::memory_order_relaxed), hookedMoveFinishVtable != 0 ? "" : moveFinishRefused ? " (not hooked: the code is not as read)" : " (not hooked yet)");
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
		if (const auto dropped = doNothingsDropped.load(std::memory_order_relaxed); dropped != 0) {
			out += std::format("{}doNothingsDropped={}", out.empty() ? "" : " ", dropped);
		}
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
