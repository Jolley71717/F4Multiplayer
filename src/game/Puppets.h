#pragma once

#include "game/GraphChannels.h"
#include "game/MirrorGait.h"
#include "game/MotionDrive.h"
#include "game/MotionPath.h"
#include "game/StandInMove.h"
#include "game/StandInRide.h"

// Puppets are actors driven entirely by us: remote players' stand-ins, and NPCs whose AI runs in
// another player's game. Their AI update is replaced with the engine's no-AI update, and their
// transform and animation state are forced to a target every frame.
namespace Puppets
{
	// How a puppet should be positioned and animated.
	struct Motion
	{
		RE::NiPoint3  position;
		float         heading = 0.0f;    // radians
		float         speed = 0.0f;      // units/second
		float         direction = 0.0f;  // travel relative to heading, fraction of a turn (0 fwd, 0.25 right, 0.5 back)
		float         pitch = 0.0f;      // aim up (+) or down (-), degrees: the owner's angle x (AimPoint.h)
		std::uint16_t moveMode = 0;      // ActorState::moveMode bits of the remote player
		std::uint8_t  flags = 0;         // Protocol::StateFlags
		std::uint8_t  gait = 0;          // with Protocol::kOwnGait: a mirrored NPC's gait and its clip's rate in its owner's game
		std::uint8_t  gaitRate = 0;      // (Protocol::ActorState::gait, gaitRate; MirrorGait.h, CreatureGait.h)
		// A mirrored NPC: the pitch its owner's copy aims its gun at (Protocol::ActorState::aimPitch), none while that
		// copy aims at nothing (AimPoint::ForMirror).
		std::optional<float> ownerAim;
		// Where it goes from the moment this motion was sampled (MotionPath.h): the engine's update puts it where the path is
		// at the moment that update runs. Empty: at position and heading.
		MotionPath::Path path;
		// The rate its owner's game runs it at, game seconds a real second, for the step its animation is played by here
		// (game/StandInTime.h): a friend's own player's (RealTime::PlayerRate) for their stand-in, their world's
		// (RealTime::WorldRate) for an NPC their game runs. 0: not said, the rate friends' games run at (RealTime::FriendsRate).
		float rate = 0.0f;
		// Gliding (Drive::kGlide): the window ahead its velocity is its path's average over (MotionDrive::Tuning::lookAhead),
		// 0 the default (a friend's states, 30 a second); a mirrored NPC's states come further apart (MotionDrive::LookAheadFor).
		float lookAhead = 0.0f;
		// Put on its path this update even while gliding, and glided on afresh after: a stand-in whose 3D is being swapped
		// (into or out of its power armor frame) is not blended across the swap.
		bool place = false;
		// A stand-in whose friend rides an actor (a vertibird; StandInRide.h): put at its spot every update with its legs
		// still, never in the air, jumping or swimming, whatever speed and flags this motion carries.
		bool riding = false;
		// ... in our own copy of that actor: at a_local in its frame, the frame's place taken from the copy's own placing at
		// the same moment when it is a puppet too (our copy of a friend's vertibird, mirrored), so the two go together.
		// RemotePlayers' position above stands for a vehicle that is no puppet. The vehicle's address is only a key.
		struct Mount
		{
			const RE::Actor*   vehicle = nullptr;
			std::uint32_t      vehicleId = 0;
			RE::ObjectRefHandle handle;  // ... to read one that is no puppet (our own game's bird) where it is now
			StandInRide::Frame frame;  // its 3D's, as RemotePlayers last read it: the rotation and scale are used
			StandInRide::Vec   local;
			// Seated in a seat of it (StandInRideSeat.h): a_local is that seat's own spot in it, and the stand-in is kept there,
			// turned seatYaw from the vehicle's heading, while it is held in that seat. Not seated: a_local is its friend's spot,
			// where it is kept while it is held on its way in.
			bool  seated = false;
			float seatYaw = 0.0f;
			// ... and its seat does not carry it there itself (RemotePlayers found it off that spot: StandInRideSeat::Carry), so
			// it is put there each update. Left to the engine's seat until then.
			bool carry = false;
		};
		std::optional<Mount> mount;
	};

	// How a puppet's update moves it to its target's path. kPlace: put where the path is at FrameClock::PlaceAt every frame
	// (as shipped up to 0.29). kGlide, the default: moved along it by a velocity on the engine frame's time, what it is off the path blended out
	// (MotionDrive.h), put there only on its first frame, after a stall, in a new space or when far off; its legs' Direction
	// and the engine's movement fields from the way it is drawn going. Every kind of puppet (stand-ins, mirrored NPCs and
	// companions, creatures) alike. Dev: puppetdrive. Any thread.
	enum class Drive : std::uint8_t
	{
		kPlace,
		kGlide,
	};
	void SetDrive(Drive a_drive);
	[[nodiscard]] Drive GetDrive();
	// Gliding, where a humanoid puppet's legs' Direction comes from: the way it is drawn going (kDrawn), or the one its
	// owner's game sent (kSent, as placed). Dev: puppetdrive direction. Any thread.
	enum class LegsFrom : std::uint8_t
	{
		kDrawn,
		kSent,
	};
	void SetLegsFrom(LegsFrom a_from);
	[[nodiscard]] LegsFrom GetLegsFrom();
	// Gliding, the time each step is taken on: the moment its update runs (kWall), or the engine frame timer's time
	// (kFrame, FrameClock::Now, as PR 686 shipped it), which on frames of uneven length is a frame out of step with when the
	// frame is drawn. Dev: puppetdrive clock. Any thread.
	enum class GlideClock : std::uint8_t
	{
		kWall,
		kFrame,
	};
	void SetGlideClock(GlideClock a_clock);
	[[nodiscard]] GlideClock GetGlideClock();
	// Gliding, where its height comes from: its path at the time of the update, as placing has it (kPath), or glided with the rest
	// (kGlide, as PR 686 had it), which rounds a jump's arc: the drive's velocity is the path's averaged over the next
	// 100 ms and eased, so a jump peaked 9 u under the friend's on the rig and eased into its landing over 200 ms
	// (MotionDrive::Tuning::heightFromPath). Dev: puppetdrive vertical. Any thread.
	enum class GlideVertical : std::uint8_t
	{
		kPath,
		kGlide,
	};
	void SetGlideVertical(GlideVertical a_vertical);
	[[nodiscard]] GlideVertical GetGlideVertical();
	// Whether the engine's own walk of a puppet our update places is let through or held (StandInMove.h: its movement
	// controller walks it forward along its heading between our updates). Dev: puppetdrive engine. Any thread.
	void SetEngineMove(StandInMove::Mode a_mode);
	[[nodiscard]] StandInMove::Mode GetEngineMove();
	// How much of the height our update put a puppet the engine's walk is held from at it keeps when its character
	// controller's physics step ends (StandInMove::KeepsHeight, StandInMove::Height): kOurs by default; kFall only its falls
	// in the air and off the ground; kEngine none, the controller's as before (its fall in a jump, off a rim). Dev: puppetdrive
	// height ours|fall|engine. Any thread.
	void SetHeight(StandInMove::Height a_height);
	[[nodiscard]] StandInMove::Height GetHeight();
	// Dev: the engine's movement calls on puppets since the start, held and let through, for puppetdrive's reply.
	[[nodiscard]] std::string DescribeEngineMove();
	// How a puppet's legs' Speed and Direction are got to its graph (GraphChannels::Legs; kEvents by default). Dev: puppetlegs.
	// Any thread.
	void SetLegs(GraphChannels::Legs a_legs);
	[[nodiscard]] GraphChannels::Legs GetLegs();
	// Dev (puppetlegs): the mode, and with events how many move events were sent to puppets' graphs and taken.
	[[nodiscard]] std::string DescribeLegs();
	// Dev (sneakwalk), to compare on the rig: whether a crouched stand-in with its weapon away is fed the Speed its owner's own
	// graph plays (Gait::GraphSpeed, the default) or the reported speed as before. Any thread.
	void SetSneakWalk(bool a_owners);
	[[nodiscard]] std::string DescribeSneakWalk();

	enum class Kind
	{
		kPlayer,  // a remote player's stand-in: can't be hurt, activated or killed
		kNpc,     // a world NPC mirrored from its owner: can be hurt and killed normally
	};

	// Marks an actor as a puppet. Installs the hooks on first use.
	void Register(RE::Actor* a_actor, Kind a_kind = Kind::kPlayer);
	// Forgets an actor by address and form ID; the actor itself is never read (it may be gone already).
	void Unregister(const RE::Actor* a_actor, std::uint32_t a_formId);

	// True for remote players' stand-ins (not mirrored NPCs).
	[[nodiscard]] bool IsPuppet(const RE::Actor* a_actor);

	// Our E on a friend's stand-in goes on to the door our look meant behind it (PressPast.h): "on" (the default) or "off"
	// (as before: the press does nothing), "" to only read; the mode and the counts (the dev channel's presspast).
	[[nodiscard]] std::string SetPressPast(std::string_view a_mode);

	// True for any puppet: a remote player's stand-in or a mirrored NPC.
	[[nodiscard]] bool IsRegistered(const RE::Actor* a_actor);

	// Whether the actor uses furniture (sits or lies on it, or still holds it getting off).
	[[nodiscard]] bool InFurniture(const RE::Actor* a_actor);

	// Where a puppet's owner aims: the heading (radians) and the pitch (degrees up) its owner's game sent, or for a
	// mirrored NPC the pitch its owner's copy aims at (none while it aims at nothing: level). None for no puppet. Any
	// thread (the puppet's last state, under its lock): the launch hook aims every launch of a stand-in's and a copy's
	// inert shot by it (InertShots, InertShot::Aims), as the engine otherwise fires an NPC's shot at whoever it looks at.
	struct OwnerAim
	{
		float heading = 0.0f;  // radians, 0 along +y, a quarter turn along +x
		float pitch = 0.0f;    // degrees, up positive
	};
	[[nodiscard]] std::optional<OwnerAim> AimOf(const RE::Actor* a_actor);

	// Unregisters a mirrored NPC and gives it back to its own AI: drops the do-nothing package it was given (evp alone keeps
	// it) and has its own package picked again. Main thread.
	void ReleaseNpc(RE::Actor* a_actor);

	// The puppet's equipment changed: draw the weapon again once it is in place. (Drawing before
	// the weapon arrives leaves the actor flagged as drawn but empty-handed, and then it can't
	// play attacks.)
	void RedrawWeapon(RE::Actor* a_actor);

	// No draw or holster is asked of the puppet for this long (a replayed throw plays first: DrawMatch::THROW_HOLD).
	void HoldDraw(RE::Actor* a_actor, std::chrono::steady_clock::duration a_for);

	// Sets the puppet's target motion; applied on the actor's next update.
	void SetTarget(RE::Actor* a_actor, const Motion& a_motion);

	// Dev (trace): when the engine's update last put the puppet at its target, and where. That is what is drawn, at that
	// moment of the frame; the actor's place read at another moment says nothing of how evenly it went.
	struct Put
	{
		std::chrono::steady_clock::time_point at;
		RE::NiPoint3                          position;
		std::chrono::steady_clock::time_point placedAt;  // the time on its path it was put at (FrameClock.h)
		std::chrono::steady_clock::time_point frameAt;   // the time of the frame the engine's timer had marked then (FrameClock.h)
		std::chrono::steady_clock::time_point previousAt;  // and the frame before's
	};
	[[nodiscard]] std::optional<Put> LastPut(const RE::Actor* a_actor);

	// Dev (trace ... probe): one engine update of a puppet that has a target, as the update found it before it wrote
	// anything, and where it put it. Its rows say what the engine did to the puppet between two of our updates (found less
	// the last put), which of the two was drawn (the 3D's world place), what its character controller thinks it is doing,
	// and who else writes its graph's Direction and Speed (read back before ours are written), against the way the body
	// really went. Off by default: one relaxed atomic read an update while off.
	//
	// Its 3D's root (world and local heights) at the points of a frame where something could move it after our update put it:
	// as our update ended (after its UpdateNoAI placed the 3D), and around the engine's animation step of it (the last one
	// since, and how many there were), with the actor's own height then. NaN: not seen.
	struct Seen3D
	{
		float         endWorld = std::numeric_limits<float>::quiet_NaN();
		float         endLocal = std::numeric_limits<float>::quiet_NaN();
		std::uint32_t anims = 0;
		float         animBefore = std::numeric_limits<float>::quiet_NaN();
		float         animAfter = std::numeric_limits<float>::quiet_NaN();
		float         animLocal = std::numeric_limits<float>::quiet_NaN();
		float         animPlace = std::numeric_limits<float>::quiet_NaN();
	};
	struct ProbeRow
	{
		std::chrono::steady_clock::time_point at;       // the wall clock as the update ran
		std::chrono::steady_clock::time_point frameAt;  // the engine frame's time then (FrameClock::Now)
		float         frameSeconds = 0.0f;              // the engine's real frame time (BSTimer's realTimeDelta)
		std::uint32_t formId = 0;
		Kind          kind = Kind::kPlayer;
		bool          hasPut = false;  // the update before was ours and put it somewhere (put is that place)
		RE::NiPoint3  put;
		RE::NiPoint3  found;           // data.location as this update began
		bool          hasDrawn = false;
		RE::NiPoint3  drawn;           // its 3D's world translate as this update began: the place last drawn
		RE::NiPoint3  target;          // where this update puts it
		float         heading = 0.0f;  // the heading it is given, radians
		bool          hasController = false;
		std::int32_t  controllerState = -1;  // hknpCharacterContext's current state (0 on the ground, 1 jumping, 2 in the air, ...)
		std::uint32_t controllerFlags = 0;
		std::int32_t  supportCount = 0;
		float         outVelocityZ = 0.0f;   // the controller's last vertical speed (Havok units)
		float         directionRead = -1.0f;  // the graph's Direction and Speed before ours are written (-1: not read)
		float         speedRead = -1.0f;
		bool          animationDriven = false;  // the graph's bAnimationDriven
		float         directionSent = 0.0f;  // the direction and speed its target says (the sender's)
		float         speedSent = 0.0f;
		float         directionPlayed = -1.0f;  // the Direction its legs are given this update (gliding, the drawn one: Legs); -1 none written
		float         directionReal = -1.0f;  // the way it really goes this update (put to target) against its heading, a fraction of a turn; -1 standing
		std::uint8_t  flags = 0;              // Protocol::StateFlags of its target
		MotionDrive::Moved mode = MotionDrive::Moved::kPlaced;  // how the update moved it (Drive)
		float         error = 0.0f;           // gliding: how far it was off its path before the step (MotionDrive::Step::error); 0 placed
		StandInMove::Tally engine;            // the engine's movement calls since our last update: asked and applied across the ground
		bool          engineHeld = false;     // the engine's walk was held then (StandInMove::Mode::kHold or kAll)
		std::uint16_t moveMode = 0;           // its target's moveMode: its friend's ActorState::moveMode bits as sent (Gait::MOVE_*)
		std::uint8_t  gait = 0;               // the gait its graph was last told (Gait::Kind: 0 walk, 1 jog, 2 run)
		// What the engine's Speed and Direction channels read from its process as this update began (GraphChannels.h): the
		// movement direction as the Direction channel writes it (a turn; -1 not read) and the desired speed (-1 not read).
		float         feedDirection = -1.0f;
		float         feedSpeed = -1.0f;
		// What held those channels as this update began (GraphChannels.h; -1 not read; with puppetlegs thaw, what our update
		// before left, so they tell nothing then; heldAtPoll below is read where the channels ran): the
		// process's freezeGraphLocomotionChannels (both; an animation-driven movement agent's) and freezeGraphLocomotionEvents,
		// the graph's bFreezeDirectionUpdate and bFreezeSpeedUpdate; and its bGraphDriven and iSyncForwardState (the forward or
		// backward locomotion the Direction channel's actions switch it to).
		std::int8_t   channelsFrozen = -1;
		std::int8_t   eventsFrozen = -1;
		std::int8_t   freezeDirection = -1;
		std::int8_t   freezeSpeed = -1;
		std::int8_t   graphDriven = -1;
		std::int32_t  forwardState = -1;
		// The legs mode then (GraphChannels::Legs), and what the actor's post-channel functor (Puppets' PostChannelsHook) saw since
		// our last update, just after the engine's channels ran and before ours were written there: how often it ran, the
		// process's freezeGraphLocomotionChannels then (1 held; -1 not seen), the Direction and Speed channels' outputs (what they
		// gave the graph; -1 not read), and the move actions we queued (kAction, kAll). The way the engine walked the body since
		// (its asked steps summed, against the heading, a turn; -1 none): a clip's root motion goes the way the clip goes.
		GraphChannels::Legs legs = GraphChannels::Legs::kProcess;
		std::uint32_t polls = 0;
		std::int8_t   heldAtPoll = -1;
		float         channelDirection = -1.0f;
		float         channelSpeed = -1.0f;
		std::uint32_t actionsQueued = 0;
		float         engineWay = -1.0f;
		// Its character controller's step ends since our last update (bhkCharacterMoveFinishEvent, StandInMove::Finish): how
		// many and how many kept the height it was at, the last one's height before its write, the controller's, and after;
		// the most a step would have taken it down or up; the controller's state then; its friend's path's rise at the last one,
		// and how many went against the way that path went. height: puppetdrive height then.
		StandInMove::Finish finish;
		StandInMove::Height height = StandInMove::Height::kEngine;
		// Where its 3D's root was between the update before and this one, to tell what moves what is drawn apart from where
		// it was put (the rig, PR 911: most drawn back-steps were between our updates, whatever became of the step ends' write):
		// its local height as this update began (drawn is the world one), and the 3D's seen (Seen3D).
		float         drawnLocalZ = std::numeric_limits<float>::quiet_NaN();
		Seen3D        seen;
	};
	void SetProbe(bool a_on);
	[[nodiscard]] bool ProbeOn();
	// The rows since the last drain, oldest first (at most PROBE_ROWS are kept between two drains; older ones are dropped).
	[[nodiscard]] std::vector<ProbeRow> DrainProbe();

	// For net status: of a puppet's updates while it moves, how many found it somewhere other than its last update put it
	// (by more than half a unit: something in the engine moved it between our updates), and how far at most.
	struct EngineMoves
	{
		std::uint32_t moved = 0;
		std::uint32_t frames = 0;
		float         worst = 0.0f;
	};
	[[nodiscard]] EngineMoves EngineMovesOf(const RE::Actor* a_actor);

	// Which locomotion graph any actor has (MirrorGait::Identify), and for a creature's the variable its state is in.
	// Three variable reads: its users keep the answer per actor (a puppet's entry, NpcSync's owned entry), asking again
	// only while it was kNone, since a graph loads after its actor.
	struct GaitGraph
	{
		MirrorGait::Family family = MirrorGait::Family::kNone;
		const char*        stateVariable = nullptr;  // MirrorGait::Family::kCreature only
	};
	[[nodiscard]] GaitGraph GaitGraphOf(const RE::Actor* a_actor);

	// The graph name for a variable or event, made once: building a BSFixedString looks the text up in the engine's string
	// table under its lock, which a mirror's every frame must not do. A fixed table of the names Gait, CreatureGait and
	// MirrorGait define (their events, rate variables and state variables), found by address or text with no lock of
	// ours; a name outside it is a programming error (logged once, an empty name answered).
	[[nodiscard]] const RE::BSFixedString& VariableName(const char* a_name);

	// Dev: whether the puppet's graph is moving, the idle stops sent to free it, how often its graph was
	// found in the other state and put back, its furniture state (sit state, the furniture it holds, how
	// often it was stood up out of furniture, whether it is held for furniture), the gait a dog's owner's game says it plays
	// (ownerGait=state@rate, CreatureGait.h), its locomotion variables, and how many puppet animation steps were scaled
	// to real time while our game ran slowed (animScaled=count xScale step=seconds, all puppets; StandInTime.h).
	[[nodiscard]] std::string Describe(const RE::Actor* a_actor);

	// Dev: where any actor aims (AimPoint.h): its angles in degrees, the point the engine gives its weapon aim
	// (and the pitch and heading that point is at from its feet, and the pitch from its shoulders that NpcSync sends),
	// the pitch a stand-in's owner sent or a mirrored NPC's owner's copy aims at (ownerAim), and the aim modifier's
	// graph variables.
	[[nodiscard]] std::string DescribeAim(const RE::Actor* a_actor);

	// The point the engine gives an actor's weapon aim (the one Actor::SetLookAtTarget left, which an NPC's combat
	// AI sets to what it shoots at), or none: what NpcSync sends of the NPCs it runs (AimPoint::OwnerPitch).
	[[nodiscard]] std::optional<RE::NiPoint3> AimPointOf(const RE::Actor* a_actor);

	// Dev: gives any actor an aim point a_pitch degrees up (or down) along its heading, or with none forgets its
	// point, and describes its aim. A stand-in or a mirrored NPC is given its owner's again on its next update.
	std::string AimAt(RE::Actor* a_actor, std::optional<float> a_pitch);

	// Lets the engine run the actor's own update (AI and all) for a while, for a furniture interaction
	// such as getting into power armor; the stand-in is not warped meanwhile, nor given its idle package
	// again. Each call sets the time left (zero ends it now).
	void AllowAI(RE::Actor* a_actor, std::chrono::milliseconds a_for);

	// The engine rebuilt the puppet's 3D with a fresh animation graph (a stand-in's power armor skeleton came): that graph
	// stands in its base state whatever the old one was told, so it is told at once whether it moves, its sneak again,
	// and a refused start counts as a new spell for the idle stops (ReleaseIdle).
	void GraphRebuilt(RE::Actor* a_actor);

	// A remedy for a graph that plays nothing (ArmorFrames::Remedy::kSetUp): on its next update the puppet's graph is set up
	// afresh (the actor's ModifyInitialAnimationStateImpl) whatever the engine says of its subgraphs, and told again whether
	// it moves. Normally that is done only for a rebuild the engine queued it for, once its subgraphs are loaded.
	void ForceGraphSetUp(RE::Actor* a_actor);
	// Dev: whether the engine has the actor's graph setup queued, whether its subgraphs read loaded, and how often we set it up.
	[[nodiscard]] std::string DescribeGraphSetUp(RE::Actor* a_actor);

	// A stand-in whose friend is down lies where they are (DownRules::StandInDown): down, its life state goes to
	// essential-down, which plays its graph's own downed pose (in a power armor frame too), and it is held there with no
	// recovery of its own; it is still put at its target each update, but told no locomotion, aim or draw. Up again, it is
	// alive again (the engine's get-up) and driven as before. Main thread.
	void SetDown(RE::Actor* a_actor, bool a_down);
	// A mirrored NPC (Kind::kNpc) whose runner's game has it down (Protocol::ActorLife::kDown: a protected or essential NPC
	// knocked down, a companion downed, one bleeding out) lies down with it, as a stand-in does for its friend (SetDown): its
	// life state to essential-down, no recovery of its own, held there through its reference's essential override, and put,
	// not driven, where its runner's lies. The override it had is kept and put back when it gets up (a_down false: its health
	// back, alive again), when it is let go (ReleaseNpc), and before a kill of it (EndNpcHold), never left in a save. False
	// for no mirrored NPC. Main thread.
	bool SetNpcDown(RE::Actor* a_actor, bool a_down);
	// Whether a mirrored NPC lies down for its runner's (SetNpcDown) and still is down (its life state essential-down or
	// bleeding out: not one killed since). Main thread.
	[[nodiscard]] bool IsNpcDown(const RE::Actor* a_actor);
	// A copy down of its own (CopyDown::DownOfItsOwn: not laid down by us, no mirror, so registered or not) stands up as
	// SetNpcDown's get-up stands one: its health back, its recovery its own, alive. False if it is not down. Main thread.
	bool StandUpOwnDown(RE::Actor* a_actor);
	// Our hold of a mirrored NPC laid down (SetNpcDown) ends where it lies: its own essential override back, so the
	// session's kill of it (its runner's game reports it dead: WorldSync::KillNamingNoKiller) is the engine's as for any
	// copy. Main thread.
	void EndNpcHold(RE::Actor* a_actor);
	// A stand-in is essential through its reference's own override from its placing on (Register), so nothing here kills it
	// while its friend lives. Made so again if something took that away (a script's SetEssential(false)): true then. Main
	// thread.
	bool KeepEssential(RE::Actor* a_actor);

	// Furniture (StandInSeat.h). A held puppet is neither placed nor animated by its target: furniture it is in places and
	// animates it, and one waiting to get in, or left beside it, stands where it is. Nor is its do-nothing package renewed
	// meanwhile (a new package can make the engine walk an actor out of its furniture). Its target is still kept.
	void Hold(RE::Actor* a_actor, bool a_hold);
	// Whether a puppet is held now (Hold): by its furniture, or by a kill move played on it (KillMoveSync). Main thread.
	[[nodiscard]] bool IsHeld(const RE::Actor* a_actor);

	// The ways a puppet is sent into furniture, tried in this order, in rounds (StandInSeat::SnapNext, MAX_TRIES).
	enum class Entry
	{
		kSnap,      // Papyrus Actor.SnapIntoInteraction: straight into it, as scenes put NPCs in their seats
		kActivate,  // the furniture activated by it (the console's activate, no OnActivate script), as an NPC uses one
	};
	// Asks the engine to put the puppet in the furniture, and holds it (Hold). It takes a frame or more: see FurnitureOf.
	// False if it could not be asked. An actor (a vertibird: StandInRideSeat) is snapped into only, as the game's own scripts
	// put passengers in one; it is never activated by the puppet.
	bool Enter(RE::Actor* a_actor, RE::TESObjectREFR* a_furniture, Entry a_way);

	// What the engine answered the puppet's last SnapIntoInteraction (Enter, kSnap: true when it took the actor into the
	// furniture or onto the mount), once the VM has run it; nothing until then, or once taken. Each answer is taken once.
	std::optional<bool> TakeSnapAnswer(const RE::Actor* a_actor);

	// Drops any answer kept for the puppet of that form ID (it goes: a new one may be given the same ID).
	void ForgetSnapAnswer(std::uint32_t a_actor);

	// Takes the puppet out of the furniture it is in at once, standing where it is (as a mirror is stood up when its owner's
	// copy walks off), and lets go of it (Hold). False if it was in none. A seat on an actor (a vertibird's) is left only by
	// a stand-in, which only StandInRideSeat puts there; a mirrored NPC in one is its owner's game's.
	bool StandUp(RE::Actor* a_actor);

	// The furniture an actor uses (sits or lies on, works at, or still holds getting off it), or null.
	[[nodiscard]] RE::NiPointer<RE::TESObjectREFR> FurnitureOf(const RE::Actor* a_actor);

	// Periodic maintenance; call once per frame from the main thread.
	void Tick();

	// For the dev status line: how often a stand-in's graph was found walking while it should stand, or
	// the other way round, and put back, and how many stand-ins' rebuilt graphs were set up once their subgraphs loaded (a
	// power armor skeleton's: see Puppets.cpp, SetUpRebuiltGraph). Empty until either happened.
	[[nodiscard]] std::string Describe();

	// A stand-in says nothing of its own (StandInVoice.h): which of the two ways are on (a mask of StandInVoice::kQuietFlag and
	// kEndLines; the default is both). Dev: puppetvoice. Any thread.
	void SetVoiceMode(std::uint32_t a_mode);
	[[nodiscard]] std::uint32_t VoiceMode();
}
