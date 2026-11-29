#include "game/RemotePlayers.h"
#include "game/ArmorFrames.h"
#include "trace/Mark.h"
#include "game/ClickWatch.h"
#include "game/ConsoleQueue.h"
#include "game/DeferredDelete.h"
#include "game/Drop3D.h"
#include "game/DownRules.h"
#include "game/Downed.h"
#include "game/Dialogue.h"
#include "game/DrawMatch.h"
#include "game/EngineRefs.h"
#include "game/FrameLoans.h"
#include "game/FriendFrame.h"
#include "game/FriendLight.h"
#include "game/FriendPlace.h"
#include "game/GameStop.h"
#include "game/GraphInfo.h"
#include "game/HeldCopy.h"
#include "game/Hud.h"
#include "game/InventoryStacks.h"
#include "game/LogPace.h"
#include "game/MenuBadges.h"
#include "game/MoveSync.h"
#include "game/NetSim.h"
#include "game/SaveGuard.h"
#include "game/ThroughSave.h"
#include "game/SaveStrays.h"
#include "game/StandInCalm.h"
#include "game/StandInDraw.h"
#include "game/StandInFade.h"
#include "game/StandInGear.h"
#include "game/StandInHold.h"
#include "game/StandInRange.h"
#include "game/StandInRide.h"
#include "game/StandInRideSeat.h"
#include "game/StandInPipboy.h"
#include "game/StandInSeat.h"
#include "game/StandInSilence.h"
#include "game/StandInSpace.h"
#include "game/StandInPass.h"
#include "game/StandInLoaded.h"
#include "game/StateBuffer.h"

#include "game/Face.h"
#include "game/FaceWatch.h"
#include "game/LooksMenu.h"
#include "Config.h"
#include "MainThread.h"
#include "Text.h"
#include "game/CombatReactions.h"
#include "game/EffectTasks.h"
#include "game/FriendBot.h"
#include "game/Equipment.h"
#include "game/NpcSync.h"
#include "game/Papyrus.h"
#include "game/Puppets.h"
#include "game/QuestActors.h"
#include "game/QuestSync.h"
#include "game/RealTime.h"
#include "game/RefTag.h"
#include "game/RemoteEdits.h"
#include "game/Spawns.h"
#include "game/WeaponFire.h"

#include <atomic>
#include <mutex>

namespace RemotePlayers
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		// A place as a friend's state names it.
		struct Spot
		{
			std::uint32_t cell = 0;        // interior cell form ID, or 0 when outside
			std::uint32_t worldspace = 0;  // worldspace form ID, or 0 when inside
			RE::NiPoint3  at;
		};

		// Where a friend left their frame parked.
		Spot SpotOf(const Protocol::ParkedFrame& a_parked)
		{
			return { a_parked.cell, a_parked.worldspace, { a_parked.x, a_parked.y, a_parked.z } };
		}

		// A frame copy of ours, by its handle, with the form ID and base it was placed under (see HeldCopy): for when the
		// engine unloads it with its cell and the handle stops resolving (Refresh).
		struct HeldFrame
		{
			RE::ObjectRefHandle handle;
			HeldCopy::Ids       ids;

			HeldFrame() = default;
			HeldFrame(RE::ObjectRefHandle a_handle) :
				handle(a_handle), ids(SaveGuard::IdsOf(a_handle.get().get()))
			{}

			[[nodiscard]] RE::NiPointer<RE::TESObjectREFR> get() const { return handle.get(); }
		};

		struct RemotePlayer
		{
			std::uint32_t        id = 0;  // their player ID: what the log calls them (never by name)
			std::string          name;
			std::uint32_t        appearance = 0;
			bool                 appearanceWarned = false;  // told the log once that their look is not one we place
			std::optional<Protocol::Face> face;
			std::uint32_t        faceBaseId = 0;  // our copy of the base NPC wearing their face (a runtime form; resolved at use, it may not survive a load)
			bool                 faceTried = false;
			bool                 faceOwnHead = false;   // that copy has their own head (Face::OwnHead): the engine builds it, or not (FaceWatch)
			bool                 faceFallback = false;  // their own head was given up here this session: the settler's face with their body shape
			FaceWatch::StandIn   faceWatch;             // the stand-in's head, while it has their own
			StandInDraw::Track   draw;                  // near us and shown or not, and what was tried (StandInDraw.h)
			DeferredDelete::Root root3D;                // the stand-in's 3D as our frames see it, and a rebuild we asked for (DeferredDelete::Settled)
			StandInFade::Applied fadeApplied;           // its stand-in had UpdateAlpha applied in this spell (StandInFade.h, KeepShown)
			bool                 spawnFailed = false;   // placing a stand-in for them failed since one last stood
			const char*          noStandIn = "";        // why the stand-ins' pass last left them without one
			StandInGear::Gear    gear;  // what they wear and hold, and what the stand-in was dressed in
			StandInLoaded::State loadTold;  // its dressings, and the last one the game's load event was sent again for
			StateBuffer::Buffer  states;  // what they sent lately, and how far in the past it is drawn
			FriendPlace::Track   place;   // their latest state named a place our game lacks: `states` is where they were, not where they are
			RE::ObjectRefHandle  actor;
			// The pointer registered with Puppets. Kept separately so it can be unregistered even
			// if the game deletes the actor behind our back (its handle then no longer resolves).
			// Never dereferenced; registeredId is its form ID.
			RE::Actor*           registered = nullptr;
			std::uint32_t        registeredId = 0;
			std::uint8_t         health = 100;
			bool                 downed = false;
			std::string          shownName;  // the name tag currently on the stand-in
			Clock::time_point    knownAt{};    // when we first heard of them
			bool                 lightOn = false;  // their Pip-Boy light
			RE::ObjectRefHandle  light;            // the light that stands in for it, following the stand-in
			FriendLight::Track   lightTrack;       // when it was placed, and whether its cell was drawn since (see FriendLight::Frame)
			StandInRange::Track  range;  // the current stand-in: when it was placed and whether it was drawn (see StandInRange::Frame)
			bool                 powerArmorOn = false;   // they are in power armor
			std::uint32_t        powerArmorFrame = 0;    // the base form of their frame
			std::uint32_t        powerArmorFrameRef = 0; // their frame itself when every game has it (a pre-placed one), its spawn id when lent to them (FrameLoans), else 0
			bool                 inPowerArmor = false;   // they are in a frame here: the stand-in goes into its copy as soon as it can (see ArmorFrames)
			HeldFrame            frame;                  // the frame we placed for it: the stand-in's to get into, the engine's while it is in, or where they got out
			Clock::time_point    framePlacedAt{};
			ArmorFrames::PlayTime framePlacedPlayed{};    // the same, in the time the game ran (see ArmorFrames::PlayClock)
			ArmorFrames::PlayTime frameActionAt{};        // when they last got out (the copy stands where they did a while)
			const RE::NiAVObject* frameCollisionOff = nullptr;  // the frame's 3D whose collision we turned off; only compared
			int                  switchTries = 0;        // switch-ins in this wear that did not take, or whose skeleton never came (see ArmorFrames::ChooseSwitch)
			ArmorFrames::PlayTime switchTriedAt{};
			ArmorFrames::PlayTime switchedAt{};           // when the switch-in took for this stand-in
			const RE::NiAVObject* armorSkeleton = nullptr;  // the stand-in's 3D found built on the power armor skeleton; only compared
			ArmorFrames::Stride  stride;                  // how long the stand-in's legs stayed still in its frame while they walked (see ArmorFrames::STILL_LIMIT)
			bool                 switchGaveUp = false;   // logged
			bool                 stillKept = false;      // kept in its frame with still legs, no try left (ArmorFrames::Switch::kKept): logged
			int                  remedies = 0;           // remedies tried in place on this stand-in for still legs (ArmorFrames::Remedy)
			Clock::time_point    ownUpdateUntil{};       // its own update runs till then (ArmorFrames::Remedy::kOwnUpdate): its legs are not looked at
			std::optional<ArmorFrames::PlayTime> pickSince;  // when the switch-in was first due for this stand-in in this wear (see ArmorFrames::ChoosePick)
			std::optional<ArmorFrames::PlayTime> keyPutAt;   // when the item that makes the engine pick their frame item was put on it
			int                  pickLogged = -1;        // the last ArmorFrames::Pick logged for this stand-in
			std::optional<RE::NiPoint3> lastTarget;      // where the stand-in was put last frame
			StandInHold::Check   hold;                   // frames it stood still somewhere else than put (net status)
			StandInSpace::Away   away;                   // where their stand-in went as they came onto our very spot (see StandInSpace::Place)
			StandInPass::State   pass;                   // our player let through their stand-in (see StandInPass::Frame and Pass)
			const RE::bhkCharacterController* passController = nullptr;  // the stand-in's character controller last seen; only compared
			bool                 passOurs = false;       // we set the flag that lets characters through on it (see Pass)
			Clock::time_point    holdLoggedAt{};
			StandInCalm::Track   calm;                   // fights with us or another stand-in ended on it (see KeepCalm)
			RE::ObjectRefHandle  original;               // our copy of their pre-placed frame, hidden while they wear theirs
			const RE::NiAVObject* originalHidden = nullptr;  // its 3D we stopped drawing; only compared
			const RE::NiAVObject* originalCollisionOff = nullptr;  // its 3D whose collision we turned off; only compared
			Clock::time_point    originalCheckAt{};
			int                  originalChoice = -1;    // the last ArmorFrames::Original logged
			bool                 originalCounted = false;  // a hide counted for this wear (one hidden again after a load is not a new one)
			ArmorFrames::UnknownFrame frameUnknown;      // a wear whose frame they told is none here: for the log, and for the frame that stands in (see WornFrame)
			std::optional<Spot>  wornAt;                 // where they were as they got into the pre-placed frame they wear
			bool                 wornAtWanted = false;   // that spot is taken from their next state
			bool                 originalMoved = false;  // ours was not where they got in (or moved, or was used) in this wear: left alone
			bool                 originalAway = false;   // in this wear, they got into theirs where it stood parked away from ours, hidden then (see ArmorFrames::OriginalFacts::away)
			bool                 originalParked = false; // ours was last looked at for the frame they left parked, not one they wear
			std::optional<Protocol::ParkedFrame> parked; // out of power armor: the frame they got out of last, where it stands in their world
			HeldFrame            parkedCopy;             // our copy of it there (see ArmorFrames::ChoosePark)
			Clock::time_point    parkedPlacedAt{};
			const RE::NiAVObject* parkedCollisionOff = nullptr;  // its 3D whose collision we turned off; only compared
			std::optional<Protocol::ParkedFrame> parkedTaken;    // the parked frame whose copy somebody here got into: none placed for it again
			std::optional<Protocol::Seat> seat;          // the furniture they use, as their status names it (see UpdateSeat)
			RE::ObjectRefHandle  seatRef;                // ours of it, once found (StandInSeat::Pick)
			Clock::time_point    seatLookAt{};           // none found yet: looked for again then
			int                  seatLooks = 0;          // looks that found none, for this seat
			std::uint32_t        seatActor = 0;          // the stand-in the tries below are for
			int                  seatTries = 0;          // ways into it tried for this seat on that stand-in (Puppets::Entry)
			int                  seatTryLogged = 0;      // the last of those whose progress was logged (StandInSeat::ProgressDue)
			ArmorFrames::PlayTime seatTriedAt{};
			std::optional<ArmorFrames::PlayTime> seatReadySince;  // that stand-in has had its 3D and AI process since (StandInSeat::READY_AFTER)
			bool                 seatHeld = false;       // the stand-in is held for it (Puppets::Hold)
			bool                 seatLogged = false;     // whether it got in, or did not, was logged for this seat
			std::optional<Protocol::Ride> ride;          // the actor they ride, as their status names it (see RideMotion)
			bool                 rideMounted = false;    // the stand-in rides in our copy of it (StandInRide::Choose)
			std::uint32_t        rideVehicle = 0;        // ... that copy (StandInRide::Pick keeps to it)
			std::optional<StandInRide::Why> rideWhy;     // where it rode last, as logged
			std::uint32_t        rideShown = 0;          // ... and in which of ours, as logged
			std::vector<StandInRideSeat::Occupant> rideOccupants;  // everybody in a seat of our copy, while our player rides it too
			std::optional<StandInRide::Vec> rideBeside;  // where it stands beside our player, their spot being somebody's (StandSpot)
			std::optional<StandInRide::Vec> rideBesideLogged;  // ... as last said, and who was aboard then (StandInRideSeat::LogMoved)
			std::vector<StandInRideSeat::Occupant> rideBesideAboard;
			int                  rideSeatClashes = 0;    // seats the engine gave it on this ride that were somebody's
			bool                 rideSeatTaken = false;  // the seat it sits in now is somebody's (StandInRideSeat::Taken)
			// Seated in a seat of our copy of what they ride (StandInRideSeat.h; UpdateRideSeat).
			std::uint32_t        rideSeatActor = 0;      // the stand-in the tries and seatings below are for
			bool                 rideSeatHeld = false;   // the stand-in is held for that seat (Puppets::Hold)
			bool                 rideSeatIn = false;     // it was in that seat at the last update
			int                  rideSeatTries = 0;      // snaps since it was last seated (or the ride began)
			ArmorFrames::PlayTime rideSeatTriedAt{};
			StandInRideSeat::Seatings rideSeatings;      // times this stand-in sat down on this ride, and whether it sits or is getting out
			std::optional<Protocol::Ride> rideSeatOn;    // the ride it sat down on
			std::optional<Puppets::Motion::Mount> rideSeatMount;  // the mount it was last kept seated on
			std::optional<ArmorFrames::PlayTime> rideSeatMissedAt;  // seated, its ride has not found that bird since (StandInRideSeat::Bridge)
			bool                 rideSeatMissLogged = false;  // a miss was said for this seating
			bool                 rideSeatGaveUp = false; // its seat did not carry it on this ride: not sent in again
			StandInRideSeat::SeatKeys rideSeatKeys;      // the seat keyword given to its stand-in now, and those owed back once out of the bird
			std::optional<StandInRideSeat::SeatSpot> rideSeatSpot;  // its seat's own spot in our copy, once it sits
			bool                 rideSeatCarry = false;  // that seat does not carry it: Puppets keeps it there (Mount::carry)
			std::optional<ArmorFrames::PlayTime> rideSeatOffSince;   // off that spot by more than SEAT_OFF since
			std::optional<StandInRideSeat::Why> rideSeatWhy;         // why it is seated or not, as last logged
			std::uint8_t         menu = Protocol::MenuKind::kNone;  // the menu they are in (their status)
			Clock::time_point    statusAt{};             // when their latest status came (one comes every 2 s while their game runs, a menu open or not)
			StandInPipboy::Track pipboy;                 // the Pip-Boy raised on their stand-in while they are in theirs
			DownRules::StandInDown standInDown;         // the stand-in lying down while they are down (Puppets::SetDown)
			bool                 silent = false;         // their stand-in is kept, frozen, through a silence past STALE_AFTER (StandInSilence::Silent)
			Clock::duration      silentFor{};            // the longest silence of the current one, for the log
			StandInSilence::Book foes;                   // NPCs of ours that fought a stand-in of theirs that went, for the next (TurnFoes)
		};

		std::map<std::uint32_t, RemotePlayer> players;
		// The looks friends asked for this run (base NPCs; see Spawn), kept after they leave: a stand-in an
		// earlier version saved may wear one (see IsStandInBase).
		std::set<std::uint32_t> looks;
		// Our own player's head, after a stand-in with a friend's own head took it (see FaceWatch).
		FaceWatch::Ours ourHead;

		// Where a friend is now, as where they got into a pre-placed frame (see SetPowerArmor).
		void TakeWornAt(RemotePlayer& a_player, const Protocol::PlayerState& a_state)
		{
			a_player.wornAt = Spot{ a_state.cell, a_state.worldspace, { a_state.x, a_state.y, a_state.z } };
			a_player.wornAtWanted = false;
		}

		// Stand-ins to delete once their 3D is in (see DeferredDelete).
		// A stand-in (or its light or frame) goes in two steps: disabled now, and marked for deletion a moment
		// later (DeferredDelete::MayDelete), never both in one frame, not even before a save.
		struct Grave
		{
			RE::ObjectRefHandle              actor;
			Clock::time_point                spawnedAt;
			std::optional<Clock::time_point> disabledAt;
			Clock::time_point                buriedAt{};
			bool                             held = false;  // has waited for the player's conversation
			// A stand-in stays one of our puppets until it is disabled: its AI off and its flags kept (the
			// puppet update sets them again every update), kept healthy, and not to be talked to. One kept
			// for the player's conversation used to be let go first, so its AI ran and the player could
			// press E on it, start another conversation, and have it deleted in the middle of that one.
			// Never dereferenced (see RemotePlayer::registered); null for a light or frame.
			const RE::Actor*                 puppet = nullptr;
			std::uint32_t                    puppetId = 0;
			std::uint32_t                    player = 0;  // whose stand-in it was, for the log
			StandInCalm::Track               calm;        // fights with us or another stand-in ended on it while it waits (see KeepCalm)
			std::uint32_t                    id = 0;  // the reference's form ID, for when its handle stops resolving (SaveGuard::Forget)
			// Its address as it was buried: a reference under its id once its handle fails is taken for it only at this
			// address (DeferredDelete::LostLook; ids are given out again). Never dereferenced.
			std::uintptr_t                   address = 0;
			bool                             lostSaid = false;  // its handle failed with it still there: said once
			// A frame whose stand-in is kept for the player's conversation while in it: it waits for the stand-in (hidden
			// with it), instead of being disabled from under the actor held in it.
			RE::ObjectRefHandle              wearer;
			// A stand-in's 3D as it was watched while it stood (RemotePlayer::root3D), watched on here: it is disabled only once
			// the engine is done with it (DeferredDelete::Settled). None for a light or frame (DeferredDelete::Safe).
			std::optional<DeferredDelete::Root> root3D;
			bool                                capSaid = false;  // disabled at DeferredDelete's cap, said once
		};
		std::vector<Grave> graveyard;
		std::uint32_t      flushedBeforeSave = 0;
		// Marked for deletion, and still there until the engine lets go of them: a save in that moment
		// would write them too.
		struct Deleting
		{
			RE::ObjectRefHandle ref;
			std::uint32_t       id = 0;
			bool                told = false;  // what became of it at a save has been logged (see DespawnAll)
		};
		std::vector<Deleting> deleting;
		std::uint32_t      heldForConversation = 0;
		// Graveyard and deleting entries whose handle stopped resolving while their form was still there: still on their way
		// out (OnItsWayOut), though the lists above let go of them (see SaveStrays::LostOnWayOut).
		SaveStrays::LostOnWayOut lostOnWayOut;
		std::uint32_t            lostKept = 0;  // entries so kept

		// An entry whose handle no longer resolves: let go of (SaveGuard::Forget), and kept as lost while a reference of ours
		// is still under its id.
		void LetGoOfLost(std::uint32_t a_id)
		{
			if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id); ref && SaveGuard::Placed(ref) && !lostOnWayOut.Has(a_id, ref)) {
				lostOnWayOut.Add(a_id, ref);
				++lostKept;
			}
			SaveGuard::Forget(a_id);
		}

		// The stand-in is being taken out of the world (a_ref; null when it is gone already): no longer one of our
		// puppets, and a conversation it leaves open as its speaker is ours to end (Dialogue::Removed).
		void Release(Grave& a_grave, RE::TESObjectREFR* a_ref)
		{
			if (a_grave.puppet) {
				Dialogue::Removed(a_grave.id, a_ref);
				Puppets::Unregister(a_grave.puppet, a_grave.puppetId);
				a_grave.puppet = nullptr;
				a_grave.puppetId = 0;
			}
		}

		void Disable(Grave& a_grave, RE::TESObjectREFR* a_ref, Clock::time_point a_now)
		{
			// Said and kept for the crash report first, with its nodes as they are (Drop3D.h).
			const auto& root3D = a_grave.root3D;
			Drop3D::Note(a_grave.puppet || root3D ? Drop3DJournal::What::kStandIn : Drop3DJournal::What::kFrame, a_ref, a_grave.player,
				root3D && root3D->rebuildAt ? std::optional{ a_now - *root3D->rebuildAt } : std::nullopt);
			Release(a_grave, a_ref);
			FriendBot::BeforeRefGoes(a_ref);  // first: the disable frees its AI process, which the player's package may still name
			EffectTasks::Retire(a_ref);  // the disable frees its effects with its AI process: a refresh queued for one is skipped (EffectTask.h)
			Trace::Mark(Trace::MarkId::kDisable, a_ref->GetFormID());  // the engine trace's ring, when it records
			a_ref->Disable();
			// Its 3D dropped here, in our frame, not in the engine's task drain. An actor's disable (+C5D0D0, ID 2229661) only
			// queues task 0x4A (+C4A5F0) and marks the actor (moreFlags 0x400); the disable itself (+515FC0, 2201151, run
			// at once for a frame copy) asks for the 3D to be dropped as task 0x15 (+C48390, 2229233), which runs inside the
			// drain at +BD7240's start: after +4C18D0 let go of the scene walk's references and before +BD7240 waits for the
			// walk TESAnim queued (+BD5760 -> +4C1A30 on DynamicJobList). Set3D(nullptr, false) (slot 0x88; Actor's +C58D50,
			// 2229568, then +50C8D0, 2201055) detaches and lets go of the root and the actor's parts at once (false: no detach
			// or release task queued), as the engine's own 3D rebuild does (+D27280 calls it the same way); task 0x15 then
			// finds no 3D and returns. The root is still held past the drain (Drop3D::Note above).
			// No walk runs while it detaches. The walk (+4C1A30, 2200155 -> +4E5E70, 2200557: a node's children by index, no
			// reference on them) runs only on DynamicJobList, which only JobListManager::ServingThread (+BD7430, 2227631)
			// starts, inside a serving cycle: wait for its kick event (+0x58), reset its done event (+0x60), run the lists
			// in order (Dynamic eighth, then its callback +BD7240, whose JobList_Wait ends the walk), SetEvent(+0x60). The
			// main thread brackets each cycle inside Main::Update (+C339D0, 2228917): +BD5190 (2227537) sets the state
			// to 1 and the kick, and +BD51C0 (2227538) waits on +0x60 before Main::Update returns; no direct call between
			// the two reaches a window-message pump. Our frame runs from Main::Run's pump (+C314F0, 4484191 -> +C336B0,
			// 2228915), outside Main::Update (one dispatched inside +C3B030 waits: NestedPump), so never inside a cycle.
			// A walk TESAnim (+BD5760, 2227557) queued runs in the next cycle, its root held by +4C1F70 (2200156)
			// until +4C18D0: it finds the tree as this left it. The rig checks it (917.plan, walk-window: no walk
			// begins in our frame, no frame of ours begins or ends between a walk and +BD7240's return).
			if (a_ref->Get3D()) {
				a_ref->Set3D(nullptr, false);
			}
			a_grave.disabledAt = a_now;
		}

		// What is kept for the player's conversation is not seen: its friend has left, or is shown by a new
		// stand-in already, and the two stood side by side for up to a minute. Hidden rather than disabled
		// or moved, which would take the conversation's speaker away; again each frame, since a 3D that is
		// loaded again comes back shown.
		void Hide(RE::TESObjectREFR* a_ref)
		{
			if (const auto root = a_ref->Get3D()) {
				root->SetAppCulled(true);
			}
		}

		// A stand-in in the player's conversation stays (not even disabled) until the conversation ends
		// (see DeferredDelete::Held). Deleting the one speaking to the player left the conversation open
		// for good: no weapons, Pip-Boy or workshop for the host near Codsworth.
		bool HeldForConversation(Grave& a_grave, RE::TESObjectREFR* a_ref, Clock::time_point a_now)
		{
			if (!DeferredDelete::Held(Dialogue::Holds(a_ref), a_now - a_grave.buriedAt)) {
				return false;
			}
			Hide(a_ref);
			if (!a_grave.held) {
				a_grave.held = true;
				++heldForConversation;
				REX::INFO("RemotePlayers: {:08X} is in the player's conversation; it goes when that ends", a_ref->GetFormID());
			}
			return true;
		}

		// A frame waits while the stand-in kept in it is still there (see Grave::wearer), hidden with it.
		bool WaitsForWearer(const Grave& a_grave, RE::TESObjectREFR* a_ref)
		{
			const auto wearer = a_grave.wearer.get();
			if (!wearer || wearer->IsDisabled() || wearer->IsDeleted()) {
				return false;
			}
			Hide(a_ref);
			return true;
		}

		std::uint32_t settleCapped = 0;  // stand-ins disabled at DeferredDelete's cap, the engine not done with their 3D
		std::uint32_t rebuildsIn = 0;    // rebuilds we asked for whose new 3D came
		std::uint32_t goneWithCell = 0;  // graveyard entries the engine unloaded with their cell before we were done with them
		std::uint32_t lostButThere = 0;  // ... whose handle failed with their form still there (gone on by their id: DeferredDelete::WhenLost)
		std::uint32_t lostOther = 0;     // ... whose id another reference had by then (left alone)
		std::uint32_t treeAgain = 0;     // rebuilt 3D that changed again after standing a second (a rebuild in stages)

		// A stand-in's tree as this frame walks it (Drop3D::Nodes, main thread only), with its face node.
		struct WalkedTree
		{
			std::array<std::uintptr_t, Drop3DJournal::NODES> nodes{};
			DeferredDelete::Tree                             tree;

			explicit WalkedTree(RE::TESObjectREFR* a_ref)
			{
				const auto root = a_ref ? a_ref->Get3D() : nullptr;
				if (!root) {
					return;
				}
				bool       capped = false;
				const auto count = Drop3D::Nodes(root, nodes, capped);
				tree.nodes = std::span<const std::uintptr_t>(nodes.data(), count);
				tree.face = reinterpret_cast<std::uintptr_t>(a_ref->GetFaceNodeSkinned());
				tree.capped = capped;
			}
		};

		// A rebuild we asked for came in: how it was seen, its root, how long it took (compare root= on the Drop3D lines).
		void SayRebuildIn(std::uint32_t a_player, RE::TESObjectREFR* a_ref, const DeferredDelete::Root& a_root, Clock::time_point a_now, std::string_view a_where,
			std::string_view a_how)
		{
			++rebuildsIn;
			REX::INFO("RemotePlayers: player {} stand-in {:08X}'s rebuilt 3D came in{} ({}): root={:X}, {} ms after it was asked for", a_player, a_ref->GetFormID(), a_where,
				a_how, a_root.root, a_root.rebuildAt ? std::chrono::duration_cast<std::chrono::milliseconds>(a_now - *a_root.rebuildAt).count() : -1);
		}

		// A stand-in's 3D this frame: its root (DeferredDelete::See), and its tree while a rebuild of ours is on its way or
		// settling (SeeTree: the engine rebuilds part of the tree under the same root). The tree is walked on the main thread
		// only (the flush before a save may run on the load's thread: there the root alone, and the cap). Says the rebuild's
		// coming in, and a rebuilt tree that changed again after it had stood SETTLE (to measure rebuilds in stages). True when a
		// rebuild came in this frame.
		bool See3D(DeferredDelete::Root& a_root, std::uint32_t a_player, RE::TESObjectREFR* a_ref, Clock::time_point a_now, std::string_view a_where)
		{
			const auto root = a_ref->Get3D();
			if (DeferredDelete::See(a_root, reinterpret_cast<std::uintptr_t>(root), a_now)) {
				SayRebuildIn(a_player, a_ref, a_root, a_now, a_where, "a new root");
				return true;
			}
			if (!root || !MainThread::IsMain() || !DeferredDelete::WatchTree(a_root, a_now)) {
				return false;
			}
			const auto       since = a_root.since;
			const WalkedTree walked(a_ref);
			switch (DeferredDelete::SeeTree(a_root, walked.tree, a_now)) {
			case DeferredDelete::TreeSaw::kRebuildIn:
				SayRebuildIn(a_player, a_ref, a_root, a_now, a_where, "its tree and face node built again under the same root");
				return true;
			case DeferredDelete::TreeSaw::kChangedAgain:
				++treeAgain;
				REX::INFO("RemotePlayers: player {} stand-in {:08X}'s rebuilt 3D changed again{} after standing {} ms unchanged ({} nodes; treeAgain={})", a_player,
					a_ref->GetFormID(), a_where, std::chrono::duration_cast<std::chrono::milliseconds>(a_now - since).count(), walked.tree.nodes.size(), treeAgain);
				break;
			case DeferredDelete::TreeSaw::kNothing:
				break;
			}
			return false;
		}

		// Whether the engine is done with the reference's 3D, so it may be disabled now: a stand-in's watched on from when it
		// stood (DeferredDelete::Settled: no rebuild of ours on its way, its root a second unchanged), a light's or frame's by
		// whether its 3D is in (DeferredDelete::Safe). One a stand-in waits for is hidden meanwhile: it is not who they are any
		// more, and a fresh one may stand beside it.
		bool SafeToDisable(Grave& a_grave, RE::TESObjectREFR* a_ref, Clock::time_point a_now)
		{
			const auto root = a_ref->Get3D();
			if (!a_grave.root3D) {
				return DeferredDelete::Safe(root != nullptr, a_now - a_grave.spawnedAt);
			}
			auto& watched = *a_grave.root3D;
			See3D(watched, a_grave.player, a_ref, a_now, " (on its way out)");
			// Its cell gone or going (not one on its way in): its state byte, read as the stand-in range check reads it.
			const auto cell = a_ref->GetParentCell();
			const bool cellLetGo = !cell || StandInRange::LetGo(static_cast<StandInRange::CellState>(std::to_underlying(cell->cellState)));
			switch (DeferredDelete::Settled(watched, cellLetGo, a_grave.spawnedAt, a_grave.buriedAt, a_now)) {
			case DeferredDelete::Settle::kSettled:
				return true;
			case DeferredDelete::Settle::kCapped:
				if (std::exchange(a_grave.capSaid, true)) {
					return true;  // said once (a conversation may still hold it)
				}
				++settleCapped;
				REX::WARN("RemotePlayers: player {} stand-in {:08X} disabled after waiting {} s for the engine to be done with its 3D, which it was not ({}; root={:X}, "
						  "unchanged {} ms){}",
					a_grave.player, a_ref->GetFormID(), std::chrono::duration_cast<std::chrono::seconds>(DeferredDelete::MAX_WAIT).count(),
					!DeferredDelete::RebuildPending(watched, a_now) ? (watched.root == 0 ? "its 3D gone and none back" : "its 3D still changing") :
					watched.treeCapped                              ? "a rebuild we asked for still on its way, its tree past the walk's limit and not watched" :
					watched.countOnly                               ? "a rebuild we asked for still on its way: its tree changed, its face node did not" :
					                                                  "a rebuild we asked for still on its way",
					watched.root, std::chrono::duration_cast<std::chrono::milliseconds>(a_now - watched.since).count(),
					settleCapped == 1 ? "" : std::format(" ({} so far)", settleCapped));
				return true;
			case DeferredDelete::Settle::kWait:
				break;
			}
			Hide(a_ref);
			return false;
		}

		// Disables the reference now if it is safe to, and leaves it to the graveyard to delete. One that has lost its
		// cell already (the cells were cleared under it: a door, a coc, a fast travel) has its record dropped at once
		// (see SaveGuard::ExcludeOurs), and again each frame while it waits (see Update).
		void Bury(Grave a_grave)
		{
			const auto ref = a_grave.actor.get();
			if (!ref) {
				Release(a_grave, nullptr);
				return;
			}
			const auto now = Clock::now();
			a_grave.buriedAt = now;
			a_grave.id = ref->GetFormID();
			a_grave.address = reinterpret_cast<std::uintptr_t>(ref.get());
			if (!ref->GetParentCell()) {
				SaveGuard::ExcludeOurs(ref.get());
			}
			if (SafeToDisable(a_grave, ref.get(), now) && !HeldForConversation(a_grave, ref.get(), now) &&
				!WaitsForWearer(a_grave, ref.get())) {
				Disable(a_grave, ref.get(), now);
			}
			graveyard.push_back(a_grave);
		}

		// A graveyard entry whose handle no longer resolves (DeferredDelete::WhenLost): its id looked up, and the one buried,
		// still there at its address, goes the graveyard's way by that pointer: disabled once SafeToDisable says so (never
		// with a rebuild of ours on its way: the settle is kept), marked for deletion DELETE_AFTER_DISABLE after. Another
		// reference under its id is never touched. True when the entry is done with. a_flush: the flush before a save, which
		// asks only SafeToDisable and keeps each one it keeps out of the save.
		bool Lost(Grave& a_grave, Clock::time_point a_now, bool a_flush)
		{
			const auto               ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_grave.id);
			DeferredDelete::LostLook look;
			look.formThere = ref != nullptr;
			look.sameAddress = ref && reinterpret_cast<std::uintptr_t>(ref) == a_grave.address;
			look.ours = ref && SaveGuard::Placed(ref);
			look.deleted = ref && ref->IsDeleted();
			look.disabled = ref && ref->IsDisabled();
			look.current = ref && std::ranges::any_of(players, [&](const auto& a_entry) {
				const auto& remote = a_entry.second;
				return remote.actor.get().get() == ref || remote.light.get().get() == ref || remote.frame.handle.get().get() == ref ||
				       remote.parkedCopy.handle.get().get() == ref;
			});
			const bool buriedOne = look.formThere && look.sameAddress && look.ours && !look.current;
			if (buriedOne && look.disabled && !look.deleted && !a_grave.disabledAt) {
				a_grave.disabledAt = a_now;  // disabled, not by us: its deletion waits from now, as after ours
			}
			bool safe = false;
			if (buriedOne && !look.deleted && !look.disabled) {
				if (!ref->GetParentCell()) {
					SaveGuard::ExcludeOurs(ref);  // before anything changes it: the change would make a record under no cell
				}
				safe = SafeToDisable(a_grave, ref, a_now) && (a_flush || (!HeldForConversation(a_grave, ref, a_now) && !WaitsForWearer(a_grave, ref)));
			}
			const auto what = DeferredDelete::WhenLost(look, safe, a_grave.disabledAt ? std::optional{ a_now - *a_grave.disabledAt } : std::nullopt);
			const auto tag = a_flush ? "SaveFlush" : "RemotePlayers";
			const auto kind = a_grave.root3D ? "stand-in" : "frame copy or light";
			const auto buried = std::chrono::duration_cast<std::chrono::milliseconds>(a_now - a_grave.buriedAt).count();
			const auto pending = a_grave.root3D && DeferredDelete::RebuildPending(*a_grave.root3D, a_now) ? ", a rebuild we asked for still on its way" : "";
			switch (what) {
			case DeferredDelete::Lost::kGone:
				++goneWithCell;
				REX::INFO("{}: player {}'s {} {:08X} went with its cell before we {} ({} ms after it was buried{}); its form is gone, the engine unloaded it its "
						  "own way, nothing left to do (goneWithCell={})",
					tag, a_grave.player, kind, a_grave.id, a_grave.disabledAt ? "marked it for deletion" : "disabled it", buried, pending, goneWithCell);
				Release(a_grave, nullptr);
				LetGoOfLost(a_grave.id);
				return true;
			case DeferredDelete::Lost::kOther:
				++lostOther;
				REX::INFO("{}: player {}'s {} {:08X} lost its handle {} ms after it was buried; the reference under its id now is another ({}): left alone "
						  "(lostOther={})",
					tag, a_grave.player, kind, a_grave.id, buried,
					look.current      ? "a friend's current stand-in, light or frame copy" :
					!look.sameAddress ? "at another address" :
					                    "not one of ours",
					lostOther);
				Release(a_grave, nullptr);  // the entry's puppet; an id that is ours again keeps its record (it is the other one's now)
				if (!look.ours) {
					// The game's now: off our books, or a later reference of the game's on that base given this id (a frame
					// copy, a light) would pass for ours until the next load.
					SaveGuard::Release(a_grave.id);
				}
				return true;
			case DeferredDelete::Lost::kDeleted:
				++lostButThere;
				REX::INFO("{}: player {}'s {} {:08X} lost its handle {} ms after it was buried, still there and already marked for deletion (lostButThere={})", tag,
					a_grave.player, kind, a_grave.id, buried, lostButThere);
				Release(a_grave, ref);
				LetGoOfLost(a_grave.id);
				return true;
			case DeferredDelete::Lost::kWait:
				if (!std::exchange(a_grave.lostSaid, true)) {
					++lostButThere;
					if (look.disabled) {
						REX::INFO("{}: player {}'s {} {:08X} lost its handle {} ms after it was buried, still there and disabled; kept by its id until it may be "
								  "marked for deletion (lostButThere={})",
							tag, a_grave.player, kind, a_grave.id, buried, lostButThere);
					} else {
						REX::WARN("{}: player {}'s {} {:08X} lost its handle {} ms after it was buried, still there and not disabled; kept by its id until it is safe "
								  "to disable ({}, {}{}; lostButThere={})",
							tag, a_grave.player, kind, a_grave.id, buried, ref->Get3D() ? "its 3D in" : "no 3D", ref->GetParentCell() ? "in a cell" : "no cell", pending,
							lostButThere);
					}
				}
				if (a_flush) {
					SaveGuard::Exclude(ref);
				}
				return false;
			case DeferredDelete::Lost::kDisable:
				if (!std::exchange(a_grave.lostSaid, true)) {
					++lostButThere;
					REX::WARN("{}: player {}'s {} {:08X} lost its handle {} ms after it was buried, still there and not disabled; disabling it now ({}, {}; "
							  "lostButThere={})",
						tag, a_grave.player, kind, a_grave.id, buried, ref->Get3D() ? "its 3D in" : "no 3D", ref->GetParentCell() ? "in a cell" : "no cell", lostButThere);
				}
				Disable(a_grave, ref, a_now);
				if (a_flush) {
					SaveGuard::Exclude(ref);
				}
				return false;
			case DeferredDelete::Lost::kDelete:
				REX::INFO("{}: player {}'s {} {:08X}, its handle lost, marked for deletion by its id", tag, a_grave.player, kind, a_grave.id);
				ref->SetDelete(true);
				if (a_flush) {
					SaveGuard::Exclude(ref);
				} else {
					SaveGuard::ExcludeOurs(ref);  // marking it deleted made a record of the change
				}
				Release(a_grave, ref);
				LetGoOfLost(a_grave.id);  // kept out of saves while its form is there (SaveStrays::LostOnWayOut)
				return true;
			}
			return false;
		}

		// A reference of ours with neither a cell nor a worldspace (see SaveGuard::Anchored): its record is dropped, and it
		// is one to let go of once it has had a moment to attach (one just placed may not be in its cell yet).
		constexpr auto ADRIFT_GRACE = 2s;
		std::uint32_t  adrift = 0;  // lights and frame copies let go of so

		bool Adrift(RE::TESObjectREFR* a_ref, Clock::time_point a_placedAt, Clock::time_point a_now)
		{
			if (!a_ref || a_ref->GetParentCell() || SaveGuard::Anchored(a_ref)) {
				return false;
			}
			SaveGuard::ExcludeOurs(a_ref);
			return a_now - a_placedAt >= ADRIFT_GRACE;
		}

		// Frame copies the engine unloaded with their cell (see HeldCopy): back with it, or forgotten.
		std::uint32_t framesBack = 0;      // held again, back under their id with their cell
		std::uint32_t framesUnloaded = 0;  // let go of, their record dropped (SaveGuard::Forget)

		// What a_held holds, kept true once its handle stops resolving (see HeldCopy::Look): the same copy back under its
		// id is held again, never a second placed beside it; otherwise it is let go of and forgotten, so SaveGuard drops the
		// record the engine keeps of it under its cell, which would bring it back when the cell loads again.
		void Refresh(HeldFrame& a_held, std::uint32_t a_player, std::string_view a_what)
		{
			const auto id = a_held.ids.id;
			switch (SaveGuard::Refresh(a_held.handle, a_held.ids)) {
			case HeldCopy::Lost::kNone:
				break;
			case HeldCopy::Lost::kBack:
				++framesBack;
				REX::INFO("RemotePlayers: player {}'s {} {:08X} came back with its cell; held again, no second one placed", a_player, a_what, id);
				break;
			case HeldCopy::Lost::kForget:
				++framesUnloaded;
				REX::INFO("RemotePlayers: player {}'s {} {:08X} is gone from under us (unloaded with its cell); forgotten, its record dropped", a_player, a_what, id);
				a_held = {};
				break;
			}
		}

		// The first stand-in waits this long for the player's face, instead of being placed and then
		// replaced a moment later when the face arrives.
		constexpr auto FACE_GRACE = 1s;

		// The light form placed at a friend's stand-in while their Pip-Boy light is on (dev: friendlight).
		std::uint32_t friendLightForm = 0x0001ED2D;  // a plain white light, radius 800, in Fallout4.esm
		constexpr float LIGHT_HEIGHT = 110.0f;  // above the feet: about the Pip-Boy
		std::uint32_t   lightsPlaced = 0;
		std::uint32_t   framesPlaced = 0;
		std::uint32_t   framesFollowed = 0;  // frames moved back under their stand-in
		std::uint32_t   leftBehind = 0;      // stand-ins replaced because they were left in another cell
		std::uint32_t   silentHolds = 0;     // silences past STALE_AFTER a stand-in was kept through, frozen (StandInSilence)
		std::uint32_t   silentOutlasted = 0; // ... that ended with their states coming again, the same stand-in still there
		std::uint32_t   silentTakenAway = 0; // stand-ins taken away because their friend was silent past HOLD_LIMIT
		std::uint32_t   foesKept = 0;        // NPCs of ours that fought a stand-in as it went, kept for the next (StandInSilence::Book)
		std::uint32_t   foesTurned = 0;      // ... turned on the next stand-in (TurnFoes)
		std::uint32_t   foesDropped = 0;     // ... dropped (dead, gone, not ours, fighting another, on it already, or FOE_KEEP passed)
		std::uint32_t   downedStandIns = 0;  // stand-ins knocked down here while their friend was up, and stood up again (StandInDown::KnockedDown)
		LogPace::Pace   knockedPace;         // ... their log line
		constexpr float STAND_IN_HEALTH = 10000.0f;  // a stand-in's health (see Spawn)
		LogPace::Pace   essentialPace;       // stand-ins found no longer essential, and made so again (Puppets::KeepEssential)
		std::uint32_t   brokenStandIns = 0;  // stand-ins replaced because something here killed or disabled them (DownRules::StandInBroken)
		std::uint32_t   laidDown = 0;        // stand-ins laid down for their downed friend (DownRules::StandInDown)
		std::uint32_t   stoodUpDown = 0;     // of those, found up again while their friend was still down
		std::uint32_t   wouldNotGetUp = 0;   // stand-ins placed again because they stayed down once their friend was up
		std::uint32_t   spawns = 0;          // stand-ins placed
		std::uint32_t   unseenSaid = 0;      // friends near us with no stand-in for StandInDraw::DRAW_WAIT, said
		std::uint32_t   unseenRebuilds = 0;  // stand-ins near us not shown for that long, asked to build their 3D again
		std::uint32_t   unseenHeld = 0;      // ... whose rebuild waited, as the engine would drop one asked then (StandInDraw::kRebuildHeld)
		std::uint32_t   unseenReplaced = 0;  // ... placed again after that
		std::uint32_t   unseenPlain = 0;     // ... placed again plain after that
		std::uint32_t   unseenKept = 0;      // ... left unseen, no try left
		std::uint32_t   seenAgain = 0;       // ... shown again after any of those
		std::uint32_t   unseenRetried = 0;      // ... left, and a fresh stand-in placed again StandInDraw::RETRY_AFTER after the last try
		std::uint32_t   unseenCapped = 0;       // ... a fresh one due, none: StandInDraw::FRESH_MOST placed in the last hour
		std::uint32_t   unseenMovedOn = 0;      // ... what was tried forgotten as they moved on from where it began
		std::uint32_t   unseenApart = 0;        // ... what was tried forgotten as they moved well apart
		// Stand-ins kept out of the engine's actor fade (StandInFade.h, KeepShown): fades ended the engine's way, and 3D fades set
		// to 1 for a stand-in whose process is not high.
		std::uint32_t   fadesEnded = 0;
		std::uint32_t   fadesRooted = 0;
		std::uint32_t   fadesApplied = 0;  // ... and normal fades at 1 whose 3D stayed faded, applied (Actor::UpdateAlpha), once a spell
		LogPace::Pace   fadeApplyPace;
		// Actor::UpdateAlpha (+CDDEA0, ID 2231254): its vtable slot.
		constexpr std::size_t UPDATE_ALPHA_INDEX = 0xFB;
		LogPace::Pace   fadeEndPace;
		LogPace::Pace   fadeRootPace;
		// AIProcess's end of a fade (+D0B410): fadeAlpha 1, its state normal, then Actor::UpdateAlpha. (AIProcess*, Actor*)
		constexpr REL::ID END_FADE{ 2231944 };
		// The dev's `standindraw`: stand-ins' 3D culled on purpose, once each or every frame (hold), or faded out every frame
		// (fade: what the engine does at a fade spot, 0.29.10's path), to see the steps above on the rig.
		enum class DrawTest { kOff, kHold, kFade };
		DrawTest        drawTest = DrawTest::kOff;
		std::uint32_t   respawnWaits = 0;    // of those left behind, never drawn where they were placed: none placed for a moment
		std::uint32_t   originalsHidden = 0; // our copies of pre-placed frames hidden while a friend wore theirs (once a wear)
		std::uint32_t                         equipmentFixesTotal = 0;
		std::uint32_t                         gearChanges = 0;  // reported changes put on over what a stand-in wore
		std::uint32_t                         loadsTold = 0;    // load events sent again for dressed stand-ins (StandInLoaded.h)
		std::uint32_t                         redraws = 0;      // stand-ins that put their gun away and drew it again for their gear
		std::uint32_t                         calmed = 0;       // stand-ins' fights with us or another stand-in ended (see KeepCalm)
		StandInCalm::Ours                     ours;             // and the combat they left us in (see KeepUsCalm)
		// Frames drawn while a friend was moving, and how many of those ran out of states to blend
		// (the next one was late) and held them still: the interpolation delay is too short if
		// this is more than a few percent.
		std::uint32_t                         movingFrames = 0;
		std::uint32_t                         heldFrames = 0;
		// ... and how many were carried on past the newest state instead, the way the friend went (StateBuffer::EXTRAPOLATE).
		std::uint32_t                         aheadFrames = 0;
		// Frames a stand-in was drawn a body's room away from us instead of at its friend's spot, which was ours (StandInSpace).
		std::uint32_t                         spacedFrames = 0;
		// Times our player was let through a stand-in it pushed at, or one put inside its body, and the frames it was let
		// through one (StandInPass). The let-through can be switched off for a test (dev `standinpass off`).
		std::uint32_t                         passedPushed = 0;
		std::uint32_t                         passedInside = 0;
		std::uint32_t                         passFrames = 0;
		std::atomic<bool>                     passOn{ true };

		// The items we can put on a stand-in here (forms another game has but ours doesn't are skipped).
		// A grenade or mine the owner holds: given to the stand-in (its replayed throw needs one in hand,
		// Equipment::HoldThrowable puts it there) but never counted when checking what the stand-in wears,
		// since an NPC's inventory does not report a throwable as equipped. Counting it made the gear check
		// fail for ever: the stand-in was stripped and dressed again every few seconds, which also threw it
		// out of its power armor frame each time.
		bool Throwable(std::uint32_t a_item)
		{
			const auto weapon = RE::TESForm::GetFormByID<RE::TESObjectWEAP>(a_item);
			if (!weapon) {
				return false;
			}
			const auto type = weapon->weaponData.type.get();
			return type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine;
		}

		// What an item of theirs is, for what the stand-in wears (see ArmorFrames::Wears).
		ArmorFrames::Item KindOf(std::uint32_t a_item)
		{
			const auto form = RE::TESForm::GetFormByID(a_item);
			if (!form) {
				return ArmorFrames::Item::kOther;
			}
			if (form->Is(RE::ENUM_FORM_ID::kWEAP)) {
				return ArmorFrames::Item::kWeapon;
			}
			if (Equipment::IsFrameItem(form)) {
				return ArmorFrames::Item::kFrame;
			}
			return Equipment::IsPowerArmorPiece(form) ? ArmorFrames::Item::kPiece : ArmorFrames::Item::kOther;
		}

		bool PowerArmorPiece(std::uint32_t a_item)
		{
			return KindOf(a_item) == ArmorFrames::Item::kPiece;
		}

		// The items a stand-in dressed so wears (see ArmorFrames::Wears), in their order.
		std::vector<std::uint32_t> Kept(const std::vector<std::uint32_t>& a_items, ArmorFrames::Dress a_dress)
		{
			return ArmorFrames::Kept(a_items, a_dress, KindOf);
		}

		// What a stand-in should wear now, dressed as the engine has it (ArmorFrames::ChooseDress): out of a frame, all the
		// owner has on but the power armor pieces and the frame (their gear list names those while they are in theirs, and
		// the stand-in is not in its own until both are loaded, or ever, should the switch not take); in its frame, their
		// pieces and weapons.
		std::vector<std::uint32_t> Outfit(const RemotePlayer& a_player, ArmorFrames::Dress a_dress)
		{
			return Kept(a_player.gear.items, a_dress);
		}

		std::vector<std::uint32_t> Wearable(const std::vector<std::uint32_t>& a_items)
		{
			std::vector<std::uint32_t> out;
			for (const auto item : a_items) {
				const auto form = RE::TESForm::GetFormByID(item);
				if (form && form->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP) && !Throwable(item)) {
					out.push_back(item);
				}
			}
			return out;
		}

		// A weapon held in the hand: not a grenade or mine (see Throwable), nor one this game does not have.
		bool HandWeapon(std::uint32_t a_item)
		{
			const auto form = RE::TESForm::GetFormByID(a_item);
			return form && form->Is(RE::ENUM_FORM_ID::kWEAP) && !Throwable(a_item);
		}

		std::string NameTag(const RemotePlayer& a_player)
		{
			if (a_player.downed) {
				return Text::Format("party.tag_down", { { "name", a_player.name } });
			}
			if (a_player.health == 0) {
				return Text::Format("party.tag_dead", { { "name", a_player.name } });
			}
			// Rounded to tens so the tag doesn't change with every scratch.
			const int shown = (a_player.health + 9) / 10 * 10;
			auto      tag = shown >= 100 ? a_player.name : Text::Format("party.tag_hurt", { { "name", a_player.name }, { "hp", shown } });
			// In their Pip-Boy or another menu (the icon over them says which kind; MenuIcons).
			if (a_player.menu == Protocol::MenuKind::kPipboy) {
				return Text::Format("party.tag_pipboy", { { "name", tag } });
			}
			if (a_player.menu != Protocol::MenuKind::kNone) {
				return Text::Format("party.tag_menu", { { "name", tag } });
			}
			return tag;
		}

		// The raw pointer outlives the handle's strong reference: in a save's work (SaveGuard::SaveWork, maybe on the save's own
		// thread) it is held until the work ends, so DespawnAll's reads of it never meet it freed.
		RE::Actor* GetActor(const RemotePlayer& a_player)
		{
			const auto ref = SaveGuard::HoldForWork(a_player.actor.get());
			if (!ref || ref->IsDeleted()) {
				return nullptr;
			}
			return ref->As<RE::Actor>();
		}

		std::int32_t LifeState(RE::Actor* a_actor)
		{
			return static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState);
		}

		// Dead (killed despite being essential, e.g. a script's KillEssential), switched off, or down (DownRules::StandInBroken):
		// a down one is stood up again (StandInDown::KnockedDown, in Update), the others are replaced by a fresh one.
		bool IsBroken(RE::Actor* a_actor)
		{
			return DownRules::StandInBroken(LifeState(a_actor), a_actor->IsDead(false), a_actor->IsDisabled());
		}

		// Removes the stand-in's light, once its 3D is in (the same rule as for the stand-in itself).
		void DeleteLight(RemotePlayer& a_player)
		{
			if (const auto light = a_player.light.get()) {
				Bury({ .actor = a_player.light, .spawnedAt = a_player.lightTrack.placedAt });
			}
			a_player.light = {};
		}

		// Where a reference is, as FriendLight::SamePlace compares places.
		FriendLight::Place PlaceOf(RE::TESObjectREFR* a_ref)
		{
			FriendLight::Place place;
			if (const auto cell = a_ref ? a_ref->GetParentCell() : nullptr) {
				place.cell = cell->GetFormID();
				place.interior = cell->IsInterior();
				place.worldspace = !place.interior && cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
			}
			return place;
		}

		// Two references in one place: the same cell, or both outside in the same worldspace (FriendLight::SamePlace).
		std::optional<bool> SamePlace(RE::TESObjectREFR* a_one, RE::TESObjectREFR* a_other)
		{
			return FriendLight::SamePlace(PlaceOf(a_one), PlaceOf(a_other));
		}

		// Keeps a light at the stand-in while their Pip-Boy light is on, and removes it when it goes off. It is remade only
		// when the stand-in went into another place, or its own cell is leaving the loaded area (FriendLight::Frame).
		void UpdateLight(RemotePlayer& a_player, RE::Actor* a_actor, RE::TESObjectCELL* a_cell, Clock::time_point a_now)
		{
			auto light = a_player.light.get();
			FriendLight::Facts facts;
			facts.wanted = a_player.lightOn && a_actor && a_actor->Get3D();
			facts.lit = static_cast<bool>(light);
			if (light) {
				facts.light = PlaceOf(light.get());
				if (const auto lightCell = light->GetParentCell()) {
					facts.lightCell = static_cast<StandInRange::CellState>(std::to_underlying(lightCell->cellState));
				}
			}
			if (a_actor) {
				facts.standIn = PlaceOf(a_actor);
			}
			const auto action = FriendLight::Frame(a_player.lightTrack, facts, a_now);
			if (action == FriendLight::Action::kNone) {
				return;
			}
			if (action == FriendLight::Action::kRemove || action == FriendLight::Action::kReplace) {
				DeleteLight(a_player);
				light = nullptr;
			}
			if (action == FriendLight::Action::kRemove) {
				return;
			}
			RE::NiPoint3 at = a_actor->data.location;
			at.z += LIGHT_HEIGHT;
			if (!light) {
				const auto form = RE::TESForm::GetFormByID<RE::TESObjectLIGH>(friendLightForm);
				if (!form) {
					return;
				}
				RE::NEW_REFR_DATA data;
				data.location = at;
				data.object = form;
				data.interior = a_cell->IsInterior() ? a_cell : nullptr;
				data.world = a_cell->IsInterior() ? nullptr : a_cell->worldSpace;
				data.clearStillLoadingFlag = true;
				const auto handle = EngineRefs::CreateReferenceAtLocation(data);
				light = handle.get().get();
				if (!light) {
					return;
				}
				a_player.light = handle;
				FriendLight::Placed(a_player.lightTrack, a_now);
				++lightsPlaced;
				SaveGuard::Track(light.get());
			}
			light->SetLocationOnReference(at);
			light->Update3DPosition(true);  // the reference's place alone left the light shining where it was made
		}

		// A frame stands clear of another reference (its stand-in, or a frame copy) further than this, or when the two
		// are in different places altogether. A frame given its collision back while the stand-in was still in it
		// shoved the stand-in aside.
		constexpr float FRAME_CLEAR_DISTANCE = 70.0f;

		bool Clear(RE::TESObjectREFR* a_frame, RE::TESObjectREFR* a_other)
		{
			if (!a_other || a_other == a_frame) {
				return true;
			}
			const auto samePlace = SamePlace(a_frame, a_other);
			return !samePlace || !*samePlace || a_frame->data.location.GetDistance(a_other->data.location) > FRAME_CLEAR_DISTANCE;
		}

		// Turns a frame's collision off, or back on. a_off is the 3D whose collision we turned off (only compared): a
		// 3D loaded since comes with its own collision, and is left alone. True when it was turned off just now.
		bool SetCollision(const RE::NiAVObject*& a_off, RE::TESObjectREFR* a_frame, bool a_on)
		{
			const auto root = a_frame ? a_frame->Get3D() : nullptr;
			if (!root) {
				a_off = nullptr;
				return false;
			}
			if (a_on) {
				if (a_off == root) {
					RE::bhkWorld::EnableCollision(root, true, true, true);
				}
				a_off = nullptr;
				return false;
			}
			if (a_off == root) {
				return false;
			}
			RE::bhkWorld::EnableCollision(root, false, true, true);
			a_off = root;
			return true;
		}

		// A frame drawn or not (while it has 3D).
		void SetShown(RE::TESObjectREFR* a_frame, bool a_shown)
		{
			if (const auto root = a_frame ? a_frame->Get3D() : nullptr; root && root->GetAppCulled() == a_shown) {
				root->SetAppCulled(!a_shown);
			}
		}

		// Our own player is in this frame (getting in, or wearing it), or left it last: their own suit, wherever it stands.
		bool OurFrame(RE::TESObjectREFR* a_frame)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return false;
			}
			if (!a_frame) {
				return false;
			}
			const auto middle = player->currentProcess ? player->currentProcess->middleHigh : nullptr;
			const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr;
			// Worn all the way in, only the engine's worn frame names it (FriendFrame::Ours).
			return FriendFrame::Ours({ .seated = occupied && occupied.get() == a_frame, .wearing = Equipment::PowerArmorFrameOf(player).get() == a_frame,
				.lastUsed = player->lastUsedPowerArmor.get().get() == a_frame });
		}

		// Another actor in our game (but a_except, the stand-in the frame is for) is in this frame: getting in (the seat) or
		// all the way in (ExtraPowerArmor's frame: the engine then clears the seat and disables the frame while it is worn).
		// Never a stand-in on its way out (buried, or being deleted): it is still in its frame until the engine lets go of
		// it, and it is no one to leave a frame to. Counted so, a copy it was in, buried with it (ReleaseArmor) and then
		// let go of by what else held it (DeleteParked, DeleteFrame, Discard), was left to the game as someone's: off the
		// books, a load in the second it waited to be deleted kept it, disabled, and the next save wrote it.
		bool FrameInUse(RE::TESObjectREFR* a_frame, const RE::Actor* a_except = nullptr)
		{
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return false;
			}
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (!actor || (a_except && actor.get() == a_except) || OnItsWayOut(actor.get())) {
					continue;
				}
				const auto middle = actor->currentProcess ? actor->currentProcess->middleHigh : nullptr;
				const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr;
				if ((occupied && occupied.get() == a_frame) || Equipment::PowerArmorFrameOf(actor.get()).get() == a_frame) {
					return true;
				}
			}
			return false;
		}

		// Defined with the send-out (SendOutOfFriendsFrames): who is in a copy as it is to go (FriendFrame::ChooseLeave),
		// and a copy let go of while someone is being sent out of it, kept until they are out.
		FriendFrame::Leave LeaveOf(RE::TESObjectREFR* a_frame, const RE::Actor* a_standIn = nullptr);
		void               WaitForSendOut(RE::TESObjectREFR* a_frame, Clock::time_point a_placedAt);
		void               BuryWaitedOut();
		bool               despawning = false;  // DespawnAll is at work: a save or load comes

		// Nobody stands in this frame: no living actor here (our player, a stand-in, a companion, a settler) within
		// FRAME_CLEAR_DISTANCE of it. Its collision given back with someone in it (a hidden frame has none, so anyone can
		// walk into its spot) shoved them aside or shut them in.
		bool NobodyIn(RE::TESObjectREFR* a_frame)
		{
			const auto in = [&](RE::Actor* a_actor) {
				return a_actor && !a_actor->IsDisabled() && !a_actor->IsDead(false) && !Clear(a_frame, a_actor);
			};
			if (in(RE::PlayerCharacter::GetSingleton())) {
				return false;
			}
			if (std::ranges::any_of(players, [&](const auto& a_entry) { return in(GetActor(a_entry.second)); })) {
				return false;
			}
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return true;
			}
			for (const auto* handles : { &lists->highActorHandles, &lists->middleHighActorHandles }) {
				for (const auto& handle : *handles) {
					if (in(handle.get().get())) {
						return false;
					}
				}
			}
			return true;
		}

		// Frames of our world given back (drawn again) whose collision waits until nobody stands in them.
		struct PendingSolid
		{
			RE::ObjectRefHandle   ref;
			const RE::NiAVObject* off = nullptr;  // its 3D whose collision we turned off; only compared
		};
		std::vector<PendingSolid> pendingSolid;

		// A frame's collision back on: now if nobody stands in it, else as soon as nobody does (see UpdatePendingSolid).
		void RestoreCollision(const RE::NiAVObject*& a_off, RE::TESObjectREFR* a_frame)
		{
			if (!a_off) {
				return;
			}
			if (NobodyIn(a_frame)) {
				SetCollision(a_off, a_frame, true);
				return;
			}
			pendingSolid.push_back({ a_frame->GetHandle(), a_off });
			a_off = nullptr;
		}

		void UpdatePendingSolid()
		{
			std::erase_if(pendingSolid, [](PendingSolid& a_pending) {
				const auto ref = a_pending.ref.get();
				if (!ref || ref->IsDeleted() || ref->Get3D() != a_pending.off) {
					return true;  // gone, or a 3D loaded since, which comes with its own collision
				}
				if (!NobodyIn(ref.get())) {
					return false;
				}
				SetCollision(a_pending.off, ref.get(), true);
				return true;
			});
		}

		// A frame of ours hidden again (another friend got into theirs): its collision is ours to keep off again, not
		// to give back. Returns the 3D whose collision is already off, if any.
		const RE::NiAVObject* TakePendingSolid(const RE::TESObjectREFR* a_frame)
		{
			const RE::NiAVObject* off = nullptr;
			std::erase_if(pendingSolid, [&](const PendingSolid& a_pending) {
				if (a_pending.ref.get().get() != a_frame) {
					return false;
				}
				off = a_pending.off;
				return true;
			});
			return off;
		}

		// A frame made in this game goes: the persistence the engine gave it as a stand-in was switched into it is let go
		// first (nothing is done to one no stand-in got into; see Equipment::ReleasePowerArmorFrame), then it is buried.
		// Every frame of ours goes this way, whether or not its stand-in can still be found: the stand-in's own frame is
		// known from the stand-in, and a copy buried after the game had taken the stand-in from under us used to keep its
		// promotion in the persistence manager for the rest of the session.
		// a_wearer: the stand-in kept for the player's conversation while in this frame (see Grave::wearer).
		// Once: one already on its way out (buried with its stand-in, then let go of by what else held it) stays as it is.
		// And on the books again, should it have been let go of to the game meanwhile (SaveGuard::Release): it is ours to
		// delete, so it is kept out of every save until it is gone, and handed to a load that comes first, which frees it.
		void BuryFrame(RE::TESObjectREFR* a_frame, Clock::time_point a_placedAt, RE::ObjectRefHandle a_wearer = {})
		{
			if (OnItsWayOut(a_frame)) {
				return;
			}
			SaveGuard::Track(a_frame);
			Equipment::ReleasePowerArmorFrame(a_frame);
			Bury({ .actor = a_frame->GetHandle(), .spawnedAt = a_placedAt, .wearer = a_wearer });
		}

		// The frame placed for the stand-in is removed once they are out of it a while (or the stand-in is gone).
		// a_standIn is the stand-in the copy was placed for: in it (the engine's, disabled) or standing in it where they
		// got out, it is never someone here who got into it.
		void DeleteFrame(RemotePlayer& a_player, const RE::Actor* a_standIn = nullptr, RE::ObjectRefHandle a_wearer = {})
		{
			Refresh(a_player.frame, a_player.id, "frame copy");  // one the engine unloaded is forgotten, its record dropped
			if (const auto frame = a_player.frame.get()) {
				// Someone here may have got into the friend's frame copy (it stands drawn and solid where they got out):
				// our own player, or anyone else. Then it stays (deleting it would leave them in nothing) and is simply
				// no longer ours to manage. Only when it really is this frame they are in, or our player's last suit: a
				// player in their own armor standing next to a friend's frame copy used to count, and the copy was
				// abandoned under its stand-in. Nothing of ours needs undoing then: a copy can only be got into while it
				// is drawn and solid (a hidden one has no collision to aim at).
				// One a companion is being sent out of stays ours until they are out (WaitForSendOut): buried from under them,
				// it left them in a frame that was gone, and a save then had them wear a frame it did not have.
				switch (LeaveOf(frame.get(), a_standIn)) {
				case FriendFrame::Leave::kRelease:
					REX::INFO("RemotePlayers: someone here is in player {}'s frame copy {:08X}; leaving it", a_player.id, frame->GetFormID());
					SaveGuard::Release(frame->GetFormID());  // theirs now: never kept out of a save, nor noted at a load
					break;
				case FriendFrame::Leave::kWait:
					WaitForSendOut(frame.get(), a_player.framePlacedAt);
					break;
				case FriendFrame::Leave::kBury:
					BuryFrame(frame.get(), a_player.framePlacedAt, a_wearer);
					break;
				}
			}
			a_player.frame = {};
			a_player.frameCollisionOff = nullptr;
		}

		// Our copy of a pre-placed frame a friend wears (see ArmorFrames::ChooseOriginal): not drawn and without
		// collision while they wear theirs, so there is one suit where they see one. Only its 3D is touched, never
		// the reference itself: nothing of it goes into a save.
		constexpr auto ORIGINAL_CHECK_INTERVAL = 1s;  // a frame not loaded yet, not ours to hide, or hidden, is looked at again this often

		// How far the reference stands from a spot a friend's state named; none when it is in another place.
		std::optional<float> DistanceFrom(RE::TESObjectREFR* a_ref, const Spot& a_spot)
		{
			const auto cell = a_ref->GetParentCell();
			if (!cell) {
				return std::nullopt;
			}
			const bool here = cell->IsInterior() ? a_spot.cell == cell->GetFormID() :
			                                       a_spot.cell == 0 && cell->worldSpace && a_spot.worldspace == cell->worldSpace->GetFormID();
			if (!here) {
				return std::nullopt;
			}
			return a_ref->data.location.GetDistance(a_spot.at);
		}

		// How far a reference stands from where it stood before it was first moved in our world (see
		// ArmorFrames::START_TOLERANCE). TESObjectREFR::GetStartingPosition gives the position the engine noted then
		// (ExtraStartingPosition) and leaves the one it is given alone when it noted none.
		constexpr REL::ID GET_STARTING_POSITION{ 2201162 };  // TESObjectREFR::GetStartingPosition(NiPoint3&) (+516FC0)

		float FromStart(RE::TESObjectREFR* a_ref)
		{
			static REL::Relocation<void (*)(RE::TESObjectREFR*, RE::NiPoint3&)> startingPosition{ GET_STARTING_POSITION };
			RE::NiPoint3 start = a_ref->data.location;
			startingPosition(a_ref, start);
			return a_ref->data.location.GetDistance(start);
		}

		// a_parked: looked at for the frame they left parked (how far ours stands from it), not for one they wear.
		ArmorFrames::OriginalFacts OriginalFactsOf(const RemotePlayer& a_player, RE::TESObjectREFR* a_ref, bool a_parked)
		{
			ArmorFrames::OriginalFacts facts;
			facts.found = a_ref && !a_ref->IsDeleted() && !a_ref->IsDisabled();
			if (!facts.found) {
				return facts;
			}
			const auto base = a_ref->GetObjectReference();
			facts.created = a_ref->IsCreated();
			facts.base = base ? base->GetFormID() : 0;
			facts.frame = Equipment::IsPowerArmorFrame(base);
			// A quest of ours holds it: the museum's suit fills the main quest's power armor alias (the objective's
			// target) until that step is done. The same rule as for items (WorldSync): every player keeps their own.
			facts.quest = a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
			facts.loaded = a_ref->Get3D() != nullptr;
			facts.ours = OurFrame(a_ref);
			facts.inUse = !facts.ours && FrameInUse(a_ref);
			facts.fromStart = FromStart(a_ref);
			// Another player's game runs it (FrameShare.h): it stands here where their game has it.
			const auto owner = NpcSync::Owner(a_ref->GetFormID());
			facts.synced = owner != 0 && owner != NpcSync::LocalPlayer();
			if (a_parked) {
				facts.fromSpot = DistanceFrom(a_ref, SpotOf(*a_player.parked));
				return facts;
			}
			facts.moved = a_player.originalMoved;
			facts.away = a_player.originalAway;
			if (a_player.wornAt) {
				facts.fromSpot = DistanceFrom(a_ref, *a_player.wornAt);
			}
			return facts;
		}

		// A frame a friend wears on loan (ArmorFrames::ChooseLentOriginal): our own reference of the spawn their status
		// names, and whether anyone here is in it, our player included.
		ArmorFrames::OriginalFacts LentFactsOf(RE::TESObjectREFR* a_ref)
		{
			ArmorFrames::OriginalFacts facts;
			facts.found = a_ref && !a_ref->IsDeleted() && !a_ref->IsDisabled();
			if (!facts.found) {
				return facts;
			}
			const auto base = a_ref->GetObjectReference();
			facts.created = a_ref->IsCreated();
			facts.base = base ? base->GetFormID() : 0;
			facts.frame = Equipment::IsPowerArmorFrame(base);
			facts.loaded = a_ref->Get3D() != nullptr;
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto middle = player && player->currentProcess ? player->currentProcess->middleHigh : nullptr;
			const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr;
			const bool ourPlayerIn = (occupied && occupied.get() == a_ref) || (player && Equipment::PowerArmorFrameOf(player).get() == a_ref);
			facts.inUse = ourPlayerIn || FrameInUse(a_ref);
			return facts;
		}

		// Another friend wears their own copy of the same pre-placed frame and has ours hidden as well: it stays hidden
		// until the last of them is done with it.
		bool HiddenByAnother(const RemotePlayer& a_player, const RE::TESObjectREFR* a_original)
		{
			return std::ranges::any_of(players, [&](const auto& a_entry) {
				return &a_entry.second != &a_player && a_entry.second.original.get().get() == a_original;
			});
		}

		// Ours drawn again at once, and solid again once nobody stands in it.
		void ShowOriginal(RemotePlayer& a_player)
		{
			if (const auto original = a_player.original.get()) {
				if (HiddenByAnother(a_player, original.get())) {
					REX::INFO("RemotePlayers: our frame {:08X} stays hidden after player {}: another friend wears theirs", original->GetFormID(), a_player.id);
				} else {
					if (const auto root = original->Get3D(); root && root == a_player.originalHidden) {
						root->SetAppCulled(false);
					}
					RestoreCollision(a_player.originalCollisionOff, original.get());
					REX::INFO("RemotePlayers: our frame {:08X}, hidden while player {} wore theirs, is back", original->GetFormID(), a_player.id);
				}
			}
			a_player.original = {};
			a_player.originalHidden = nullptr;
			a_player.originalCollisionOff = nullptr;
		}

		void UpdateOriginal(RemotePlayer& a_player, Clock::time_point a_now)
		{
			const bool worn = a_player.powerArmorOn && a_player.powerArmorFrameRef != 0;
			// Out of it, the frame they left parked can be ours too (ArmorFrames::ChooseParkedOriginal): theirs taken
			// somewhere else, ours still standing where the world placed it.
			const bool parked = !a_player.powerArmorOn && a_player.parked && a_player.parked->ref != 0;
			const auto named = worn ? a_player.powerArmorFrameRef : parked ? a_player.parked->ref : 0;
			// One lent to them (FrameLoans) is named by its spawn id: our own reference of it is the owner's real frame here,
			// or our copy of the spawn (ArmorFrames::ChooseLentOriginal).
			const bool lent = worn && Protocol::IsSpawnRef(named);
			const auto namedHere = lent ? Spawns::LocalOf(named) : named;
			auto       original = a_player.original.get();
			if (original && (original->IsDeleted() || original->IsDisabled())) {
				ShowOriginal(a_player);  // gone from our world meanwhile: nothing left to show
				original = nullptr;
			}
			if (original && original->GetFormID() != namedHere) {
				// They are out of it, and it is not the frame they left parked either. Ours is shown again once the frame
				// copy their stand-in leaves is gone or clear of it (it stands where they got out, often right on ours, for a
				// few seconds: two suits in one spot), and is solid again once nobody stands in it. Not while another friend
				// still has it hidden.
				if (!HiddenByAnother(a_player, original.get()) && !Clear(original.get(), a_player.frame.get().get())) {
					return;
				}
				ShowOriginal(a_player);
				original = nullptr;
			}
			if (namedHere == 0) {
				a_player.originalChoice = -1;
				return;
			}
			if (worn && !lent && a_player.wornAtWanted) {
				return;  // where they got in comes with their next state
			}
			if (parked != a_player.originalParked) {
				a_player.originalParked = parked;
				a_player.originalChoice = -1;  // logged afresh
			}
			// Looked at now and then, hidden or not: a hidden one that has since moved, or that someone here got into, is
			// no longer the suit they wear where they got into it.
			if (a_now >= a_player.originalCheckAt) {
				a_player.originalCheckAt = a_now + ORIGINAL_CHECK_INTERVAL;
				const auto ref = original ? original.get() : SaveGuard::LookUp<RE::TESObjectREFR>(namedHere);
				const auto facts = lent ? LentFactsOf(ref) : OriginalFactsOf(a_player, ref, !worn);
				const auto choice = lent ? ArmorFrames::ChooseLentOriginal(a_player.powerArmorFrame, facts) :
				                   worn ? ArmorFrames::ChooseOriginal(named, a_player.powerArmorFrame, facts) :
				                          ArmorFrames::ChooseParkedOriginal(named, a_player.parked->base, facts);
				if (static_cast<int>(choice) != a_player.originalChoice) {
					a_player.originalChoice = static_cast<int>(choice);
					if (lent) {
						REX::INFO("RemotePlayers: player {} wears frame {:08X} (base {:08X}) on loan, ours {:08X}: {}", a_player.id, named, a_player.powerArmorFrame, namedHere,
							choice == ArmorFrames::Original::kHide      ? "hidden while they wear it" :
							choice == ArmorFrames::Original::kMissing   ? "none here" :
							choice == ArmorFrames::Original::kNotLoaded ? "not loaded" :
							choice == ArmorFrames::Original::kInUse     ? "in use here, left alone" :
							choice == ArmorFrames::Original::kNotFrame  ? "not a power armor frame, left alone" :
							                                              "-");
					} else {
						REX::INFO("RemotePlayers: player {} {} frame {:08X} (base {:08X}); ours{}, {:.0f} units from where they {} and {:.0f} from where it first stood: {}", a_player.id, worn ? "wears" : "left", named,
							worn ? a_player.powerArmorFrame : a_player.parked->base, facts.synced ? " (player " + std::to_string(NpcSync::Owner(named)) + "'s game runs it)" : "", facts.fromSpot.value_or(-1.0f), worn ? "got in" : "left theirs", facts.fromStart,
							choice == ArmorFrames::Original::kHide      ? (worn ? "hidden while they wear theirs" : "hidden while theirs stands parked elsewhere") :
							choice == ArmorFrames::Original::kMissing   ? "none here" :
							choice == ArmorFrames::Original::kNotLoaded ? "not loaded" :
							choice == ArmorFrames::Original::kOurs      ? "our player's own, left alone" :
							choice == ArmorFrames::Original::kInUse     ? "in use here, left alone" :
							choice == ArmorFrames::Original::kNotFrame  ? "not a power armor frame, left alone" :
							choice == ArmorFrames::Original::kQuest     ? "a quest of ours holds it, left alone" :
							choice == ArmorFrames::Original::kElsewhere ? "not where they got in, left alone while they wear theirs" :
							choice == ArmorFrames::Original::kUsed      ? "moved in our world since it was placed (our player's own now), left alone" :
							choice == ArmorFrames::Original::kThere     ? "it stands where they left theirs, and stands for it" :
							                                              "-");
					}
				}
				// A synced one (another game runs it) is moved to where their game has it: looked at again once it is there.
				if (worn && choice == ArmorFrames::Original::kElsewhere && !facts.synced) {
					a_player.originalMoved = true;  // not hidden later in this wear, even should it come back to the spot
				}
				if (original && choice != ArmorFrames::Original::kHide && choice != ArmorFrames::Original::kNotLoaded) {
					if (worn && !lent && !facts.synced) {
						a_player.originalMoved = true;
					}
					ShowOriginal(a_player);
					return;
				}
				if (!original) {
					if (choice != ArmorFrames::Original::kHide) {
						return;
					}
					a_player.original = ref->GetHandle();
					a_player.originalHidden = nullptr;
					// Shown a moment ago for another friend and still waiting to be solid: its collision is still off.
					a_player.originalCollisionOff = TakePendingSolid(ref);
					original = RE::NiPointer<RE::TESObjectREFR>(ref);
					if (!a_player.originalCounted) {
						a_player.originalCounted = true;
						++originalsHidden;
					}
				}
			}
			if (!original) {
				return;
			}
			// Hidden again whenever its 3D comes back (a cell reload brings a new one, drawn and solid).
			const auto root = original->Get3D();
			if (root && root != a_player.originalHidden) {
				root->SetAppCulled(true);
			}
			a_player.originalHidden = root;
			SetCollision(a_player.originalCollisionOff, original.get(), false);
		}

		// Power armor: a friend in a frame is shown in it (see ArmorFrames). A copy of their frame is placed at the stand-in
		// and held under it until both have their 3D, and the stand-in is switched into it; from then the engine has the copy
		// (disabled, kept for the stand-in) until they get out, and their pieces go on (Outfit) once the rebuild of its 3D
		// the switch-in queued has given it the power armor skeleton. Out of it, the stand-in is replaced and a copy is left
		// where they got out (LeaveArmor).
		// A copy further than ArmorFrames::MOVE_LIMIT from its stand-in is placed again rather than moved onto it.
		// A frame copy with collision a few units off shoved the stand-in aside (in a joiner's game it flipped between two
		// spots 18 units apart while the host stood still). The copy is kept right under the stand-in, without collision.
		constexpr float FRAME_FOLLOW_DISTANCE = 1.0f;
		constexpr float FRAME_FOLLOW_TURN = 0.02f;  // radians
		std::atomic<std::uint32_t> framesKeptOut{ 0 };  // times our player was kept out of a copy of a friend's frame (KeepOutOfFrame)
		std::uint32_t   lastKeptOut = 0;   // the frame last kept out of, and when the HUD said so (main thread)
		Clock::time_point lastKeptOutAt{};
		constexpr auto  KEPT_OUT_RETELL = 5s;
		std::uint32_t   switchesIn = 0;    // stand-ins the engine took into their frame copy
		std::uint32_t   switchesOut = 0;   // stand-ins replaced as their friend got out
		std::uint32_t   switchFails = 0;   // switch-ins that did not take
		std::uint32_t   stillStandIns = 0; // of those, stand-ins in their frame placed again for legs that stayed still (ArmorFrames::Switch::kStill)
		std::uint32_t   keptStill = 0;     // stand-ins kept in their frame with still legs, no try left (ArmorFrames::Switch::kKept)
		std::uint32_t   remediesTried = 0; // remedies tried in place on stand-ins in their frame with still legs (ArmorFrames::Switch::kRemedy)
		ArmorFrames::Played played;        // the time the game ran, which the power armor limits go by

		// The frame copy until the stand-in is in it: not drawn (a drawn one trailed it as a second, empty suit), without
		// collision (moved onto the stand-in each time the friend walks or turns, it shoved the stand-in aside while we put
		// it back every frame) and kept right under the stand-in, in whatever cell the copy was placed: the stand-in walks on
		// across cell borders, and a copy left drawn and solid at a border stood there as an empty suit.
		void HoldWornFrame(RemotePlayer& a_player, RE::TESObjectREFR* a_frame, const RE::NiPoint3& a_at, float a_heading)
		{
			if (!a_frame->Get3D()) {
				return;
			}
			SetShown(a_frame, false);
			if (SetCollision(a_player.frameCollisionOff, a_frame, false)) {
				REX::INFO("RemotePlayers: player {}'s frame copy has no collision while it is worn", a_player.id);
			}
			// Headings are compared the short way round: one blended across north can be a full turn off the
			// frame's while facing the same way.
			if (a_frame->data.location.GetDistance(a_at) > FRAME_FOLLOW_DISTANCE || StandInHold::AngleBetween(a_frame->data.angle.z, a_heading) > FRAME_FOLLOW_TURN) {
				a_frame->data.location.x = a_at.x;
				a_frame->data.location.y = a_at.y;
				a_frame->data.location.z = a_at.z;
				a_frame->data.angle = { 0.0f, 0.0f, a_heading };
				a_frame->Update3DPosition(true);
				++framesFollowed;
			}
		}

		// The frame they told they are in, when they are in power armor and it is a frame here (a terminal is furniture too,
		// but never a frame).
		RE::TESFurniture* ToldFrame(const RemotePlayer& a_player)
		{
			const auto base = a_player.powerArmorOn ? RE::TESForm::GetFormByID<RE::TESFurniture>(a_player.powerArmorFrame) : nullptr;
			return Equipment::IsPowerArmorFrame(base) ? base : nullptr;
		}

		// The frame their stand-in goes into while they are in power armor: the one they told, or, theirs none here (named,
		// or none named a while), a frame every game has, so that it is never shown out of their suit for want of one
		// (ArmorFrames::ChooseWornBase). Their frameUnknown is updated each frame (Update) before anything here asks.
		RE::TESFurniture* WornFrame(const RemotePlayer& a_player)
		{
			const auto told = ToldFrame(a_player);
			const auto standIn = RE::TESForm::GetFormByID<RE::TESFurniture>(ArmorFrames::STAND_IN_FRAME);
			switch (ArmorFrames::ChooseWornBase(a_player.powerArmorOn, a_player.powerArmorFrame != 0, told != nullptr, a_player.frameUnknown.Overdue(Clock::now()),
				Equipment::IsPowerArmorFrame(standIn))) {
			case ArmorFrames::WornBase::kTold:
				return told;
			case ArmorFrames::WornBase::kStandIn:
				return standIn;
			case ArmorFrames::WornBase::kNone:
				break;
			}
			return nullptr;
		}

		// Places a copy of a frame in an interior (a_interior) or outside (a_world): for the stand-in to get into, where they
		// got out, or where they left theirs parked.
		RE::ObjectRefHandle PlaceCopy(RE::TESBoundObject* a_base, RE::TESObjectCELL* a_interior, RE::TESWorldSpace* a_world, const RE::NiPoint3& a_at, float a_heading)
		{
			if (!a_base || (!a_interior && !a_world)) {
				return {};
			}
			RE::NEW_REFR_DATA data;
			data.location = a_at;
			data.direction = { 0.0f, 0.0f, a_heading };
			data.object = a_base;
			data.interior = a_interior;
			data.world = a_interior ? nullptr : a_world;
			data.clearStillLoadingFlag = true;
			const auto handle = EngineRefs::CreateReferenceAtLocation(data);
			const auto frame = handle.get();
			if (!frame) {
				return {};
			}
			// Empty. A frame never looked into is filled from its base's container the first time its inventory is read
			// (TESObjectREFR::RemoveAllItems does so itself, then clears it; the engine's switch-in does so too as it moves
			// the frame's items onto the actor), and a pre-placed loot frame's base (the museum's T-45, 0019DED9) carries a
			// whole set of pieces: the copy left where a friend got out rolled a fresh set for whoever here stepped into it,
			// a suit nobody in the session ever had, and the copy the stand-in gets into would have had those pieces moved
			// onto it. The friend's own pieces cannot go into a copy; it stands empty.
			if (Equipment::MayChange(frame.get(), OwnGear::Change::kEmptyFrame)) {
				InventoryStacks::MoveAll(frame.get());  // now: the engine's RemoveAllItems, its list made from the base and cleared
			}
			++framesPlaced;
			SaveGuard::Track(frame.get());
			REX::INFO("RemotePlayers: placed frame copy {}", RefTag::Of(frame.get()));
			return handle;
		}

		// Places a copy of a frame at the stand-in, or where it stood as they got out, in our player's cell (a_cell).
		bool PlaceFrame(RemotePlayer& a_player, RE::TESBoundObject* a_base, RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_at, float a_heading, Clock::time_point a_now, ArmorFrames::PlayTime a_played)
		{
			if (!a_cell) {
				return false;
			}
			const auto handle = PlaceCopy(a_base, a_cell->IsInterior() ? a_cell : nullptr, a_cell->IsInterior() ? nullptr : a_cell->worldSpace, a_at, a_heading);
			if (!handle) {
				return false;
			}
			a_player.frame = handle;
			a_player.framePlacedAt = a_now;
			a_player.framePlacedPlayed = a_played;
			a_player.frameCollisionOff = nullptr;  // a new copy has its own collision
			return true;
		}

		// Into its copy (see ArmorFrames::ChooseSwitch and Equipment::SwitchIntoPowerArmor).
		void SwitchIn(RemotePlayer& a_player, RE::Actor* a_actor, RE::TESObjectREFR* a_frame, ArmorFrames::PlayTime a_now)
		{
			a_player.switchTriedAt = a_now;
			if (Equipment::SwitchIntoPowerArmor(a_actor, a_frame)) {
				// The engine disables it (its 3D, and the collision we turned off with it, go): never drawn or made solid by
				// us again, it goes with the stand-in.
				a_player.frameCollisionOff = nullptr;
				// Their pieces go on once the rebuild of its 3D the switch-in queued has run (see OnArmorSkeleton and Outfit):
				// the 3D it has now is still its own body, which the queued task takes away.
				a_player.switchedAt = a_now;
				a_player.armorSkeleton = nullptr;
				++switchesIn;
				REX::INFO("RemotePlayers: player {} stand-in {:08X} is in its frame copy {:08X}; its power armor skeleton is on its way", a_player.id, a_actor->GetFormID(), a_frame->GetFormID());
				return;
			}
			++a_player.switchTries;
			++switchFails;
			REX::WARN("RemotePlayers: player {} stand-in {:08X} did not get into its frame copy {:08X} (try {} of {}; in power armor={})", a_player.id, a_actor->GetFormID(), a_frame->GetFormID(), a_player.switchTries,
				ArmorFrames::MAX_SWITCH_TRIES, Equipment::InPowerArmor(a_actor));
		}

		// Whether the stand-in may be switched in now, so that the engine's pick of its frame item is theirs (see
		// ArmorFrames::ChoosePick): the item that makes the engine pick their frame item is put on it first, or the clothes
		// it was dressed in are let come on, for at most ArmorFrames::PICK_WAIT.
		bool PickReady(RemotePlayer& a_player, RE::Actor* a_actor, ArmorFrames::PlayTime a_now)
		{
			if (!a_player.pickSince) {
				a_player.pickSince = a_now;
			}
			const auto& items = a_player.gear.items;
			const auto  named = std::ranges::find_if(items, [](std::uint32_t a_item) { return KindOf(a_item) == ArmorFrames::Item::kFrame; });
			const auto  theirs = named != items.end() ? *named : 0;
			const auto  key = theirs ? Equipment::FrameKey(theirs, items) : 0;
			const auto  worn = Equipment::Read(a_actor);
			const auto  pick = Equipment::FramePick(a_actor);
			// What it was dressed in, as an NPC's inventory shows it (Wearable), sorted as Read gives it.
			auto dressedIn = Wearable(Kept(a_player.gear.worn, ArmorFrames::Dress::kClothes));
			std::ranges::sort(dressedIn);
			ArmorFrames::PickFacts facts{
				.named = theirs != 0,
				.picksTheirs = theirs != 0 && pick == theirs,
				.key = key != 0,
				.keyOn = key != 0 && std::ranges::binary_search(worn, key),
				.dressed = a_player.gear.dressed && std::ranges::includes(worn, dressedIn),
				.waited = a_now - *a_player.pickSince,
			};
			if (a_player.keyPutAt) {
				facts.sincePut = a_now - *a_player.keyPutAt;
			}
			const auto choice = ArmorFrames::ChoosePick(facts);
			// Logged once a choice for each stand-in in a wear (a wait is not logged).
			if (static_cast<int>(choice) != a_player.pickLogged && choice != ArmorFrames::Pick::kWait) {
				a_player.pickLogged = static_cast<int>(choice);
				const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(facts.waited).count();
				if (choice == ArmorFrames::Pick::kPutOn) {
					REX::INFO("RemotePlayers: player {} stand-in {:08X} is given {:08X} so that the engine picks their frame item {:08X}, not {:08X}", a_player.id, a_actor->GetFormID(), key, theirs, pick);
				} else {
					REX::INFO("RemotePlayers: player {} stand-in {:08X} goes in after {} ms; the engine picks frame item {:08X}, theirs is {:08X}{}", a_player.id, a_actor->GetFormID(), waited, pick, theirs,
						!facts.named ? (facts.dressed ? " (not told yet; in the clothes they got in with)" : " (not told yet; its clothes not on yet)") : choice == ArmorFrames::Pick::kGiveUp ? " (not theirs)" : "");
				}
			}
			switch (choice) {
			case ArmorFrames::Pick::kPutOn:
				Equipment::PutOnForPick(a_actor, key);
				a_player.keyPutAt = a_now;
				return false;
			case ArmorFrames::Pick::kWait:
				return false;
			case ArmorFrames::Pick::kSwitch:
			case ArmorFrames::Pick::kGiveUp:
				break;
			}
			return true;
		}

		// Whether the stand-in's 3D is built on the power armor skeleton (Equipment::HasPowerArmorSkeleton): the rebuild
		// the switch-in queued has run. Looked for once per 3D, and logged as it comes.
		bool OnArmorSkeleton(RemotePlayer& a_player, RE::Actor* a_actor, ArmorFrames::PlayTime a_now)
		{
			const auto root = a_actor->Get3D();
			if (!root) {
				return false;
			}
			if (root == a_player.armorSkeleton) {
				return true;
			}
			if (!Equipment::HasPowerArmorSkeleton(a_actor)) {
				return false;
			}
			a_player.armorSkeleton = root;
			// The rebuilt 3D carries a fresh animation graph, in its base state whatever the old one was told.
			Puppets::GraphRebuilt(a_actor);
			REX::INFO("RemotePlayers: player {} stand-in {:08X} has its power armor skeleton, {} ms after the switch-in; their pieces go on ({})", a_player.id, a_actor->GetFormID(),
				std::chrono::duration_cast<std::chrono::milliseconds>(a_now - a_player.switchedAt).count(), Puppets::DescribeGraphSetUp(a_actor));
			return true;
		}

		// What the switch-in and the dress go by, before the copy is looked at (see UpdatePowerArmor for the rest). The
		// dress settles by the clock (StandInGear keeps its times so): a menu between a dress and the switch-in only
		// lengthens the wait.
		ArmorFrames::SwitchFacts SwitchFactsOf(RemotePlayer& a_player, RE::Actor* a_actor, Clock::time_point a_now, ArmorFrames::PlayTime a_played)
		{
			const bool in = Equipment::InPowerArmor(a_actor);
			return {
				.worn = WornFrame(a_player) != nullptr,
				.in = in,
				.rebuilt = in && OnArmorSkeleton(a_player, a_actor, a_played),
				.still = a_player.stride.Still(),
				.sinceIn = a_played - a_player.switchedAt,
				.sinceDressed = a_player.gear.wornAt == Clock::time_point{} ? ArmorFrames::Duration::max() : ArmorFrames::Duration{ a_now - a_player.gear.wornAt },
				.tries = a_player.switchTries,
				.sinceTried = a_played - a_player.switchTriedAt,
				.remedies = a_player.remedies,
			};
		}

		// Whether the stand-in's legs move in its frame while they walk in our sight (ArmorFrames::Stride): looked at only
		// while the engine has it in its frame on the power armor skeleton.
		void UpdateStride(RemotePlayer& a_player, RE::Actor* a_actor, const Protocol::PlayerState& a_state, const RE::Actor* a_us, ArmorFrames::PlayTime a_now)
		{
			std::optional<ArmorFrames::LegPose> pose;
			if (Equipment::InPowerArmor(a_actor) && OnArmorSkeleton(a_player, a_actor, a_now)) {
				ArmorFrames::LegPose leg;
				if (Equipment::LegRotation(a_actor, leg.m)) {
					pose = leg;
				}
			}
			const auto& at = a_actor->data.location;
			const bool  seen = a_us && ArmorFrames::InSight(at.x - a_us->data.location.x, at.y - a_us->data.location.y, a_us->data.angle.z);
			// Riding (a vertibird), its legs are still however fast its friend goes (StandInRide.h): no walk is missed.
			const bool  walks = seen && ArmorFrames::Walks(a_state.moveMode, a_state.flags, a_state.speed) && !Dialogue::Holds(a_actor) && !a_player.downed && !a_player.ride &&
			                    Clock::now() >= a_player.ownUpdateUntil;
			a_player.stride.Update(a_actor->Get3D(), pose, walks, a_now);
		}

		void UpdatePowerArmor(RemotePlayer& a_player, RE::Actor* a_actor, RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_at, float a_heading, Clock::time_point a_now, ArmorFrames::PlayTime a_played)
		{
			if (!a_actor) {
				return;
			}
			const auto base = WornFrame(a_player);
			const bool worn = base != nullptr;
			if (worn != a_player.inPowerArmor) {
				a_player.inPowerArmor = worn;
				if (!worn) {
					a_player.frameActionAt = a_played;  // the copy stands where they got out a while
				}
				REX::INFO("RemotePlayers: player {} is {} power armor (frame {:08X}{})", a_player.id, worn ? "in" : "out of", a_player.powerArmorFrame,
					worn && base->GetFormID() != a_player.powerArmorFrame ? std::format(", unknown here: a copy of {:08X} stands in", base->GetFormID()) : std::string{});
			}

			const bool has3D = a_actor->Get3D() != nullptr;
			const bool in = Equipment::InPowerArmor(a_actor);
			auto       frame = a_player.frame.get();
			ArmorFrames::CopyFacts facts;
			facts.worn = worn;
			facts.exists = frame != nullptr;
			if (frame) {
				facts.engaged = in && Equipment::PowerArmorFrameOf(a_actor).get() == frame.get();
				facts.occupied = OurFrame(frame.get()) || FrameInUse(frame.get(), a_actor);
				facts.loaded = frame->Get3D() != nullptr;
				facts.samePlace = SamePlace(frame.get(), a_actor);
				facts.distance = frame->data.location.GetDistance(a_actor->data.location);
				facts.sincePlaced = a_played - a_player.framePlacedPlayed;
				facts.sinceOut = a_played - a_player.frameActionAt;
				facts.sameBase = frame->GetObjectReference() == base;
			}
			auto copy = ArmorFrames::ChooseCopy(facts);
			if (frame && BeingSentOut(frame.get())) {
				copy = ArmorFrames::Copy::kNone;  // a companion ordered into it is on its way out (SendOutOfFriendsFrames): left as it is
			}
			switch (copy) {
			case ArmorFrames::Copy::kNone:
				break;
			case ArmorFrames::Copy::kPlace:
				// Once the stand-in is drawn: one whose 3D never comes needs none.
				if (has3D) {
					PlaceFrame(a_player, base, a_cell, a_actor->data.location, a_actor->data.angle.z, a_now, a_played);
				}
				break;
			case ArmorFrames::Copy::kHold:
				HoldWornFrame(a_player, frame.get(), a_at, a_heading);
				break;
			case ArmorFrames::Copy::kReplace:
				{
					const auto frameCell = frame->GetParentCell();
					const auto actorCell = a_actor->GetParentCell();
					REX::INFO("RemotePlayers: player {}'s frame copy (cell {:08X}, 3d={}) is {:.0f} units from the stand-in in {:08X}, placed {} ms ago: placing it again", a_player.id, frameCell ? frameCell->GetFormID() : 0, facts.loaded, facts.distance,
						actorCell ? actorCell->GetFormID() : 0, std::chrono::duration_cast<std::chrono::milliseconds>(facts.sincePlaced).count());
					DeleteFrame(a_player, a_actor);
				}
				break;
			case ArmorFrames::Copy::kShow:
				// Where they got out: drawn, and solid only while nobody stands in it (the stand-in that took their place
				// stands right there at first).
				SetShown(frame.get(), true);
				SetCollision(a_player.frameCollisionOff, frame.get(), NobodyIn(frame.get()));
				break;
			case ArmorFrames::Copy::kDelete:
				DeleteFrame(a_player, a_actor);
				break;
			case ArmorFrames::Copy::kAbandon:
				// Someone here got into it while it stood where they got out: theirs now (see DeleteFrame).
				REX::INFO("RemotePlayers: someone here got into player {}'s frame copy {:08X}; it is theirs now", a_player.id, frame->GetFormID());
				SaveGuard::Release(frame->GetFormID());
				a_player.frame = {};
				a_player.frameCollisionOff = nullptr;
				break;
			}

			const auto process = a_actor->currentProcess;
			auto       switchFacts = SwitchFactsOf(a_player, a_actor, a_now, a_played);
			// Not while it lies down for its downed friend (DownRules::StandInDown): it is switched in once it is up.
			switchFacts.ready = has3D && process && process->processLevel <= 1 && !a_actor->IsDead(false) && !a_player.standInDown.Laid() && Equipment::ReadyForItems(a_actor, "power armor switch-in");
			switchFacts.held = copy == ArmorFrames::Copy::kHold;
			switch (ArmorFrames::ChooseSwitch(switchFacts)) {
			case ArmorFrames::Switch::kIn:
				if (PickReady(a_player, a_actor, a_played)) {
					SwitchIn(a_player, a_actor, frame.get(), a_played);
				}
				break;
			case ArmorFrames::Switch::kGaveUp:
				if (!a_player.switchGaveUp) {
					a_player.switchGaveUp = true;
					REX::WARN("RemotePlayers: player {} stand-in {:08X} never got into its frame copy; shown out of power armor, the copy hidden under it", a_player.id, a_actor->GetFormID());
				}
				break;
			case ArmorFrames::Switch::kNone:
			case ArmorFrames::Switch::kOut:    // replaced before this (see LeaveArmor)
			case ArmorFrames::Switch::kStuck:  // replaced before this too (see Update)
			case ArmorFrames::Switch::kStill:  // and so is this one
			case ArmorFrames::Switch::kKept:   // kept as it is (see Update)
			case ArmorFrames::Switch::kRemedy: // tried in place (see Update)
				break;
			}
		}

		// The room a body takes on the ground between our player and this friend's stand-in: wider when either of us is in
		// power armor (StandInSpace).
		float ClearOf(const RemotePlayer& a_player, const RE::Actor* a_us)
		{
			return a_player.inPowerArmor || Equipment::InPowerArmor(a_us) ? StandInSpace::CLEAR_ARMOR : StandInSpace::CLEAR;
		}

		// Where a friend's stand-in is put this frame: their spot, or a body's room out from us when that is ours
		// (StandInSpace), wider when either of us is in power armor. Counted for net status while it is moved.
		RE::NiPoint3 SpotOf(RemotePlayer& a_player, const Protocol::PlayerState& a_state, const RE::Actor* a_us)
		{
			const RE::NiPoint3 at{ a_state.x, a_state.y, a_state.z };
			if (!a_us) {
				return at;
			}
			const auto& us = a_us->data.location;
			const auto  spot = StandInSpace::Place(a_player.away, { at.x, at.y, at.z }, a_state.heading, { us.x, us.y, us.z }, a_us->data.angle.z, ClearOf(a_player, a_us));
			if (spot.x == at.x && spot.y == at.y) {
				return at;
			}
			++spacedFrames;
			return { spot.x, spot.y, spot.z };
		}

		// The character controller's flag that lets other characters through it (Downed.cpp's CONTROLLER_BLEEDOUT: the
		// engine's essential-down start sets it and its end takes it off, and its collision filter reads it, which is how a
		// player walks through a downed companion).
		constexpr std::uint32_t CONTROLLER_LETS_THROUGH = 1u << 27;

		RE::bhkCharacterController* ControllerOf(RE::Actor* a_actor)
		{
			const auto process = a_actor->currentProcess;
			return process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
		}

		// Our player walks through a friend's stand-in it has pushed at for a while, or that is put inside its body
		// (StandInPass): the engine's own way, that flag on the stand-in's character controller. Taken off again once we
		// are clear of it. a_actor: the stand-in (none: only our side is kept); a_spot: where it is being put this frame.
		void Pass(RemotePlayer& a_player, RE::Actor* a_actor, RE::PlayerCharacter* a_us, const RE::NiPoint3& a_spot, Clock::time_point a_now)
		{
			const auto controller = a_actor ? ControllerOf(a_actor) : nullptr;
			if (controller != a_player.passController) {
				a_player.passController = controller;  // a new one (a new 3D, its frame copy): nothing of ours on it
				a_player.passOurs = false;
			}
			bool through = false;
			if (a_us && passOn.load(std::memory_order_relaxed)) {
				const auto& us = a_us->data.location;
				// The nearer us of where it stands and where it is put this frame: either can be in our body.
				const auto& stands = a_actor ? a_actor->data.location : a_spot;
				const auto  drawn = stands.GetSquaredDistance(us) < a_spot.GetSquaredDistance(us) ? stands : a_spot;
				// The movement input the game reads from our player: none while its controls are blocked.
				const auto  controls = RE::PlayerControls::GetSingleton();
				const auto  input = controls && !controls->blockPlayerInput ? controls->data.moveInputVec : RE::NiPoint2{};
				through = StandInPass::Frame(a_player.pass, { drawn.x, drawn.y, drawn.z },
					{ .at = { us.x, us.y, us.z }, .heading = a_us->data.angle.z, .inputX = input.x, .inputY = input.y }, ClearOf(a_player, a_us), a_now);
				if (a_player.pass.began && a_player.pass.why == StandInPass::Why::kInside) {
					++passedInside;
					REX::INFO("RemotePlayers: player {}'s stand-in was put inside our player's body, {:.0f} units from our feet: our player is let through it, not pushed out ({} so far)", a_player.id,
						std::hypot(drawn.x - us.x, drawn.y - us.y), passedInside);
				} else if (a_player.pass.began) {
					++passedPushed;
					REX::INFO("RemotePlayers: our player pushed at player {}'s stand-in for {} ms: let through it ({} so far)", a_player.id,
						std::chrono::duration_cast<std::chrono::milliseconds>(StandInPass::Pushed(a_player.pass, a_now)).count(), passedPushed);
				} else if (a_player.pass.ended) {
					REX::INFO("RemotePlayers: player {}'s stand-in is solid to our player again", a_player.id);
				}
			} else if (a_player.pass.through) {
				StandInPass::Reset(a_player.pass);
				REX::INFO("RemotePlayers: player {}'s stand-in is solid to our player again ({})", a_player.id, a_us ? "let-through switched off" : "no player of ours");
			}
			passFrames += through;
			if (!controller) {
				return;
			}
			const bool has = (controller->flags & CONTROLLER_LETS_THROUGH) != 0;
			if (!has) {
				a_player.passOurs = false;  // taken off (the end of a down of its own): nothing of ours on it now
			}
			const bool down = a_actor->IsDead(false) || a_player.standInDown.Laid() || a_player.downed;
			switch (StandInPass::FlagDo(through, has, a_player.passOurs, down)) {
			case StandInPass::Flag::kSet:
				controller->flags |= CONTROLLER_LETS_THROUGH;
				a_player.passOurs = true;
				break;
			case StandInPass::Flag::kClear:
				controller->flags &= ~CONTROLLER_LETS_THROUGH;
				a_player.passOurs = false;
				break;
			case StandInPass::Flag::kLeave:
				break;
			}
		}

		// While the friend stands still, their stand-in should be found each frame where it was put the frame
		// before; when it isn't, something in the engine moves it. Counted for net status, and logged now and
		// then with what may be holding it, such as its power armor frame copy.
		constexpr auto HOLD_LOG_INTERVAL = 10s;
		void CheckHold(RemotePlayer& a_player, RE::Actor* a_actor, const RE::NiPoint3& a_target, float a_speed, Clock::time_point a_now)
		{
			const auto last = a_player.lastTarget;
			a_player.lastTarget = a_target;
			if (!last || !a_actor->Get3D()) {
				return;
			}
			const auto& at = a_actor->data.location;
			const float moved = std::hypot(a_target.x - last->x, a_target.y - last->y);
			const float off = std::hypot(at.x - last->x, at.y - last->y);
			if (!a_player.hold.Add(moved, a_speed, off) || a_now - a_player.holdLoggedAt < HOLD_LOG_INTERVAL) {
				return;
			}
			a_player.holdLoggedAt = a_now;
			const auto frame = a_player.frame.get();
			// The copy it wears stays (disabled) where it got in, while the stand-in walks off in it: that distance says
			// nothing of what holds it.
			const bool worn = frame && Equipment::PowerArmorFrameOf(a_actor).get() == frame.get();
			REX::INFO("RemotePlayers: player {} stand-in stood {:.1f} units from where it was put ({:.0f},{:.0f}), at ({:.0f},{:.0f}); in power armor={}, frame copy{} {:.1f} units away; {} of {} still frames so", a_player.id, off, last->x, last->y, at.x, at.y,
				a_player.inPowerArmor, worn ? " (worn, left where it got in)" : "", frame ? frame->data.location.GetDistance(at) : -1.0f, a_player.hold.off, a_player.hold.frames);
		}

		// Furniture a friend uses (StandInSeat.h): their stand-in in the same chair, bed, workbench or terminal.
		std::uint32_t seatsEntered = 0;  // stand-ins the engine put in their friend's furniture
		std::uint32_t seatsMissed = 0;   // ... and left beside it: the ways in did not take, or no such furniture here
		std::uint32_t seatsLeft = 0;     // stood up out of it as their friend got up
		constexpr auto SEAT_LOOK_INTERVAL = 1s;  // none found: looked for again this often (its 3D may still be coming)

		void ForgetSeat(RemotePlayer& a_player)
		{
			a_player.seatRef = {};
			a_player.seatLookAt = {};
			a_player.seatLooks = 0;
			a_player.seatTries = 0;
			a_player.seatTryLogged = 0;
			a_player.seatLogged = false;
		}

		// The stand-in can be sent into furniture: its 3D is in and it has the AI process furniture use works on
		// (Puppets::FurnitureOf reads the seat from it), and has had both StandInSeat::READY_AFTER of play.
		bool SeatReady(RemotePlayer& a_player, RE::Actor* a_actor, ArmorFrames::PlayTime a_played)
		{
			const auto process = a_actor->currentProcess;
			if (!a_actor->Get3D() || !process || !process->middleHigh || a_actor->IsDisabled()) {
				a_player.seatReadySince.reset();
				return false;
			}
			if (!a_player.seatReadySince) {
				a_player.seatReadySince = a_played;
			}
			return a_played - *a_player.seatReadySince >= StandInSeat::READY_AFTER;
		}

		bool IsSeatBase(const RE::TESBoundObject* a_base)
		{
			// A plain seat or bed only, whatever a friend's game names: never a terminal, a workbench or a station (see
			// StandInSeat.h), and never a power armor frame, which is furniture of the same kind: a stand-in put into one
			// would hold its marker (TESFurniture::Activate turns our player away without a word while another actor uses
			// it) and be switched into the armor by the engine. Their status names none (StandInSeat::Tell); one named by
			// an older or another game's build is refused here, where the stand-in is sent in.
			const auto type = a_base ? a_base->GetFormType() : RE::ENUM_FORM_ID::kNONE;
			return type == RE::ENUM_FORM_ID::kFURN && static_cast<const RE::TESFurniture*>(a_base)->wbData.type == RE::WorkbenchData::Type::kNone && !Equipment::IsPowerArmorFrame(a_base);
		}

		// Furniture the stand-in can be put in: enabled, its 3D in, and where the stand-in is.
		bool UsableSeat(RE::TESObjectREFR* a_ref, const RE::Actor* a_actor)
		{
			if (!a_ref || a_ref->IsDisabled() || a_ref->IsDeleted() || !a_ref->Get3D() || !IsSeatBase(a_ref->GetObjectReference())) {
				return false;
			}
			const auto cell = a_ref->GetParentCell();
			const auto ourCell = a_actor->GetParentCell();
			if (!cell || !ourCell) {
				return false;
			}
			return ourCell->IsInterior() ? cell == ourCell : !cell->IsInterior() && cell->worldSpace == ourCell->worldSpace;
		}

		// Our copy of the furniture their status names (StandInSeat::Pick), kept once found.
		RE::NiPointer<RE::TESObjectREFR> FindSeat(RemotePlayer& a_player, const RE::Actor* a_actor, Clock::time_point a_now)
		{
			const auto& seat = *a_player.seat;
			if (const auto kept = a_player.seatRef.get()) {
				const auto base = kept->GetObjectReference();
				if (base && base->GetFormID() == seat.base && UsableSeat(kept.get(), a_actor)) {
					return kept;
				}
			}
			a_player.seatRef = {};
			if (a_now < a_player.seatLookAt) {
				return {};
			}
			a_player.seatLookAt = a_now + SEAT_LOOK_INTERVAL;
			std::vector<StandInSeat::Candidate> candidates;
			const auto add = [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref->GetObjectReference();
				const auto& at = a_ref->data.location;
				candidates.push_back({ .id = a_ref->GetFormID(), .base = base ? base->GetFormID() : 0, .x = at.x, .y = at.y, .z = at.z, .usable = UsableSeat(a_ref, a_actor) });
			};
			if (seat.ref != 0) {
				if (const auto named = SaveGuard::LookUp<RE::TESObjectREFR>(seat.ref)) {
					add(named);
				}
			}
			if (const auto tes = RE::TES::GetSingleton()) {
				tes->ForEachReferenceInRange(RE::NiPoint3{ seat.x, seat.y, seat.z }, StandInSeat::MATCH_RADIUS, [&](RE::TESObjectREFR* a_ref) {
					const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
					if (base && base->GetFormID() == seat.base && a_ref->GetFormID() != seat.ref) {
						add(a_ref);
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
			}
			const auto picked = StandInSeat::Pick(seat, candidates);
			const auto ref = picked ? SaveGuard::LookUp<RE::TESObjectREFR>(*picked) : nullptr;
			if (!ref) {
				++a_player.seatLooks;
				return {};
			}
			a_player.seatRef = ref->GetHandle();
			return RE::NiPointer<RE::TESObjectREFR>{ ref };
		}

		// The furniture classes a base carries (its FurnitureClass* keywords: Relaxation, Work, ...), for the log.
		std::string FurnitureClasses(const RE::TESBoundObject* a_base)
		{
			std::string out;
			const auto  keywords = a_base ? a_base->As<RE::BGSKeywordForm>() : nullptr;
			if (!keywords) {
				return "no keywords";
			}
			constexpr std::string_view PREFIX = "FurnitureClass";
			for (std::uint32_t i = 0; i < keywords->GetNumKeywords(); ++i) {
				const auto keyword = keywords->GetKeywordAt(i).value_or(nullptr);
				const std::string_view name = keyword && keyword->formEditorID.c_str() ? keyword->formEditorID.c_str() : "";
				if (name.starts_with(PREFIX)) {
					out += std::format("{}{}", out.empty() ? "" : "/", name.substr(PREFIX.size()));
				}
			}
			return out.empty() ? "no furniture class" : "class " + out;
		}

		// Puts the stand-in in the furniture their status names, holds it there, and stands it up as they get up
		// (StandInSeat::Choose). True while it is held: in it, on its way in, or left beside it. a_spot: where their states
		// put it.
		bool UpdateSeat(RemotePlayer& a_player, RE::Actor* a_actor, const RE::NiPoint3& a_spot, Clock::time_point a_now, ArmorFrames::PlayTime a_played)
		{
			// A new stand-in is tried afresh.
			if (a_player.seatActor != a_actor->GetFormID()) {
				a_player.seatActor = a_actor->GetFormID();
				a_player.seatTries = 0;
				a_player.seatTryLogged = 0;
				a_player.seatHeld = false;
				a_player.seatLogged = false;
				a_player.seatReadySince.reset();
			}
			const auto in = Puppets::FurnitureOf(a_actor);
			const bool refused = a_player.seat && StandInSeat::NeverSeats(a_player.seat->base);  // a memory's lounger: not looked for
			const auto target = a_player.seat && !refused ? FindSeat(a_player, a_actor, a_now) : RE::NiPointer<RE::TESObjectREFR>{};
			StandInSeat::Facts facts;
			facts.wanted = a_player.seat.has_value();
			facts.refused = refused;
			facts.found = static_cast<bool>(target);
			if (a_player.seat) {
				const auto at = target ? target->data.location : RE::NiPoint3{ a_player.seat->x, a_player.seat->y, a_player.seat->z };
				facts.near = a_spot.GetDistance(at) <= StandInSeat::NEAR;
			}
			facts.ready = SeatReady(a_player, a_actor, a_played);
			facts.inArmor = Equipment::InPowerArmor(a_actor);
			facts.inTarget = in && target && in.get() == target.get();
			facts.inOther = in && !facts.inTarget && !in->As<RE::Actor>();
			facts.tries = a_player.seatTries;
			facts.sinceTried = a_played - a_player.seatTriedAt;

			// Each try that did not get it in, ENTRY_WAIT on: where the engine's entry stopped, and the furniture's class
			// (every base that ever took a stand-in is relaxation furniture; work furniture never has).
			if (StandInSeat::ProgressDue(facts, a_player.seatTryLogged)) {
				a_player.seatTryLogged = facts.tries;
				const auto sit = static_cast<std::int32_t>(a_actor->DoGetSitSleepState());
				const auto base = target->GetObjectReference();
				REX::INFO("RemotePlayers: player {} stand-in {:08X} is not in furniture {:08X} (base {:08X}, {}) {:.1f} s after try {} of {} by {}: sit state {}, {}{}", a_player.id,
					a_actor->GetFormID(), target->GetFormID(), base ? base->GetFormID() : 0, FurnitureClasses(base), std::chrono::duration<float>(facts.sinceTried).count(), facts.tries,
					StandInSeat::MAX_TRIES, StandInSeat::SnapNext(facts.tries - 1) ? "SnapIntoInteraction" : "activation", sit, StandInSeat::EntryStopped(sit),
					in ? std::format(" (in {:08X})", in->GetFormID()) : std::string{});
			}

			switch (StandInSeat::Choose(facts)) {
			case StandInSeat::Act::kFollow:
				if (a_player.seatHeld) {
					Puppets::Hold(a_actor, false);
					a_player.seatHeld = false;
				}
				return false;
			case StandInSeat::Act::kStand:
				Puppets::StandUp(a_actor);
				a_player.seatHeld = false;
				++seatsLeft;
				REX::INFO("RemotePlayers: player {} {}; stand-in {:08X} stood up out of furniture {:08X}", a_player.id, facts.wanted ? "uses other furniture" : "got up", a_actor->GetFormID(), in ? in->GetFormID() : 0);
				return false;
			case StandInSeat::Act::kEnter:
				{
					const auto way = StandInSeat::SnapNext(a_player.seatTries) ? Puppets::Entry::kSnap : Puppets::Entry::kActivate;
					++a_player.seatTries;
					a_player.seatTriedAt = a_played;
					const bool asked = Puppets::Enter(a_actor, target.get(), way);
					Puppets::Hold(a_actor, true);
					a_player.seatHeld = true;
					const auto base = target->GetObjectReference();
					REX::INFO("RemotePlayers: player {} uses furniture {:08X} (base {:08X}, theirs {:08X}); stand-in {:08X} sent in by {} (try {} of {}{})", a_player.id, target->GetFormID(), base ? base->GetFormID() : 0,
						a_player.seat->ref, a_actor->GetFormID(), way == Puppets::Entry::kSnap ? "SnapIntoInteraction" : "activation", a_player.seatTries, StandInSeat::MAX_TRIES, asked ? "" : ", could not be asked");
					return true;
				}
			case StandInSeat::Act::kHold:
				if (!a_player.seatHeld) {
					Puppets::Hold(a_actor, true);
					a_player.seatHeld = true;
				}
				if (!a_player.seatLogged && facts.refused) {
					a_player.seatLogged = true;
					REX::INFO("RemotePlayers: player {} uses furniture {:08X} (base {:08X}), a memory's lounger: stand-in {:08X} is never put in it (held where it stood)", a_player.id,
						a_player.seat->ref, a_player.seat->base, a_actor->GetFormID());
				} else if (!a_player.seatLogged && facts.inTarget) {
					a_player.seatLogged = true;
					++seatsEntered;
					REX::INFO("RemotePlayers: player {} stand-in {:08X} is in furniture {:08X} (sit state {}) after {} way(s) in", a_player.id, a_actor->GetFormID(), in->GetFormID(), static_cast<int>(a_actor->DoGetSitSleepState()), a_player.seatTries);
				} else if (!a_player.seatLogged && ((facts.found && StandInSeat::Spent(facts)) || (!facts.found && a_player.seatLooks >= 3))) {
					a_player.seatLogged = true;
					++seatsMissed;
					REX::WARN("RemotePlayers: player {} uses furniture {:08X} (base {:08X}); {}: stand-in {:08X} is left standing where it was as they sat down", a_player.id, a_player.seat->ref, a_player.seat->base,
						facts.found ? "it never got in" : "no such furniture here", a_actor->GetFormID());
				}
				return true;
			}
			return false;
		}

		// Our own player's ride (StandInRideSeat::Board): the actor they ride now (0 none), and how far it has flown since they
		// got on. Read once each update, before the stand-ins.
		StandInRideSeat::Board ourBoard;
		std::uint32_t          ourRide = 0;
		std::uint32_t          ourRideMarker = StandInRideSeat::NO_MARKER;  // the seat (furniture marker) the engine has our player in

		void ReadOurRide(RE::PlayerCharacter* a_player)
		{
			const auto middle = a_player && a_player->currentProcess ? a_player->currentProcess->middleHigh : nullptr;
			const auto seat = middle ? middle->occupiedFurniture.get() : nullptr;
			const auto vehicle = seat && !seat->IsDeleted() ? seat->As<RE::Actor>() : nullptr;
			const bool aboard = vehicle && StandInRideSeat::OurAboard(true, static_cast<std::int32_t>(a_player->DoGetSitSleepState()));
			ourRide = aboard ? vehicle->GetFormID() : 0;
			ourRideMarker = aboard ? middle->occupiedFurnitureMarkerID : StandInRideSeat::NO_MARKER;
			const RE::NiPoint3 at = aboard ? vehicle->data.location : RE::NiPoint3{};
			ourBoard.Update(ourRide, { at.x, at.y, at.z });
		}

		// The actors of ours a friend's ride may name (their status's Ride), as RideMotion tries them:
		// - [0] the actor our own run of that quest holds in that alias: our game's own bird, flown by our scene, the one our
		//   player boards on that quest (theirs is never paired, so this is how the two games' birds are one bird);
		// - [1] our copy of their spawn (or our own NPC of that spawn id, if they ride one of ours), or the plugin's reference.
		// Never the stand-in, nor the same actor twice.
		constexpr std::array<const char*, 2> VEHICLE_KIND_TEXT{ "our own run's in that quest alias", "our copy of what they named" };

		std::array<RE::Actor*, 2> VehiclesOf(const Protocol::Ride& a_ride, const RE::Actor* a_standIn)
		{
			std::array<RE::Actor*, 2> out{};
			if (a_ride.quest != 0) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_ride.quest);
				const auto ref = quest && (quest->data.flags & QuestActors::QUEST_RUNNING) != 0 ? quest->GetAliasedRef(a_ride.alias).get() : RE::NiPointer<RE::TESObjectREFR>{};
				out[0] = ref ? ref->As<RE::Actor>() : nullptr;
			}
			if (a_ride.vehicle != 0) {
				const auto local = Protocol::IsSpawnRef(a_ride.vehicle) ? Spawns::LocalOf(a_ride.vehicle) : a_ride.vehicle;
				out[1] = local ? RE::TESForm::GetFormByID<RE::Actor>(local) : nullptr;
			}
			for (auto& vehicle : out) {
				if (vehicle == a_standIn) {
					vehicle = nullptr;
				}
			}
			if (out[0] && out[0] == out[1]) {
				out[1] = nullptr;
			}
			return out;
		}

		// Everybody the engine has in a seat of a_vehicle but a_standIn: our player, and every actor in high process (a
		// quest's passenger such as Danse, a companion, the pilot, another friend's stand-in), by the marker they are in and
		// where they are in a_frame.
		// The seat keyword StandInRideSeat::SEATS names at a_seat (looked up once), or null when the game has none.
		RE::BGSKeyword* SeatKeyword(std::size_t a_seat)
		{
			static const auto keywords = [] {
				std::array<RE::BGSKeyword*, StandInRideSeat::SEATS.size()> out{};
				for (std::size_t i = 0; i < out.size(); ++i) {
					out[i] = RE::TESForm::GetFormByID<RE::BGSKeyword>(StandInRideSeat::SEATS[i].form);
				}
				return out;
			}();
			return a_seat < keywords.size() ? keywords[a_seat] : nullptr;
		}

		// The seat keywords a_actor carries: its base's, its own reference's (a stand-in's given seat), its aliases'.
		StandInRideSeat::SeatMask SeatsOf(const RE::Actor* a_actor)
		{
			StandInRideSeat::SeatMask seats = 0;
			for (std::size_t i = 0; a_actor && i < StandInRideSeat::SEATS.size(); ++i) {
				if (const auto keyword = SeatKeyword(i); keyword && static_cast<const RE::IKeywordFormBase&>(*a_actor).HasKeyword(keyword)) {
					seats = static_cast<StandInRideSeat::SeatMask>(seats | StandInRideSeat::SeatBit(i));
				}
			}
			return seats;
		}

		std::string SeatsText(StandInRideSeat::SeatMask a_seats)
		{
			std::string out;
			for (std::size_t i = 0; i < StandInRideSeat::SEATS.size(); ++i) {
				if ((a_seats & StandInRideSeat::SeatBit(i)) != 0) {
					out += std::format("{}{}", out.empty() ? "" : " ", StandInRideSeat::SeatName(i));
				}
			}
			return out.empty() ? std::string{ "none" } : out;
		}

		std::vector<StandInRideSeat::Occupant> OccupantsOf(const RE::Actor* a_vehicle, const StandInRide::Frame& a_frame, const RE::Actor* a_standIn)
		{
			std::vector<StandInRideSeat::Occupant> out;
			const auto add = [&](const RE::Actor* a_actor) {
				if (!a_actor || a_actor == a_standIn || a_actor == a_vehicle) {
					return;
				}
				const auto middle = a_actor->currentProcess ? a_actor->currentProcess->middleHigh : nullptr;
				const auto seat = middle ? middle->occupiedFurniture.get() : RE::NiPointer<RE::TESObjectREFR>{};
				if (!seat || seat.get() != a_vehicle) {
					return;
				}
				const auto& at = a_actor->data.location;
				out.push_back({ .marker = middle->occupiedFurnitureMarkerID, .local = StandInRide::ToLocal(a_frame, { at.x, at.y, at.z }), .seats = SeatsOf(a_actor) });
			};
			const auto player = RE::PlayerCharacter::GetSingleton();
			add(player);
			if (const auto lists = RE::ProcessLists::GetSingleton()) {
				for (const auto& handle : lists->highActorHandles) {
					if (const auto actor = handle.get(); actor && actor.get() != player) {
						add(actor.get());
					}
				}
			}
			return out;
		}

		std::string OccupantsText(const std::vector<StandInRideSeat::Occupant>& a_occupants)
		{
			std::string out;
			for (const auto& occupant : a_occupants) {
				out += std::format("{}{} at ({:.0f},{:.0f},{:.0f}) seat {}", out.empty() ? "" : ", ",
					occupant.marker == StandInRideSeat::NO_MARKER ? std::string{ "no marker" } : std::format("marker {}", occupant.marker), occupant.local.x, occupant.local.y,
					occupant.local.z, SeatsText(occupant.seats));
			}
			return out.empty() ? std::string{ "nobody" } : out;
		}

		std::uint32_t ridesInCopy = 0;  // rides whose stand-in rode in our copy of the vehicle
		std::uint32_t ridesAtSpot = 0;  // ... and at their spot only
		std::uint32_t ridesBeside = 0;  // ... and times it was said to stand beside us, their spot in our player's own bird being somebody's

		// A friend rides an actor (StandInRide.h): their stand-in rides with its legs still (a_motion.riding), in our copy of
		// the actor when we have one where theirs is, or our player rides it (a_motion.mount; StandInRide::Pick), else at
		// a_spot. In the bird our player rides, at their spot unless somebody is there (our player's own door gun, most times:
		// both games' quests put their player on it), else beside our player inside the cabin (StandInRideSeat::StandSpot):
		// never inside our first-person body. Said each time where it rides changes. Our copy it rides in, or null.
		RE::Actor* RideMotion(RemotePlayer& a_player, RE::Actor* a_actor, const RE::NiPoint3& a_spot, Puppets::Motion& a_motion)
		{
			const auto& ride = *a_player.ride;
			a_motion.riding = true;
			struct Seen
			{
				RE::Actor*             vehicle = nullptr;
				StandInRide::Ours      ours;
				StandInRide::Frame     frame;
				StandInRide::Vec       at;
				StandInRide::Candidate candidate{ .why = StandInRide::Why::kNone };
			};
			std::array<Seen, 2> seen{};
			const auto          vehicles = VehiclesOf(ride, a_actor);
			// Their quest's story shared here: its alias is one bird in both games, ridden together however far apart
			// (StandInRide::Together). Not shared (sStory = own), our player's bird is theirs only within TOGETHER_RANGE.
			const auto rideQuest = ride.quest != 0 ? RE::TESForm::GetFormByID<RE::TESQuest>(ride.quest) : nullptr;
			const bool sharedQuest = rideQuest && QuestSync::SharesHere(rideQuest);
			for (std::size_t i = 0; i < seen.size(); ++i) {
				auto&      s = seen[i];
				const auto vehicle = vehicles[i];
				s.vehicle = vehicle;
				if (!vehicle) {
					continue;
				}
				const auto root = !vehicle->IsDeleted() && !vehicle->IsDisabled() ? vehicle->Get3D() : nullptr;
				s.ours.exists = true;
				s.ours.loaded = root != nullptr;
				if (root) {
					const auto cell = vehicle->GetParentCell();
					const auto ourCell = a_actor->GetParentCell();
					s.ours.sameSpace = cell && ourCell && (ourCell->IsInterior() ? cell == ourCell : !cell->IsInterior() && cell->worldSpace == ourCell->worldSpace);
					s.ours.sameRace = ride.race == 0 || (vehicle->race && vehicle->race->GetFormID() == ride.race);
					s.frame = StandInRide::FrameOf(root->world);
					s.frame.translate = { vehicle->data.location.x, vehicle->data.location.y, vehicle->data.location.z };
					s.ours.usable = StandInRide::Usable(s.frame);
					s.at = StandInRide::ToWorld(s.frame, { ride.x, ride.y, ride.z });
				}
				s.ours.ourRide = ourRide != 0 && vehicle->GetFormID() == ourRide;
				s.ours.sharedQuest = sharedQuest;
				const float distance = StandInRide::Distance(s.at, { a_spot.x, a_spot.y, a_spot.z });
				const bool  current = a_player.rideMounted && a_player.rideVehicle == vehicle->GetFormID();
				s.candidate = { .why = StandInRide::Choose(ride, s.ours, current, distance), .distance = distance, .ourRide = s.ours.ourRide, .current = current };
			}
			const std::array<StandInRide::Candidate, 2> candidates{ seen[0].candidate, seen[1].candidate };
			const auto                                  pick = StandInRide::Pick(candidates);
			// The one ridden in, or for the log the first we have (the alias's before our copy).
			const std::size_t shownAt = pick ? *pick : (seen[0].vehicle || !seen[1].vehicle ? std::size_t{ 0 } : std::size_t{ 1 });
			const auto&       shown = seen[shownAt];
			const auto        why = pick ? StandInRide::Why::kInOurCopy : shown.vehicle ? shown.candidate.why : StandInRide::Choose(ride, StandInRide::Ours{}, false, 0.0f);
			a_player.rideMounted = pick.has_value();
			a_player.rideVehicle = pick ? shown.vehicle->GetFormID() : 0;
			a_player.rideOccupants.clear();
			if (pick) {
				const StandInRide::Vec theirs{ ride.x, ride.y, ride.z };
				StandInRide::Vec       local = theirs;
				if (shown.ours.ourRide) {
					// Our player's own bird: their spot unless somebody holds it.
					a_player.rideOccupants = OccupantsOf(shown.vehicle, shown.frame, a_actor);
					const auto player = RE::PlayerCharacter::GetSingleton();
					const auto ourAt = player ? StandInRide::ToLocal(shown.frame, { player->data.location.x, player->data.location.y, player->data.location.z }) : theirs;
					local = StandInRideSeat::StandSpot(theirs, ourAt, a_player.rideOccupants);
				}
				const bool beside = !(local == theirs);
				const auto at = StandInRide::ToWorld(shown.frame, local);
				a_motion.position = { at.x, at.y, at.z };
				a_motion.mount = Puppets::Motion::Mount{ .vehicle = shown.vehicle, .vehicleId = shown.vehicle->GetFormID(), .handle = shown.vehicle->GetHandle(), .frame = shown.frame, .local = local };
				// Said as it first stands beside us, and again only as it, or anybody aboard, moves LOG_MOVE or comes or goes: in
				// flight the spot moves a unit or two each frame.
				if (beside && (!a_player.rideBesideLogged ||
								  StandInRideSeat::LogMoved(local, a_player.rideOccupants, *a_player.rideBesideLogged, a_player.rideBesideAboard))) {
					++ridesBeside;
					a_player.rideBesideLogged = local;
					a_player.rideBesideAboard = a_player.rideOccupants;
					REX::INFO("RemotePlayers: player {} stand-in {:08X}: their spot ({:.0f},{:.0f},{:.0f}) in {:08X}, which our player rides too, is somebody's ({}); it stands beside our player at ({:.0f},{:.0f},{:.0f})",
						a_player.id, a_actor->GetFormID(), theirs.x, theirs.y, theirs.z, shown.vehicle->GetFormID(), OccupantsText(a_player.rideOccupants), local.x, local.y, local.z);
				}
				a_player.rideBeside = beside ? std::optional<StandInRide::Vec>{ local } : std::nullopt;
			} else {
				a_player.rideBeside.reset();
			}
			const auto shownId = shown.vehicle ? shown.vehicle->GetFormID() : 0u;
			if (a_player.rideWhy != why || a_player.rideShown != shownId) {
				a_player.rideWhy = why;
				a_player.rideShown = shownId;
				(a_player.rideMounted ? ridesInCopy : ridesAtSpot) += 1;
				REX::INFO("RemotePlayers: player {} rides {}; stand-in {:08X} rides {}, legs still (ours {:08X}{}{}{})", a_player.id,
					!ride.Named() ? std::format("nothing named (race {:08X})", ride.race)
					              : std::format("{:08X} quest {:08X} alias {} (race {:08X}, at ({:.0f},{:.0f},{:.0f}) in it)", ride.vehicle, ride.quest, ride.alias, ride.race, ride.x, ride.y, ride.z),
					a_actor->GetFormID(), StandInRide::WhyText(why), shownId, shown.vehicle ? std::format(", {}", VEHICLE_KIND_TEXT[shownAt]) : std::string{},
					shown.ours.ourRide ? (sharedQuest ? ", which our player rides too (a shared quest's)" : ", which our player rides too") : "", shown.ours.usable ? std::format(", {:.0f} units from their spot", shown.candidate.distance) : std::string{});
			}
			return a_player.rideMounted ? shown.vehicle : nullptr;
		}

		std::uint32_t rideSeatsTaken = 0;    // stand-ins the engine put in a seat of our copy of what their friend rides
		std::uint32_t rideSeatStands = 0;    // ... stood up out of one
		std::uint32_t rideSeatMisses = 0;    // ... and rides whose snaps all failed
		std::uint32_t rideSeatNotCarried = 0;  // ... and seats that did not carry their stand-in
		std::uint32_t rideSeatClashed = 0;     // ... and seats the engine gave one that were somebody's (our player's, Danse's)
		std::uint32_t rideSeatBridged = 0;     // ... and moments a seated one's ride did not find its bird, kept seated through

		// Where a stand-in carrying a seat keyword is (StandInRideSeat::Where): in any actor's seat (seated, or still being
		// let out), out of every one, or gone.
		StandInRideSeat::Where SeatWhere(std::uint32_t a_actor)
		{
			const auto actor = a_actor != 0 ? RE::TESForm::GetFormByID<RE::Actor>(a_actor) : nullptr;
			if (!actor || actor->IsDeleted()) {
				return StandInRideSeat::Where::kGone;
			}
			const auto in = Puppets::FurnitureOf(actor);
			return in && in->As<RE::Actor>() ? StandInRideSeat::Where::kInBird : StandInRideSeat::Where::kOut;
		}

		// Takes a seat keyword off the stand-in it was given to. Only ever for one out of every bird (SeatKeys).
		void TakeSeatKeyword(const StandInRideSeat::Lent& a_lent)
		{
			const auto keyword = SeatKeyword(a_lent.seat);
			const auto actor = a_lent.actor != 0 ? RE::TESForm::GetFormByID<RE::Actor>(a_lent.actor) : nullptr;
			if (keyword && actor && static_cast<const RE::IKeywordFormBase&>(*actor).HasKeyword(keyword)) {
				actor->RemoveKeyword(keyword);
			}
		}

		// Takes back the seat keyword its stand-in was given (StandInRideSeat::FreeSeat), so its next ride is given a seat
		// afresh by who is aboard then (our companion may hold the one it had): off its reference now when it is out of every
		// bird, else owed and taken off once it is out (SettleSeatKeys), never from under a seated rider. No other stand-in
		// is given it while it is owed.
		void GiveSeatBack(RemotePlayer& a_player)
		{
			if (const auto& given = a_player.rideSeatKeys.given) {
				if (const auto now = a_player.rideSeatKeys.TakeBack(SeatWhere(given->actor))) {
					TakeSeatKeyword(*now);
				}
			}
		}

		// The keywords owed back whose stand-in is out of every bird now are taken off it. Each update, before anything else.
		void SettleSeatKeys(RemotePlayer& a_player)
		{
			if (a_player.rideSeatKeys.owed.empty()) {
				return;
			}
			for (const auto& lent : a_player.rideSeatKeys.Settle(SeatWhere)) {
				TakeSeatKeyword(lent);
			}
		}

		// The ride seat's tries, its spot and its seatings are for one stand-in: a new one starts afresh (its ride's draw and
		// give-up stand). The seat keyword it was given is taken back first (owed while it is still in a bird).
		void ForgetRideSeat(RemotePlayer& a_player)
		{
			GiveSeatBack(a_player);
			a_player.rideSeatActor = 0;
			a_player.rideSeatHeld = false;
			a_player.rideSeatIn = false;
			a_player.rideSeatTries = 0;
			a_player.rideSeatings = {};
			a_player.rideSeatOn.reset();
			a_player.rideSeatMount.reset();
			a_player.rideSeatMissedAt.reset();
			a_player.rideSeatMissLogged = false;
			a_player.rideSeatClashes = 0;
			a_player.rideSeatSpot.reset();
			a_player.rideSeatTaken = false;
			a_player.rideSeatCarry = false;
			a_player.rideSeatOffSince.reset();
			a_player.rideSeatWhy.reset();
		}

		// Their stand-in in a seat of our copy of what they ride, while our player rides it too (StandInRideSeat.h): sent in by
		// SnapIntoInteraction once it has taken off, held there, and stood up the moment any rule says so. Run every update
		// for every stand-in, riding or not, so one left seated is stood up. a_vehicle: our copy it rides in (RideMotion),
		// null when it rides in none. a_motion's mount is moved to the seat's own spot once it sits.
		void UpdateRideSeat(RemotePlayer& a_player, RE::Actor* a_actor, RE::Actor* a_vehicle, std::uint8_t a_flags, Puppets::Motion& a_motion, ArmorFrames::PlayTime a_played)
		{
			if (a_player.rideSeatActor != a_actor->GetFormID()) {
				ForgetRideSeat(a_player);
				a_player.rideSeatActor = a_actor->GetFormID();
			}
			const auto in = Puppets::FurnitureOf(a_actor);
			const auto inActor = in ? in->As<RE::Actor>() : nullptr;
			// Stood up (or forgotten, or its seat moved) while still in a bird: its seat keyword is taken back once the engine
			// has let it out (never from under a seated rider), so its next ride is given a seat afresh.
			SettleSeatKeys(a_player);
			if (!a_player.ride && !inActor && !a_player.rideSeatHeld) {
				return;  // nothing ridden, nothing to get out of
			}
			// Sitting in the bird our player rides, which its ride did not find this update (an alias refilled, a frame of
			// unusable 3D, their status naming nothing for a moment): kept seated through it as if found, on the mount it was
			// kept on, for MISS_GRACE (StandInRideSeat::Bridge). Only a miss that lasts stands it up.
			bool bridged = false;
			if (inActor && inActor != a_vehicle && a_player.rideSeatings.sitting && !a_player.rideSeatings.leaving) {
				const bool fresh = !a_player.rideSeatMissedAt;
				if (fresh) {
					a_player.rideSeatMissedAt = a_played;
				}
				const StandInRideSeat::Miss miss{
					.seated = true,
					.ourRide = ourRide != 0 && inActor->GetFormID() == ourRide,
					.sameRide = !a_player.ride || (a_player.rideSeatOn && StandInRide::SameRide(*a_player.ride, *a_player.rideSeatOn)),
					.missedFor = a_played - *a_player.rideSeatMissedAt,
				};
				bridged = StandInRideSeat::Bridge(miss) && a_player.rideSeatMount.has_value();
				if (bridged) {
					rideSeatBridged += fresh ? 1 : 0;
					auto mount = *a_player.rideSeatMount;
					mount.vehicle = inActor;
					mount.vehicleId = inActor->GetFormID();
					mount.handle = inActor->GetHandle();
					const auto root = !inActor->IsDeleted() && !inActor->IsDisabled() ? inActor->Get3D() : nullptr;
					if (root) {
						auto frame = StandInRide::FrameOf(root->world);
						frame.translate = { inActor->data.location.x, inActor->data.location.y, inActor->data.location.z };
						if (StandInRide::Usable(frame)) {
							mount.frame = frame;
						}
					}
					mount.frame.translate = { inActor->data.location.x, inActor->data.location.y, inActor->data.location.z };
					const auto at = StandInRide::ToWorld(mount.frame, mount.local);
					a_motion.riding = true;
					a_motion.position = { at.x, at.y, at.z };
					a_motion.mount = mount;
					a_vehicle = inActor;
					if (!a_player.rideSeatMissLogged) {
						a_player.rideSeatMissLogged = true;
						REX::INFO("RemotePlayers: player {} stand-in {:08X} sits in {:08X}, which our player rides, and its ride did not find it this update ({}); kept seated up to {} ms",
							a_player.id, a_actor->GetFormID(), inActor->GetFormID(),
							!a_player.ride ? std::string{ "their status names nothing" } :
							a_player.rideWhy ? std::string{ StandInRide::WhyText(*a_player.rideWhy) } :
							                   std::string{ "?" },
							std::chrono::duration_cast<std::chrono::milliseconds>(StandInRideSeat::MISS_GRACE).count());
					}
				}
			} else if (inActor && inActor == a_vehicle && a_player.rideSeatMissedAt) {
				a_player.rideSeatMissedAt.reset();  // found again
			} else if (!inActor) {
				a_player.rideSeatMissedAt.reset();
			}
			StandInRideSeat::Facts facts;
			facts.riding = a_player.ride.has_value() || bridged;
			facts.inOurCopy = a_vehicle != nullptr;
			facts.ourAboard = a_vehicle && ourRide == a_vehicle->GetFormID();
			facts.takenOff = a_vehicle && ourBoard.TakenOff(a_vehicle->GetFormID());
			facts.ready = SeatReady(a_player, a_actor, a_played);
			facts.armor = a_player.inPowerArmor || Equipment::InPowerArmor(a_actor);
			facts.down = a_player.downed;
			facts.drawn = (a_flags & Protocol::kWeaponDrawn) != 0;  // the seat's weapon (a door gun): never a bar
			facts.inTarget = inActor && a_vehicle && inActor == a_vehicle;
			facts.inOther = inActor && !facts.inTarget;

			// In it: its seat's own spot and turn, read as the engine has it sitting (the snap put it on the marker), and how
			// far it is off that spot since.
			if (facts.inTarget) {
				const auto root = a_vehicle->Get3D();
				std::optional<StandInRide::Frame> frame;
				if (root) {
					frame = StandInRide::FrameOf(root->world);
					frame->translate = { a_vehicle->data.location.x, a_vehicle->data.location.y, a_vehicle->data.location.z };
					if (!StandInRide::Usable(*frame)) {
						frame.reset();
					}
				}
				const auto& at = a_actor->data.location;
				const auto  sit = static_cast<std::int32_t>(a_actor->DoGetSitSleepState());
				// A seating is counted on the change into sitting only, never for the seat the engine still reports while a
				// stand-in it was told to stand gets out (StandInRideSeat::Seatings).
				if (a_player.rideSeatings.Update(true, frame.has_value() && StandInRideSeat::Sitting(sit))) {
					++rideSeatsTaken;
					a_player.rideSeatTries = 0;
					a_player.rideSeatOn = a_player.ride;
					a_player.rideSeatMissLogged = false;
					a_player.rideSeatSpot = StandInRideSeat::SeatSpot{ .local = StandInRide::ToLocal(*frame, { at.x, at.y, at.z }), .yaw = a_actor->data.angle.z - a_vehicle->data.angle.z };
					const auto  middle = a_actor->currentProcess ? a_actor->currentProcess->middleHigh : nullptr;
					const auto  marker = middle ? middle->occupiedFurnitureMarkerID : StandInRideSeat::NO_MARKER;
					const auto& spot = a_player.rideSeatSpot->local;
					// Never our player's seat, nor Danse's or a companion's: somebody's marker or spot, and it gets up at once.
					a_player.rideSeatTaken = StandInRideSeat::Taken(marker, spot, a_player.rideOccupants);
					const StandInRide::Vec theirs = a_player.ride ? StandInRide::Vec{ a_player.ride->x, a_player.ride->y, a_player.ride->z } : StandInRide::Vec{};
					REX::INFO("RemotePlayers: player {} stand-in {:08X} sits in our copy {:08X} at marker {} ({:.0f},{:.0f},{:.0f} in it; their spot ({:.0f},{:.0f},{:.0f})); our player is at marker {}; "
					          "aboard: {}; {} (seating {} of {})",
						a_player.id, a_actor->GetFormID(), a_vehicle->GetFormID(), marker, spot.x, spot.y, spot.z, theirs.x, theirs.y, theirs.z, ourRideMarker,
						OccupantsText(a_player.rideOccupants), a_player.rideSeatTaken ? "that seat is somebody's: it gets up" : "a free seat", a_player.rideSeatings.count,
						StandInRideSeat::MAX_SEATINGS);
				}
				if (a_player.rideSeatSpot && frame) {
					const auto  seatAt = StandInRide::ToWorld(*frame, a_player.rideSeatSpot->local);
					const float off = StandInRide::Distance(seatAt, { at.x, at.y, at.z });
					if (!a_player.rideSeatCarry && StandInRideSeat::Carry(off)) {
						a_player.rideSeatCarry = true;
						REX::INFO("RemotePlayers: player {} stand-in {:08X} is {:.0f} units off its seat in {:08X}: its seat does not carry it, it is kept there", a_player.id, a_actor->GetFormID(), off,
							a_vehicle->GetFormID());
					}
					if (off > StandInRideSeat::SEAT_OFF) {
						if (!a_player.rideSeatOffSince) {
							a_player.rideSeatOffSince = a_played;
						}
					} else {
						a_player.rideSeatOffSince.reset();
					}
				}
				facts.offFor = a_player.rideSeatOffSince ? a_played - *a_player.rideSeatOffSince : StandInRideSeat::Duration{};
			} else {
				a_player.rideSeatings.Update(inActor != nullptr, false);
				a_player.rideSeatSpot.reset();
				a_player.rideSeatTaken = false;
				a_player.rideSeatCarry = false;
				a_player.rideSeatOffSince.reset();
			}
			facts.taken = facts.inTarget && a_player.rideSeatSpot && a_player.rideSeatTaken;
			facts.clashes = a_player.rideSeatClashes;
			a_player.rideSeatIn = facts.inTarget;
			facts.tries = a_player.rideSeatTries;
			facts.sinceTried = a_played - a_player.rideSeatTriedAt;
			facts.seatings = a_player.rideSeatings.count;
			facts.gaveUp = a_player.rideSeatGaveUp;
			// The seat it is to be sent into: a seat keyword nobody aboard carries (StandInRideSeat::FreeSeat) and no other
			// friend's stand-in was given in this bird, seated or still on its way in (two sent in on one update took the same
			// seat), else the one it was given while that stays free. Seats owed back, still on a stand-in getting out of one
			// (StandInRideSeat::SeatKeys), are held too, ours among them. One given in another bird (or none: their ride
			// ended, our player got off), or now held by somebody, while it is not in it, is taken back (owed while it is still
			// in a bird) and a seat chosen afresh. Without one the engine has no seat for it.
			const auto vehicleId = a_vehicle ? a_vehicle->GetFormID() : 0;
			std::vector<StandInRideSeat::Given> others;
			for (const auto& [id, other] : players) {
				if (id != a_player.id) {
					other.rideSeatKeys.AddTo(others);
				}
			}
			for (const auto& lent : a_player.rideSeatKeys.owed) {
				others.push_back({ .vehicle = lent.vehicle, .seat = lent.seat });
			}
			const auto seatHeld = static_cast<StandInRideSeat::SeatMask>(StandInRideSeat::SeatsHeld(a_player.rideOccupants) | StandInRideSeat::SeatsGiven(others, vehicleId));
			const auto& given = a_player.rideSeatKeys.given;
			if (given && StandInRideSeat::Moved(*given, vehicleId, seatHeld, facts.inTarget)) {
				GiveSeatBack(a_player);
			}
			const auto seat = StandInRideSeat::FreeSeat(seatHeld, given ? std::optional<std::size_t>{ given->seat } : std::nullopt);
			facts.seatFree = seat.has_value() && SeatKeyword(*seat) != nullptr;

			// What the engine answered the last snap, said once it has: false means it found no seat for it.
			if (const auto answer = Puppets::TakeSnapAnswer(a_actor)) {
				REX::INFO("RemotePlayers: player {} stand-in {:08X}: the engine answered its SnapIntoInteraction {} (seat {}; aboard: {})", a_player.id, a_actor->GetFormID(),
					*answer ? "true (it took it in)" : "false (no seat for it)", given ? StandInRideSeat::SeatName(given->seat) : std::string_view{ "none given" },
					SeatsText(seatHeld));
			}

			// Told to stand and still in a seat (the engine lets go a frame or more later): standing up still, for the same
			// reason, and nothing counted again.
			const bool leaving = a_player.rideSeatings.leaving && inActor;
			const auto why = leaving && a_player.rideSeatWhy ? *a_player.rideSeatWhy : StandInRideSeat::Reason(facts);
			switch (leaving ? StandInRideSeat::Act::kStand : StandInRideSeat::Choose(facts)) {
			case StandInRideSeat::Act::kRide:
				if (a_player.rideSeatHeld) {
					Puppets::Hold(a_actor, false);
					a_player.rideSeatHeld = false;
					if (why == StandInRideSeat::Why::kSpent) {
						++rideSeatMisses;
					}
				}
				// Riding standing (out of every bird: Choose rides only such a one): the seat it was given is nobody's.
				GiveSeatBack(a_player);
				break;
			case StandInRideSeat::Act::kEnter:
				{
					++a_player.rideSeatTries;
					a_player.rideSeatTriedAt = a_played;
					// The seat's keyword first (Choose sends it in only with one free): the engine seats a rider at the bird's
					// connect point its keyword names, and a stand-in's base carries none. Given on the reference, at once (the
					// snap runs a frame or more later), one at a time: taken back as it stands up (GiveSeatBack, once it is out).
					if (a_player.rideSeatKeys.given && a_player.rideSeatKeys.given->seat != *seat) {
						GiveSeatBack(a_player);  // out of every bird (Choose sends in only such a one): off at once
					}
					const auto keyword = SeatKeyword(*seat);
					if (!static_cast<const RE::IKeywordFormBase&>(*a_actor).HasKeyword(keyword)) {
						a_actor->AddKeyword(keyword);
					}
					a_player.rideSeatKeys.given = StandInRideSeat::Lent{ .actor = a_actor->GetFormID(), .seat = *seat, .vehicle = vehicleId };
					const bool asked = Puppets::Enter(a_actor, a_vehicle, Puppets::Entry::kSnap);
					Puppets::Hold(a_actor, true);
					a_player.rideSeatHeld = true;
					REX::INFO("RemotePlayers: player {} rides {:08X} with our player (it flew {:.0f} units since they got on); stand-in {:08X} given seat {} and sent into it by SnapIntoInteraction (try {} of {}{}; aboard hold: {})",
						a_player.id, a_vehicle->GetFormID(), ourBoard.farthest, a_actor->GetFormID(), StandInRideSeat::SeatName(*seat), a_player.rideSeatTries, StandInRideSeat::MAX_TRIES,
						asked ? "" : ", could not be asked", SeatsText(seatHeld));
					break;
				}
			case StandInRideSeat::Act::kWait:
			case StandInRideSeat::Act::kSeated:
				if (!a_player.rideSeatHeld) {
					Puppets::Hold(a_actor, true);
					a_player.rideSeatHeld = true;
				}
				break;
			case StandInRideSeat::Act::kStand:
				{
					const bool stood = Puppets::StandUp(a_actor);
					a_player.rideSeatHeld = false;
					a_player.rideSeatIn = false;
					GiveSeatBack(a_player);  // still in the bird it was told to stand up out of: owed, taken off once it is out
					a_player.rideSeatSpot.reset();
					a_player.rideSeatTaken = false;
					a_player.rideSeatCarry = false;
					a_player.rideSeatOffSince.reset();
					a_player.rideSeatMount.reset();
					a_player.rideSeatMissedAt.reset();
					if (!leaving) {
						a_player.rideSeatings.Stood();
						if (why == StandInRideSeat::Why::kNotCarried) {
							a_player.rideSeatGaveUp = true;
							++rideSeatNotCarried;
						}
						// Given somebody's seat: it rides standing beside us again, and is sent in once more (StandSpot holds it
						// elsewhere) until MAX_CLASHES such seats.
						if (why == StandInRideSeat::Why::kTaken) {
							++a_player.rideSeatClashes;
							++rideSeatClashed;
						}
						// Said once as it is told to stand, not every update while the engine lets it go.
						rideSeatStands += stood ? 1 : 0;
						REX::INFO("RemotePlayers: player {} stand-in {:08X} stood up out of {:08X} ({}){}", a_player.id, a_actor->GetFormID(), inActor ? inActor->GetFormID() : 0,
							StandInRideSeat::WhyText(why), stood ? "" : "; the engine did not let it go");
					}
					a_player.rideSeatWhy = why;
					break;
				}
			}
			// Seated with its seat's spot known: kept at that spot rather than at their own (Puppets, Mount::carry), and that
			// mount kept for a moment its ride does not find the bird (Bridge).
			if (a_motion.mount && facts.inTarget && a_player.rideSeatSpot && a_player.rideSeatHeld) {
				a_motion.mount->local = a_player.rideSeatSpot->local;
				a_motion.mount->seated = true;
				a_motion.mount->seatYaw = a_player.rideSeatSpot->yaw;
				a_motion.mount->carry = a_player.rideSeatCarry;
				a_player.rideSeatMount = *a_motion.mount;
			}
			// Why a rider's stand-in rides standing, said as that changes (seated, and stood up, are said above).
			if (a_player.rideSeatWhy != why && facts.riding) {
				a_player.rideSeatWhy = why;
				if (why != StandInRideSeat::Why::kSeated) {
					REX::INFO("RemotePlayers: player {} stand-in {:08X} rides standing: {}", a_player.id, a_actor->GetFormID(), StandInRideSeat::WhyText(why));
				}
			}
		}

		// A stand-in in its frame is about to go (never to get out of it): that frame goes with it, let go of by the engine
		// first (BuryFrame). It is the copy we hold for it (DeleteFrame buries that, stand-in or no stand-in), unless
		// something else happened; any other one made in this game is buried here.
		void ReleaseArmor(RemotePlayer& a_player, RE::Actor* a_actor, RE::ObjectRefHandle a_wearer = {})
		{
			const auto frame = a_actor ? Equipment::PowerArmorFrameOf(a_actor) : RE::NiPointer<RE::TESObjectREFR>{};
			if (frame && frame.get() != a_player.frame.get().get() && frame->IsCreated()) {
				BuryFrame(frame.get(), a_player.framePlacedAt, a_wearer);
			}
		}

		// The actors besides stand-ins and our player whose combat target (Actor::currentCombatTarget) is a_standIn, in our
		// high and middle-high process lists: the ones that fight it, by form ID.
		std::vector<std::uint32_t> FoesOf(const RE::Actor* a_standIn)
		{
			std::vector<std::uint32_t> out;
			const auto                 lists = RE::ProcessLists::GetSingleton();
			const RE::Actor*           us = RE::PlayerCharacter::GetSingleton();
			if (!lists || !a_standIn) {
				return out;
			}
			for (const auto* handles : { &lists->highActorHandles, &lists->middleHighActorHandles }) {
				for (const auto& handle : *handles) {
					const auto actor = handle.get();
					if (!actor || actor.get() == a_standIn || actor.get() == us || actor->IsDead(false) || Puppets::IsPuppet(actor.get())) {
						continue;
					}
					if (actor->currentCombatTarget.get().get() == a_standIn) {
						out.push_back(actor->GetFormID());
					}
				}
			}
			return out;
		}

		void DeleteActor(RemotePlayer& a_player)
		{
			DeleteLight(a_player);
			const auto actor = GetActor(a_player);
			// Whoever fights it as it goes is turned on the next one for this friend (StandInSilence::Book, TurnFoes): left
			// alone, they stood with no combat target for over a minute (0.29.3 on the rig).
			if (actor) {
				const auto foes = FoesOf(actor);
				a_player.foes.Take(actor->GetFormID(), foes, Clock::now());
				foesKept += static_cast<std::uint32_t>((std::min)(foes.size(), StandInSilence::FOES_MAX));
			}
			// One in furniture gets up before it goes. Left snapped into a terminal as the player went to another cell, it
			// crashed the game: the engine still ran its furniture package once it had no AI process.
			if (actor && Puppets::FurnitureOf(actor)) {
				Puppets::StandUp(actor);
				a_player.seatHeld = false;
			}
			// A seat on what its friend rides too (a vertibird's: StandInRideSeat), before a save among the rest: the stand-in
			// placed again after it rides standing, and sits again by the same rules. The engine's answer to a snap still
			// on its way is dropped with it (the map holds only so many). Its seat keyword is not taken off: it may still be
			// seated (StandUp above lets it go a frame or more later), and the keyword goes with the reference being deleted
			// (one made again starts with none, whatever form ID it is given).
			a_player.rideSeatKeys.Drop();
			ForgetRideSeat(a_player);
			Puppets::ForgetSnapAnswer(actor ? actor->GetFormID() : a_player.registeredId);
			// The seat's tries were for this stand-in: one made again may be given the same form ID, and it inherited the
			// spent tries (never sent in). UpdateSeat starts afresh on any other stand-in.
			a_player.seatActor = 0;
			a_player.seatTries = 0;
			a_player.seatTryLogged = 0;
			// A stand-in kept for the player's conversation (see HeldForConversation) keeps the frame it is in: the frame
			// waits for it instead of being disabled from under it (it then went on held in a frame that was gone).
			const auto heldIn = actor && Dialogue::Holds(actor) ? Equipment::PowerArmorFrameOf(actor) : RE::NiPointer<RE::TESObjectREFR>{};
			const auto wearer = heldIn ? a_player.actor : RE::ObjectRefHandle{};
			ReleaseArmor(a_player, actor, wearer);
			DeleteFrame(a_player, actor, heldIn && heldIn.get() == a_player.frame.get().get() ? wearer : RE::ObjectRefHandle{});
			if (actor) {
				WeaponFire::ReleaseSoundsOf(actor->GetFormID());  // a replayed burst may still follow its 3D
				WeaponFire::DropHandThrowable(actor->GetFormID());
				MenuBadges::Drop(actor->GetFormID());
				LooksMenu::Remove(actor);  // or the next reference given its form ID would have their body and tattoos
				// It stays a puppet until it is disabled (see Grave::puppet), standing still where it is: no friend
				// moves it any more.
				Puppets::AllowAI(actor, 0ms);
				Puppets::SetTarget(actor, { .position = actor->data.location, .heading = actor->data.angle.z });
				Bury({ .actor = a_player.actor,
					.spawnedAt = a_player.range.spawnedAt,
					.puppet = a_player.registered,
					.puppetId = a_player.registeredId,
					.player = a_player.id,
					.root3D = a_player.root3D });
			} else if (a_player.registered) {
				Puppets::Unregister(a_player.registered, a_player.registeredId);  // gone already
			}
			a_player.registered = nullptr;
			a_player.registeredId = 0;
			a_player.actor = {};
			a_player.faceWatch = {};  // the next one is watched afresh
			a_player.root3D = {};
		}

		// A rebuild asked now would be dropped by the engine (StandInDraw::Facts::rebuildHeld): no AI process, no 3D, or its
		// model still loading in the background (TESObjectREFR::modelState 1).
		bool RebuildHeld(RE::Actor* a_actor)
		{
			return !a_actor->currentProcess || !a_actor->Get3D() || a_actor->modelState == 1;
		}

		// The stand-in is asked to build its 3D again (queued: the engine loads the new one in the background). Said and kept
		// for the crash report with its old nodes (Drop3D.h), and remembered, so that it is not disabled while that load is on
		// its way (DeferredDelete::Settled).
		void AskRebuild(RemotePlayer& a_player, RE::Actor* a_actor, Clock::time_point a_now)
		{
			if (!a_actor) {
				return;
			}
			Drop3D::Note(Drop3DJournal::What::kRebuild, a_actor, a_player.id,
				a_player.root3D.rebuildAt ? std::optional{ a_now - *a_player.root3D.rebuildAt } : std::nullopt);
			// Its tree and face node as we ask, so its rebuild is seen when it comes under the same root (DeferredDelete::SeeTree).
			const WalkedTree walked(a_actor);
			DeferredDelete::AskedRebuild(a_player.root3D, reinterpret_cast<std::uintptr_t>(a_actor->Get3D()), a_now, walked.tree);
			Face::Rebuild(a_actor);
		}

		// Before a save, what stays in the world through it, drawn as it is, and kept out of it all the same (see
		// SaveGuard::KeepThroughSave, ThroughSave.h): taken out and placed anew, a friend vanished for about two seconds at every
		// save. Counted (standInsKept=, framesKept=, notKept=, npcCopiesNotKept=).
		std::uint32_t standInsKept = 0;      // stand-ins kept so, with their frame copies and lights
		std::uint32_t framesKept = 0;        // parked frame copies kept so
		std::uint32_t notKept = 0;           // stand-ins taken out all the same: seated, talking, a frame someone else is in, no cell
		std::uint32_t npcCopiesNotKept = 0;  // living copies of friends' NPCs taken out all the same: in a frame, seated, talking

		ThroughSave::Copy CopyFacts(RE::TESObjectREFR* a_ref)
		{
			const bool there = a_ref && !a_ref->IsDeleted();
			return { .there = there,
				.disabled = there && a_ref->IsDisabled(),
				.anchored = there && a_ref->GetParentCell() && SaveGuard::Anchored(a_ref),
				.ours = there && a_ref->IsCreated() && SaveGuard::Placed(a_ref) };
		}

		// What decides whether an actor of ours (a stand-in, a copy of a friend's NPC) stays through the save
		// (ThroughSave::Stays). framesStay is left as true: a stand-in's caller judges its friend's frames.
		ThroughSave::Actor ActorFacts(RE::Actor* a_actor)
		{
			const auto copy = CopyFacts(a_actor);
			return { .there = copy.there,
				.disabled = copy.disabled,
				.anchored = copy.anchored,
				.ours = copy.ours,
				.seated = copy.there && static_cast<bool>(Puppets::FurnitureOf(a_actor)),
				.talking = copy.there && Dialogue::Holds(a_actor),
				.inFrame = copy.there && (Equipment::InPowerArmor(a_actor) || static_cast<bool>(Equipment::PowerArmorFrameOf(a_actor))) };
		}

		// A frame copy of the friend's that may stay through the save (ThroughSave::Stays(Frame)): none, or ours to bury
		// (nobody else in it, nobody sent out of it), in a cell, and switched on unless it is the one a_holder (the stand-in
		// kept with it) wears: the engine disables a worn frame, and it has no 3D of its own then. a_holder is not counted as
		// someone in it.
		ThroughSave::Frame FrameFacts(RE::TESObjectREFR* a_frame, RE::Actor* a_holder)
		{
			const auto copy = CopyFacts(a_frame);
			return { .there = copy.there,
				.disabled = copy.disabled,
				.anchored = copy.anchored,
				.ours = copy.ours,
				.wornByHolder = copy.there && a_holder && Equipment::PowerArmorFrameOf(a_holder).get() == a_frame,
				.free = copy.there && LeaveOf(a_frame, a_holder) == FriendFrame::Leave::kBury };
		}

		bool FrameStays(RE::TESObjectREFR* a_frame, RE::Actor* a_holder)
		{
			return !a_frame || ThroughSave::Stays(FrameFacts(a_frame, a_holder));
		}

		// The friend's stand-in, the frame it is in, their frame copy and their light stay through the save: true when all of
		// them do (none is taken out then). False when any can't (DeleteActor takes them all out, as before a load).
		bool KeepThroughSave(RemotePlayer& a_player)
		{
			Refresh(a_player.frame, a_player.id, "frame copy");  // one the engine unloaded is forgotten, its record dropped
			const auto actor = GetActor(a_player);
			if (!actor) {
				return false;
			}
			const auto worn = Equipment::PowerArmorFrameOf(actor);
			const auto frame = a_player.frame.get();
			const auto light = a_player.light.get();
			auto       standIn = ActorFacts(actor);
			const bool wornStays = FrameStays(worn.get(), actor);
			const bool frameStays = FrameStays(frame.get(), actor);
			const bool lightStays = !light || ThroughSave::Stays(CopyFacts(light.get()));
			standIn.framesStay = wornStays && frameStays && lightStays;
			if (!ThroughSave::Stays(ThroughSave::Holder::kStandIn, standIn)) {
				++notKept;
				REX::INFO("RemotePlayers: player {}'s stand-in {:08X} is taken out for the save (disabled={} in a cell={} ours={} seated={} talking={} worn frame stays={} frame copy stays={} light stays={})",
					a_player.id, actor->GetFormID(), standIn.disabled, standIn.anchored, standIn.ours, standIn.seated, standIn.talking, wornStays, frameStays, lightStays);
				for (const auto& ref : { worn, frame }) {
					if (ref && !FrameStays(ref.get(), actor)) {
						const auto facts = FrameFacts(ref.get(), actor);
						REX::INFO("RemotePlayers: player {}'s frame copy {:08X} can't stay (there={} disabled={} in a cell={} ours={} worn by the stand-in={} nobody else in it={})", a_player.id,
							ref->GetFormID(), facts.there, facts.disabled, facts.anchored, facts.ours, facts.wornByHolder, facts.free);
					}
				}
				return false;
			}
			// The stand-in first: should it not be kept, nothing is, and all of it goes.
			if (!SaveGuard::KeepThroughSave(actor)) {
				++notKept;
				return false;
			}
			// One of the rest not kept (the book full) would be saved: everything goes then, as before (the stand-in kept a
			// moment ago keeps the flag until the save is written, deleted only after it, as a stand-in taken out always is).
			for (const auto& ref : { worn, frame, light }) {
				if (ref && !SaveGuard::KeepThroughSave(ref.get())) {
					++notKept;
					REX::WARN("RemotePlayers: player {}'s {:08X} could not be kept through the save; their stand-in and its copies are taken out for it", a_player.id, ref->GetFormID());
					return false;
				}
			}
			++standInsKept;
			return true;
		}

		// Their parked frame copy stays through the save, when nobody else is in it: true if it does (or there is none).
		bool KeepParkedThroughSave(RemotePlayer& a_player)
		{
			Refresh(a_player.parkedCopy, a_player.id, "parked frame copy");  // one the engine unloaded is forgotten, its record dropped
			const auto copy = a_player.parkedCopy.get();
			if (!copy) {
				return true;
			}
			if (!FrameStays(copy.get(), nullptr) || !SaveGuard::KeepThroughSave(copy.get())) {
				return false;
			}
			++framesKept;
			return true;
		}

		// They are out of their armor and the stand-in is still in its frame (ArmorFrames::Switch::kOut): the stand-in goes
		// with that frame (see ArmorFrames for why it is not switched out), a fresh one is placed out of armor at once, and a
		// copy of the frame is left where the old one stood, drawn a while (ArmorFrames::ChooseCopy).
		void LeaveArmor(RemotePlayer& a_player, RE::Actor* a_actor, RE::TESObjectCELL* a_cell, Clock::time_point a_now, ArmorFrames::PlayTime a_played)
		{
			const auto  frame = Equipment::PowerArmorFrameOf(a_actor);
			// The frame they got out of: theirs when it is a frame here, else the one the stand-in is in. It can be another:
			// the frame that stood in while theirs was none here (ArmorFrames::STAND_IN_FRAME), or the one kept from their
			// last wear (ArmorFrames::Hear), with theirs named only once the stand-in was in. A copy of that one left here
			// stood as a second empty suit beside the copy of theirs placed where their frame stands (UpdateParked).
			const auto  told = RE::TESForm::GetFormByID<RE::TESFurniture>(a_player.powerArmorFrame);
			RE::TESBoundObject* const base = Equipment::IsPowerArmorFrame(told) ? told : frame ? frame->GetObjectReference() : nullptr;
			const auto  at = a_actor->data.location;
			const float heading = a_actor->data.angle.z;
			REX::INFO("RemotePlayers: player {} got out of their power armor; stand-in {:08X} goes with its frame {:08X}, a copy is left where it stood", a_player.id, a_actor->GetFormID(), frame ? frame->GetFormID() : 0);
			DeleteActor(a_player);
			++switchesOut;
			// Their status told where their frame stands already, and a copy stands there (see UpdateParked): none goes
			// where the stand-in stood, some way off the frame.
			if (const auto parked = a_player.parkedCopy.get(); parked && parked->GetObjectReference() == base) {
				REX::INFO("RemotePlayers: player {}'s frame copy {:08X} stands where their frame is, {:.0f} units from where their stand-in stood", a_player.id, parked->GetFormID(), parked->data.location.GetDistance(at));
				return;
			}
			if (Equipment::IsPowerArmorFrame(base) && PlaceFrame(a_player, base, a_cell, at, heading, a_now, a_played)) {
				a_player.frameActionAt = a_played;
			}
		}

		bool SameSpace(const Protocol::PlayerState& a_state, const RE::TESObjectCELL* a_localCell)
		{
			if (a_localCell->IsInterior()) {
				return a_state.cell == a_localCell->GetFormID();
			}
			return a_state.cell == 0 && a_localCell->worldSpace && a_state.worldspace == a_localCell->worldSpace->GetFormID();
		}

		// A friend's parked frame (see ArmorFrames::ChoosePark): a copy stands where their game has the frame they got out of
		// last, for as long as they are out of it and it is in our sight, whether or not their stand-in is.
		std::uint32_t parkedPlaced = 0;  // parked copies placed, or taken over from the copy left where they got out

		// Where it stands is in the area the engine draws around our player: our interior, or outside within the cells
		// it attaches around ours (as for a stand-in, StandInRange::Visible).
		bool InView(const Protocol::ParkedFrame& a_parked, const RE::TESObjectCELL* a_localCell, const RE::PlayerCharacter* a_us, bool a_loading)
		{
			if (a_loading || !a_localCell || !a_us) {
				return false;
			}
			if (a_localCell->IsInterior()) {
				return a_parked.cell == a_localCell->GetFormID();
			}
			return a_parked.cell == 0 && a_localCell->worldSpace && a_parked.worldspace == a_localCell->worldSpace->GetFormID() &&
			       StandInRange::Visible(a_parked.x, a_parked.y, a_us->data.location.x, a_us->data.location.y, GridsToLoad());
		}

		// Our own reference of the frame they parked (a pre-placed one, by its ID) stands where they parked theirs: it
		// stands for theirs. Not one the engine has disabled (worn by our player: it stands where it was got into). One
		// their game made stands there as our copy of it when their game shares it (Spawns, FrameShare::SharesMade).
		bool OursThere(std::uint32_t a_owner, const Protocol::ParkedFrame& a_parked)
		{
			if (a_parked.ref == 0) {
				return Spawns::FrameCopyAt(a_owner, a_parked, ArmorFrames::ORIGINAL_RADIUS);
			}
			const auto ourFrame = SaveGuard::LookUp<RE::TESObjectREFR>(a_parked.ref);
			if (!ourFrame || ourFrame->IsDeleted() || ourFrame->IsDisabled() || ourFrame->IsCreated()) {
				return false;
			}
			const auto base = ourFrame->GetObjectReference();
			const auto from = base && base->GetFormID() == a_parked.base ? DistanceFrom(ourFrame, SpotOf(a_parked)) : std::nullopt;
			return from && *from <= ArmorFrames::ORIGINAL_RADIUS;
		}

		// The parked copy goes, unless someone here is in it (as DeleteFrame).
		void DeleteParked(RemotePlayer& a_player)
		{
			Refresh(a_player.parkedCopy, a_player.id, "parked frame copy");  // one the engine unloaded is forgotten, its record dropped
			if (const auto copy = a_player.parkedCopy.get()) {
				switch (LeaveOf(copy.get())) {
				case FriendFrame::Leave::kRelease:
					REX::INFO("RemotePlayers: someone here is in player {}'s parked frame copy {:08X}; leaving it", a_player.id, copy->GetFormID());
					SaveGuard::Release(copy->GetFormID());
					break;
				case FriendFrame::Leave::kWait:
					if (despawning) {
						// A save or load: kept where it is, as it is, and saved with the one in it (a load takes it with the
						// old world). Let go of, a copy would be placed again after the save where they stand.
						REX::INFO("RemotePlayers: player {}'s parked frame copy {:08X} is kept through the save or load; someone is being sent out of it", a_player.id, copy->GetFormID());
						return;
					}
					WaitForSendOut(copy.get(), a_player.parkedPlacedAt);
					break;
				case FriendFrame::Leave::kBury:
					BuryFrame(copy.get(), a_player.parkedPlacedAt);
					break;
				}
			}
			a_player.parkedCopy = {};
			a_player.parkedCollisionOff = nullptr;
		}

		void UpdateParked(RemotePlayer& a_player, RE::Actor* a_standIn, const RE::TESObjectCELL* a_localCell, const RE::PlayerCharacter* a_us, bool a_loading, Clock::time_point a_now)
		{
			const auto& parked = a_player.parked;
			const auto  base = parked && !a_player.powerArmorOn ? RE::TESForm::GetFormByID<RE::TESFurniture>(parked->base) : nullptr;
			ArmorFrames::ParkFacts facts;
			facts.told = Equipment::IsPowerArmorFrame(base);
			if (facts.told) {
				facts.inView = InView(*parked, a_localCell, a_us, a_loading);
				facts.oursThere = OursThere(a_player.id, *parked);
				facts.taken = a_player.parkedTaken == parked;
				// As for the copy Spawns shares of a frame their game made (whose withholding leaves oursThere false here):
				// none stands in our player's way out of the frame a loaded save had them in (FrameLoans::KeepsClear).
				facts.keptClear = FrameLoans::KeepsClear({ parked->cell, parked->worldspace, parked->x, parked->y, parked->z });
			}
			const RE::NiPoint3 at = parked ? RE::NiPoint3{ parked->x, parked->y, parked->z } : RE::NiPoint3{};
			const float        heading = parked ? parked->heading : 0.0f;
			const auto         copy = a_player.parkedCopy.get();
			facts.exists = copy != nullptr;
			if (copy) {
				facts.sameBase = facts.told && copy->GetObjectReference() == base;
				facts.occupied = OurFrame(copy.get()) || FrameInUse(copy.get());
				facts.loaded = copy->Get3D() != nullptr;
				if (const auto cell = copy->GetParentCell(); cell && parked) {
					facts.samePlace = cell->IsInterior() ? parked->cell == cell->GetFormID() :
					                                       parked->cell == 0 && cell->worldSpace && parked->worldspace == cell->worldSpace->GetFormID();
				}
				facts.distance = parked ? copy->data.location.GetDistance(at) : 0.0f;
				facts.turn = parked ? StandInHold::AngleBetween(copy->data.angle.z, heading) : 0.0f;
				facts.sincePlaced = a_now - a_player.parkedPlacedAt;
			}
			// The copy their stand-in left as they got out (LeaveArmor), when their status told where the frame stands
			// only after that: it is moved there rather than another placed.
			if (const auto left = a_player.frame.get(); facts.told && left && !WornFrame(a_player)) {
				const bool engaged = a_standIn && Equipment::PowerArmorFrameOf(a_standIn).get() == left.get();
				facts.leftCopy = !engaged && left->GetObjectReference() == base && !OurFrame(left.get()) && !FrameInUse(left.get());
			}

			auto park = ArmorFrames::ChoosePark(facts);
			if (copy && BeingSentOut(copy.get())) {
				park = ArmorFrames::Park::kNone;  // as for the left copy (UpdatePowerArmor)
			}
			switch (park) {
			case ArmorFrames::Park::kNone:
				break;
			case ArmorFrames::Park::kPlace:
				{
					const auto interior = parked->cell ? RE::TESForm::GetFormByID<RE::TESObjectCELL>(parked->cell) : nullptr;
					const auto world = parked->cell ? nullptr : RE::TESForm::GetFormByID<RE::TESWorldSpace>(parked->worldspace);
					const auto handle = PlaceCopy(base, interior, world, at, heading);
					if (!handle) {
						break;
					}
					a_player.parkedCopy = handle;
					a_player.parkedPlacedAt = a_now;
					a_player.parkedCollisionOff = nullptr;
					++parkedPlaced;
					REX::INFO("RemotePlayers: player {} left their frame (base {:08X}, ref {:08X}) at ({:.0f},{:.0f},{:.0f}) in {:08X}; a copy stands there", a_player.id, parked->base, parked->ref, at.x, at.y, at.z,
						parked->cell ? parked->cell : parked->worldspace);
				}
				break;
			case ArmorFrames::Park::kAdopt:
				{
					const auto left = a_player.frame.get();
					REX::INFO("RemotePlayers: player {}'s frame copy {:08X}, left where their stand-in stood, is moved {:.0f} units to where their frame stands", a_player.id, left->GetFormID(), left->data.location.GetDistance(at));
					a_player.parkedCopy = a_player.frame;
					a_player.parkedPlacedAt = a_player.framePlacedAt;
					a_player.parkedCollisionOff = a_player.frameCollisionOff;
					a_player.frame = {};
					a_player.frameCollisionOff = nullptr;
					++parkedPlaced;
				}
				break;
			case ArmorFrames::Park::kMove:
				if (facts.distance > 10.0f) {
					REX::INFO("RemotePlayers: player {}'s parked frame copy {:08X} is moved {:.0f} units to where their frame stands", a_player.id, copy->GetFormID(), facts.distance);
				}
				copy->data.location.x = at.x;
				copy->data.location.y = at.y;
				copy->data.location.z = at.z;
				copy->data.angle = { 0.0f, 0.0f, heading };
				copy->Update3DPosition(true);
				break;
			case ArmorFrames::Park::kShow:
				SetShown(copy.get(), true);
				SetCollision(a_player.parkedCollisionOff, copy.get(), NobodyIn(copy.get()));
				break;
			case ArmorFrames::Park::kReplace:
				REX::INFO("RemotePlayers: player {}'s parked frame copy {:08X} (3d={}) is {:.0f} units from where their frame stands{}; placing it again", a_player.id, copy->GetFormID(), facts.loaded, facts.distance,
					!facts.sameBase ? ", of another frame" : facts.samePlace && !*facts.samePlace ? ", in another place" : "");
				DeleteParked(a_player);
				break;
			case ArmorFrames::Park::kDelete:
				REX::INFO("RemotePlayers: player {}'s parked frame copy {:08X} goes: {}", a_player.id, copy->GetFormID(),
					!facts.told ? "they are in their armor, or left no frame" : facts.oursThere ? "our own copy of that frame, or the one their game shares, stands there" :
					!facts.inView ? "it is out of our sight" : "it stands in our player's way out of the frame a loaded save had them in, until they are out");
				DeleteParked(a_player);
				break;
			case ArmorFrames::Park::kAbandon:
				REX::INFO("RemotePlayers: someone here got into player {}'s parked frame copy {:08X}; it is theirs now", a_player.id, copy->GetFormID());
				SaveGuard::Release(copy->GetFormID());
				a_player.parkedTaken = parked;
				a_player.parkedCopy = {};
				a_player.parkedCollisionOff = nullptr;
				break;
			case ArmorFrames::Park::kDropLeft:
				REX::INFO("RemotePlayers: player {} left their frame where our own copy of it stands; the copy left where their stand-in stood goes", a_player.id);
				DeleteFrame(a_player, a_standIn);
				break;
			}
		}

		static_assert(std::to_underlying(RE::TESObjectCELL::CELL_STATE::kNotLoaded) == std::to_underlying(StandInRange::CellState::kNotLoaded));
		static_assert(std::to_underlying(RE::TESObjectCELL::CELL_STATE::kUnloading) == std::to_underlying(StandInRange::CellState::kUnloading));
		static_assert(std::to_underlying(RE::TESObjectCELL::CELL_STATE::kLoadingData) == std::to_underlying(StandInRange::CellState::kLoadingData));
		static_assert(std::to_underlying(RE::TESObjectCELL::CELL_STATE::kLoading) == std::to_underlying(StandInRange::CellState::kLoading));
		static_assert(std::to_underlying(RE::TESObjectCELL::CELL_STATE::kLoaded) == std::to_underlying(StandInRange::CellState::kLoaded));
		static_assert(std::to_underlying(RE::TESObjectCELL::CELL_STATE::kDetaching) == std::to_underlying(StandInRange::CellState::kDetaching));
		static_assert(std::to_underlying(RE::TESObjectCELL::CELL_STATE::kAttachQueued) == std::to_underlying(StandInRange::CellState::kAttachQueued));
		static_assert(std::to_underlying(RE::TESObjectCELL::CELL_STATE::kAttaching) == std::to_underlying(StandInRange::CellState::kAttaching));
		static_assert(std::to_underlying(RE::TESObjectCELL::CELL_STATE::kAttached) == std::to_underlying(StandInRange::CellState::kAttached));

		// A friend's stand-in as StandInRange looks at it: its cell, as the engine has it, and whether its 3D is in.
		std::optional<StandInRange::StandIn> StandInOf(RE::Actor* a_actor, const RE::TESObjectCELL* a_localCell)
		{
			if (!a_actor) {
				return std::nullopt;
			}
			StandInRange::StandIn standIn;
			const auto cell = a_actor->GetParentCell();
			standIn.inOurCell = cell == a_localCell;
			standIn.inCell = cell != nullptr;
			if (cell) {
				standIn.interior = cell->IsInterior();
				standIn.state = static_cast<StandInRange::CellState>(std::to_underlying(cell->cellState));
				if (const auto coords = cell->IsExterior() ? cell->GetCoordinates() : nullptr) {
					standIn.x = coords->cellX;
					standIn.y = coords->cellY;
				}
			}
			standIn.has3D = a_actor->Get3D() != nullptr;
			return standIn;
		}

		// What a stand-in's combat is against.
		StandInCalm::Foe FoeOf(const RE::Actor* a_actor, const RE::PlayerCharacter* a_us)
		{
			const auto target = a_actor->currentCombatTarget.get();
			if (!target) {
				return StandInCalm::Foe::kNobody;
			}
			if (target.get() == a_us) {
				return StandInCalm::Foe::kUs;
			}
			return Puppets::IsPuppet(target.get()) ? StandInCalm::Foe::kStandIn : StandInCalm::Foe::kOther;
		}

		// A stand-in never fights us or another stand-in (StandInCalm): it runs no AI, so a fight the engine starts on
		// it (our punch, our stray shot) never ends, and kept us in combat for good. Its anger with us is cleared, and
		// such a fight is ended on it and on everyone in it with it (the console's stopcombatalarm on it). For a
		// stand-in in use (a_track its player's) and one kept in the graveyard for the player's conversation alike
		// (a_track the grave's): that one stands for up to a minute, hidden, with the same AI off.
		void KeepCalm(StandInCalm::Track& a_track, std::uint32_t a_playerId, RE::Actor* a_actor, const RE::PlayerCharacter* a_us, Clock::time_point a_now)
		{
			using enum RE::Actor::BOOL_FLAGS;
			const bool               inCombat = a_actor->IsInCombat();
			const StandInCalm::Facts facts{
				.inCombat = inCombat,
				.target = inCombat ? FoeOf(a_actor, a_us) : StandInCalm::Foe::kNobody,
				.angry = a_actor->boolFlags.any(kAngryWithPlayer, kAttackOnSight),
			};
			const auto calm = StandInCalm::Frame(a_track, ours, facts, a_now);
			if (calm.forgive) {
				a_actor->boolFlags.reset(kAngryWithPlayer, kAttackOnSight);
			}
			if (!calm.stop) {
				return;
			}
			a_actor->StopCombat();
			ConsoleQueue::Run(std::format("{:08X}.stopcombatalarm", a_actor->GetFormID()));
			++calmed;
			if (MoveSync::Loggable(a_track.stops)) {
				REX::INFO("RemotePlayers: player {} stand-in {:08X} was in combat with {}; ended it ({} on this stand-in)", a_playerId, a_actor->GetFormID(),
					facts.target == StandInCalm::Foe::kUs ? "us" : "another stand-in", a_track.stops);
			}
		}

		// Someone besides a stand-in is in combat with us: a real fight, which is left alone.
		bool RealFoe(const RE::PlayerCharacter* a_us)
		{
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return true;
			}
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (!actor || actor.get() == a_us || actor->IsDead(false) || Puppets::IsPuppet(actor.get()) || !actor->IsInCombat()) {
					continue;
				}
				if (actor->currentCombatTarget.get().get() == a_us) {
					return true;
				}
			}
			return false;
		}

		// We are still in combat a moment after a stand-in's fight with us was ended, and nothing real fights us: the
		// combat it left us in is ended too (the console's stopcombatalarm on us), once (StandInCalm::OursDue).
		void KeepUsCalm(RE::PlayerCharacter* a_us, Clock::time_point a_now)
		{
			if (!a_us || !ours.stoppedAt) {
				return;
			}
			const bool inCombat = a_us->IsInCombat();
			if (StandInCalm::OursDue(ours, inCombat, inCombat && RealFoe(a_us), a_now)) {
				ConsoleQueue::Run(std::format("{:08X}.stopcombatalarm", a_us->GetFormID()));
				REX::INFO("RemotePlayers: we were still in combat after a stand-in's fight with us was ended, with nobody else fighting us; ended ours ({} so far)", ours.clears);
			}
		}

		// The default stand-in bases: settlers with a fixed look and no factions, one per sex.
		using RemoteEdits::FEMALE_SETTLER;
		using RemoteEdits::MALE_SETTLER;

		RE::Actor* Spawn(RemotePlayer& a_player, const Protocol::PlayerState& a_state, RE::TESObjectCELL* a_localCell)
		{
			// The look the player picked, when it is one we place (a settler, or our own default): any other NPC
			// would bring its scripts and factions into our world on their word, so they are shown as our default.
			// Plain (StandInDraw.h): one of theirs after another stayed unseen, so this one is our default settler of their sex, with
			// nothing of what the ones before took over: not the look they picked, not the ini's base, not the copy that wears their
			// face, not their LooksMenu data.
			const bool plain = a_player.draw.plain;
			const auto look = plain ? 0 : RemoteEdits::LookToPlace(a_player.appearance, Config::Get().puppetBaseForm);
			if (a_player.appearance && !look && !plain && !a_player.appearanceWarned) {
				a_player.appearanceWarned = true;
				REX::WARN("RemotePlayers: player {} asked to look like NPC {:08X}, which is not a settler or our default; using the default", a_player.id, a_player.appearance);
			}
			auto npc = look ? RE::TESForm::GetFormByID<RE::TESNPC>(look) : nullptr;
			if (!npc) {
				auto baseID = plain ? FEMALE_SETTLER : Config::Get().puppetBaseForm;
				// With their face known, the base is a settler of their sex (unless the ini picked another base).
				if (a_player.face && baseID == FEMALE_SETTLER && !a_player.face->female) {
					baseID = MALE_SETTLER;
				}
				npc = RE::TESForm::GetFormByID<RE::TESNPC>(baseID);
				if (!npc) {
					REX::ERROR("RemotePlayers: puppet base form {:08X} is not an NPC", baseID);
					return nullptr;
				}
			}
			// Their own face, hair and body shape on a copy of that base (made once per look): with their own head, which
			// the engine builds as the stand-in loads, unless that was given up for them (faceFallback; see FaceWatch).
			if (a_player.face && !a_player.faceTried && !plain) {
				a_player.faceTried = true;
				auto       parts = a_player.faceFallback ? Face::BODY_ONLY : Face::Parts();
				const auto made = Face::MakeBase(npc, *a_player.face, parts);
				a_player.faceBaseId = made ? made->GetFormID() : 0;
				a_player.faceOwnHead = made && Face::OwnHead(parts);
			}
			if (a_player.faceBaseId && !plain) {
				const auto faceBase = RE::TESForm::GetFormByID<RE::TESNPC>(a_player.faceBaseId);
				if (faceBase && (!a_player.faceOwnHead || Face::MarkCopy(faceBase))) {
					npc = faceBase;
				} else {
					a_player.faceBaseId = 0;  // gone with a load: made again next time
					a_player.faceTried = false;
					a_player.faceOwnHead = false;
				}
			}

			RE::NEW_REFR_DATA data;
			data.location = { a_state.x, a_state.y, a_state.z };
			data.direction = { 0.0f, 0.0f, a_state.heading };
			data.object = npc;
			data.interior = a_localCell->IsInterior() ? a_localCell : nullptr;
			data.world = a_localCell->IsInterior() ? nullptr : a_localCell->worldSpace;
			data.clearStillLoadingFlag = true;

			const auto handle = EngineRefs::CreateReferenceAtLocation(data);
			const auto ref = handle.get();
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				REX::ERROR("RemotePlayers: failed to spawn puppet for player {}", a_player.id);
				return nullptr;
			}

			Puppets::Register(actor);
			SaveGuard::Track(actor);
			SaveGuard::KeepUnpromoted(actor);
			// Enemies treat the stand-in like the player (it's what NPCs in this world can attack), hitting it isn't a
			// crime, and it neither turns on us when we hit it nor starts or joins a fight (StandInCalm).
			for (const auto& command : StandInCalm::SetupCommands(actor->GetFormID())) {
				ConsoleQueue::Run(command);
			}
			if (const auto values = RE::ActorValue::GetSingleton()) {
				const auto owner = static_cast<RE::ActorValueOwner*>(actor);
				if (values->aggression) {
					owner->SetActorValue(*values->aggression, StandInCalm::AGGRESSION);
				}
				if (values->assistance) {
					owner->SetActorValue(*values->assistance, StandInCalm::ASSISTANCE);
				}
				// Health enough that no one frame's blows put it down: its own (a settler's, about 100 to 190) went in one burst
				// of an arena robot's fire, so the essential stand-in fell and was stood up again, up to 7 times a minute (rig,
				// 2026-11-23). Kept full every update (Puppets), it never shows: its name tag is its friend's health, and what a
				// hit on it sends its friend is the hit's own damage, not what it took off this.
				if (values->health) {
					owner->SetActorValue(*values->health, STAND_IN_HEALTH);
				}
			}
			// Their LooksMenu body sliders and overlays, when both games have LooksMenu (LooksMenu keeps them by reference,
			// not on the base: so on each stand-in).
			if (a_player.face && !plain) {
				LooksMenu::Apply(actor, a_player.face->female, a_player.face->bodyMorphs, a_player.face->overlays);
			}

			REX::INFO("RemotePlayers: spawned {} for player {}{}", RefTag::Of<RE::TESObjectREFR>(actor), a_player.id, plain ? " (plain: the default settler, without their face and body)" : "");
			return actor;
		}
	}

	void Add(std::uint32_t a_id, std::string a_name, std::uint32_t a_appearance)
	{
		// A reused ID is a new player: start from scratch (old snapshots would hide their states).
		Remove(a_id);
		auto& player = players[a_id];
		if (player.knownAt == Clock::time_point{}) {
			player.knownAt = Clock::now();
		}
		player.id = a_id;
		player.name = std::move(a_name);
		player.appearance = a_appearance;
		if (a_appearance) {
			looks.insert(a_appearance);
		}
	}

	void Rename(std::uint32_t a_id, std::string a_name)
	{
		if (const auto it = players.find(a_id); it != players.end()) {
			it->second.name = std::move(a_name);  // the tag follows on the next Update (NameTag differs from shownName)
		}
	}

	void Remove(std::uint32_t a_id)
	{
		if (const auto it = players.find(a_id); it != players.end()) {
			DeleteActor(it->second);
			DeleteParked(it->second);
			ShowOriginal(it->second);
			players.erase(it);
		}
	}

	void RemoveAll()
	{
		for (auto& [id, player] : players) {
			DeleteActor(player);
			DeleteParked(player);
			ShowOriginal(player);
		}
		players.clear();
		BuryWaitedOut();  // with nobody to keep them for, left to whoever is in them
		Equipment::SetTransfersKeptOut({});
	}

	namespace
	{
		void TakeState(std::uint32_t a_id, const Protocol::PlayerState& a_state)
		{
			const auto it = players.find(a_id);
			if (it == players.end()) {
				return;  // state for a player we haven't been told about yet
			}
			if (!it->second.states.Push(a_state, Clock::now())) {
				return;
			}
			if (it->second.place.beyond) {
				REX::INFO("RemotePlayers: player {} is in a place our game has again", a_id);
			}
			it->second.place.Placed();  // a place we have: back from wherever our game lacked, all at once
			if (it->second.wornAtWanted) {
				TakeWornAt(it->second, a_state);  // they got into a pre-placed frame before we had a recent state of theirs
			}
		}

		// Dev: friends' states held back as a worse connection would (NetSim.h, dev command `netsim`), let in each frame.
		NetSim::Line<std::pair<std::uint32_t, Protocol::PlayerState>> netSim;

		void ReleaseNetSim(Clock::time_point a_now)
		{
			netSim.Release(a_now, [](const auto& a_held) { TakeState(a_held.first, a_held.second); });
		}
	}

	void PushState(std::uint32_t a_id, const Protocol::PlayerState& a_state)
	{
		if (netSim.settings.Active()) {
			netSim.Push({ a_id, a_state }, Clock::now());
			return;
		}
		TakeState(a_id, a_state);
	}

	void NoteUnplaced(std::uint32_t a_id)
	{
		const auto it = players.find(a_id);
		if (it == players.end()) {
			return;
		}
		if (!it->second.place.beyond) {
			REX::INFO("RemotePlayers: player {} is in a place our game does not have (a DLC or mod we lack); their stand-in, marker and teleport wait for them to come back", a_id);
		}
		it->second.place.Unplaced();
	}

	void SetNetSim(const NetSim::Settings& a_settings)
	{
		netSim.settings = a_settings;
		if (!a_settings.Active()) {
			netSim.Flush([](const auto& a_held) { TakeState(a_held.first, a_held.second); });
		}
	}

	std::string DescribeNetSim()
	{
		return std::format("{}; waiting={} lost={} spikes={}", netSim.settings.Describe(), netSim.Waiting(), netSim.lost, netSim.spikes);
	}

	void SetFace(std::uint32_t a_id, Protocol::Face a_face)
	{
		const auto it = players.find(a_id);
		if (it == players.end()) {
			return;
		}
		auto& player = it->second;
		if (player.face && *player.face == a_face) {
			return;
		}
		player.face = std::move(a_face);
		player.faceBaseId = 0;  // the old copy stays in memory (forms can't be freed); a new one is made
		player.faceTried = false;
		player.faceOwnHead = false;
		// (faceFallback stays: a new look is no new engine.)
		StandInDraw::Afresh(player.draw);  // a new look gets its chance
		// The stand-in is rebuilt with the new look the next time it's drawn.
		DeleteActor(player);
	}

	void SetEquipment(std::uint32_t a_id, std::vector<std::uint32_t> a_items, std::vector<Protocol::ItemMods> a_mods)
	{
		const auto it = players.find(a_id);
		if (it == players.end()) {
			return;
		}
		// What they have on already changes nothing; a change is put on over what the stand-in wears (see Update).
		StandInGear::Report(it->second.gear, std::move(a_items), std::move(a_mods));
	}

	std::vector<Info> List()
	{
		std::vector<Info> out;
		for (const auto& [id, remote] : players) {
			Info info{ id, remote.name, std::nullopt, GetActor(remote), remote.menu };
			if (!remote.states.snapshots.empty()) {
				// Not while they are somewhere our game lacks: that state is where they were.
				info.state = remote.place.Where(std::optional{ remote.states.snapshots.back().state });
			}
			info.unreachable = remote.place.beyond;
			info.statusAt = remote.statusAt;
			out.push_back(std::move(info));
		}
		return out;
	}

	bool Any()
	{
		return !players.empty();
	}

	bool Has(std::uint32_t a_id)
	{
		return a_id != 0 && players.contains(a_id);
	}

	std::string NameOf(std::uint32_t a_id)
	{
		const auto it = players.find(a_id);
		return it != players.end() ? it->second.name : std::string{};
	}

	void SetHealth(std::uint32_t a_id, std::uint8_t a_percent, bool a_downed)
	{
		if (const auto it = players.find(a_id); it != players.end()) {
			it->second.health = a_percent;
			it->second.downed = a_downed;
		}
	}

	void PlayShot(std::uint32_t a_id, std::uint32_t a_sound, const ShotAim::Sent& a_aim, std::uint32_t a_projectile)
	{
		if (const auto it = players.find(a_id); it != players.end()) {
			WeaponFire::PlayShot(GetActor(it->second), a_sound, a_aim, a_projectile);
		}
	}

	void PlayAction(std::uint32_t a_id, std::uint8_t a_action)
	{
		const auto it = players.find(a_id);
		if (it == players.end()) {
			return;
		}
		auto& player = it->second;
		if (a_action == Protocol::ShotAction::kLightOn || a_action == Protocol::ShotAction::kLightOff) {
			player.lightOn = a_action == Protocol::ShotAction::kLightOn;
			return;  // Update() keeps the light with the stand-in
		}
		const auto actor = GetActor(player);
		// A drink from water: the stand-in's update asks its graph in and out of it (Puppets::SetDrinking).
		if (a_action == Protocol::ShotAction::kDrinkStart || a_action == Protocol::ShotAction::kDrinkStop) {
			if (actor) {
				Puppets::SetDrinking(actor, a_action == Protocol::ShotAction::kDrinkStart);
			}
			return;
		}
		// The grenade the stand-in shows and throws is the one the owner holds; the last replayed
		// throw spent the one it had.
		if (a_action == Protocol::ShotAction::kThrow && player.gear.has) {
			Equipment::HoldThrowable(actor, player.gear.items);
		}
		// A draw or holster asked while the throw plays is one its graph cannot take (DrawMatch): asked once it has played.
		if (a_action == Protocol::ShotAction::kThrow && actor) {
			Puppets::HoldDraw(actor, DrawMatch::THROW_HOLD);
		}
		WeaponFire::PlayAction(actor, a_action);
	}

	std::uint32_t PlayerIdFor(std::uint32_t a_actorFormId)
	{
		for (const auto& [id, remote] : players) {
			if (remote.registered && remote.registeredId == a_actorFormId) {
				return id;
			}
		}
		return 0;
	}

	bool Silent(std::uint32_t a_id)
	{
		const auto it = players.find(a_id);
		return it != players.end() && it->second.silent;
	}

	bool IsStandInBase(std::uint32_t a_base)
	{
		if (!a_base) {
			return false;
		}
		if (a_base == FEMALE_SETTLER || a_base == MALE_SETTLER || a_base == Config::Get().puppetBaseForm) {
			return true;
		}
		// The ini's iMyAppearance is not one: it is only sent to friends, never placed here.
		if (!looks.contains(a_base)) {
			return false;
		}
		// Earlier versions placed any look that was an NPC here and not a unique one: their stand-ins may be in a
		// save still, and are recognised as ours to clear away (Spawn now places only the settlers or our default).
		const auto npc = RE::TESForm::GetFormByID<RE::TESNPC>(a_base);
		return npc && !npc->IsUnique();
	}

	void DespawnAll(bool a_save)
	{
		// A frame of ours hidden while a friend wears theirs stays hidden: only its 3D was touched, which no save keeps.
		// Shown here, it stood in the world again until the next check put it away, and counted as hidden anew.
		// Before a save, a stand-in that can stays where it is, with its frame copies and light, kept out of the save all the
		// same (KeepThroughSave); the others go as before a load, and are placed again after the save.
		despawning = true;
		std::uint32_t kept = 0;
		for (auto& [id, player] : players) {
			if (a_save && KeepThroughSave(player)) {
				++kept;
			} else {
				DeleteActor(player);
			}
			if (!a_save) {
				player.foes.Clear();  // a load takes the world they fought in: nobody is turned on the stand-in placed after it
			}
			if (!a_save || !KeepParkedThroughSave(player)) {
				DeleteParked(player);  // placed again after the save, where their frame still stands
			}
		}
		despawning = false;
		if (a_save && !players.empty()) {
			REX::INFO("RemotePlayers: {} of {} friend(s)' stand-ins stay in the world through the save, kept out of it", kept, players.size());
		}
		// A copy someone was being sent out of: buried now if they are out (an empty one is never saved), else kept as it
		// is and saved with them, the frame they wear.
		BuryWaitedOut();
		// Marked for deletion earlier and still there: kept out of the save too. (Before the graveyard is
		// flushed, so the ones it adds now are not excluded twice.) The engine frees a reference marked for deletion only
		// when its cell unloads or a load lets go of it, so one stays held, its record dropped, through the saves in
		// between: each is logged once, at the first save that finds it so, and the rest are only counted.
		std::uint32_t heldBefore = 0;
		std::erase_if(deleting, [&](Deleting& a_deleting) {
			const auto ref = a_deleting.ref.get();
			switch (DeferredDelete::OutcomeOf(ref != nullptr, ref && ref->IsDeleted(), a_deleting.told)) {
			case DeferredDelete::Outcome::kGone:
				REX::INFO("SaveFlush: {:08X}, marked for deletion before, is gone", a_deleting.id);
				LetGoOfLost(a_deleting.id);
				return true;
			case DeferredDelete::Outcome::kNotMarked:
				REX::WARN("SaveFlush: {} was marked for deletion before, but is not deleted", RefTag::Of(ref.get()));
				break;
			case DeferredDelete::Outcome::kHeld:
				REX::INFO("SaveFlush: {} was marked for deletion before; the engine still holds it, freed when its cell unloads or a load comes", RefTag::Of(ref.get()));
				break;
			case DeferredDelete::Outcome::kQuiet:
				break;
			}
			a_deleting.told = true;
			++heldBefore;
			SaveGuard::Exclude(ref.get());
			return false;
		});
		if (heldBefore > 0) {
			REX::INFO("SaveFlush: {} reference(s) marked for deletion at earlier saves are still held by the engine, their records dropped", heldBefore);
		}
		// Before a save: whatever still stands in the graveyard is disabled now, and deleted by Update once
		// DeferredDelete::MayDelete lets it (one disabled long enough ago goes now). Disabled and deleted in one
		// step here, the physics jobs of the frames after the save still handled a collision with the freed
		// stand-in and crashed (CharacterCollisionHandler -> Actor::GetDesiredProcessLevel -> Get3D, VM
		// 2026-10-20, on `save` with a friend's stand-in just respawned beside the player). A reference whose 3D
		// is still loading is left alone: deleting it crashes the loader when it finishes. None of them may be
		// written into the save, deleted or not (a stand-in saved as deleted comes back from the save in no
		// cell, and every later save crashed on it): Exclude drops each one's record. A stand-in kept for the
		// player's conversation goes too: should it be the speaker, Dialogue ends the conversation it leaves open.
		const auto now = Clock::now();
		std::erase_if(graveyard, [&](Grave& a_grave) {
			const auto ref = a_grave.actor.get();
			if (!ref) {
				return Lost(a_grave, now, true);  // looked up by its id, as in the graveyard
			}
			if (!a_grave.disabledAt && !SafeToDisable(a_grave, ref.get(), now)) {
				REX::INFO("SaveFlush: {} left alone, its 3D is still loading or settling", RefTag::Of(ref.get()));
				SaveGuard::Exclude(ref.get());
				return false;
			}
			if (!a_grave.disabledAt) {
				Disable(a_grave, ref.get(), now);
			}
			++flushedBeforeSave;
			if (!DeferredDelete::MayDelete(now - *a_grave.disabledAt)) {
				REX::INFO("SaveFlush: {} disabled; deleted after the save", RefTag::Of(ref.get()));
				SaveGuard::Exclude(ref.get());
				return false;
			}
			REX::INFO("SaveFlush: {} marked for deletion", RefTag::Of(ref.get()));
			ref->SetDelete(true);
			SaveGuard::Exclude(ref.get());
			deleting.push_back({ a_grave.actor, a_grave.id });
			return true;
		});
	}

	bool OnItsWayOut(const RE::TESObjectREFR* a_ref)
	{
		if (!a_ref) {
			return false;
		}
		// By id too: a reference marked for deletion may no longer resolve through its handle while the engine still holds it.
		const auto id = a_ref->GetFormID();
		const auto is = [&](const RE::ObjectRefHandle& a_handle, std::uint32_t a_id) { return a_id == id || a_handle.get().get() == a_ref; };
		// And one the lists let go of as its handle failed, its form still there (LetGoOfLost).
		return std::ranges::any_of(graveyard, [&](const Grave& a_grave) { return is(a_grave.actor, a_grave.id); }) ||
		       std::ranges::any_of(deleting, [&](const Deleting& a_deleting) { return is(a_deleting.ref, a_deleting.id); }) ||
		       lostOnWayOut.Has(id, a_ref);
	}

	bool KeepCopyThroughSave(RE::TESObjectREFR* a_ref)
	{
		// An actor is judged as one (KeepNpcCopyThroughSave), never as a plain copy.
		if (!a_ref || a_ref->As<RE::Actor>() || !ThroughSave::Stays(CopyFacts(a_ref))) {
			return false;
		}
		// A frame copy stays only when nobody else is in it and nobody is being sent out of it, as for a friend's own (see
		// Discard: the others are left or waited on, never buried).
		if (Equipment::IsPowerArmorFrame(a_ref->GetObjectReference()) && !FrameStays(a_ref, nullptr)) {
			return false;
		}
		return SaveGuard::KeepThroughSave(a_ref);
	}

	bool KeepNpcCopyThroughSave(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return false;
		}
		const auto facts = ActorFacts(a_actor);
		if (!ThroughSave::Stays(ThroughSave::Holder::kNpcCopy, facts)) {
			++npcCopiesNotKept;
			REX::INFO("RemotePlayers: our copy {:08X} of a friend's NPC is taken out for the save (there={} disabled={} in a cell={} ours={} seated={} talking={} in a frame={})",
				a_actor->GetFormID(), facts.there, facts.disabled, facts.anchored, facts.ours, facts.seated, facts.talking, facts.inFrame);
			return false;
		}
		if (!SaveGuard::KeepThroughSave(a_actor)) {
			++npcCopiesNotKept;
			return false;
		}
		return true;
	}

	void Discard(RE::ObjectRefHandle a_ref, Clock::time_point a_placedAt)
	{
		// A frame copy (Spawns' copy of a friend's frame) goes as every frame of ours does: one taken over from the parked
		// copy may be the stand-in's own, which the engine promoted when it got into it (BuryFrame).
		if (const auto ref = a_ref.get(); ref && Equipment::IsPowerArmorFrame(ref->GetObjectReference())) {
			switch (LeaveOf(ref.get())) {
			case FriendFrame::Leave::kRelease:
				REX::INFO("RemotePlayers: someone here is in frame copy {:08X}; leaving it", ref->GetFormID());
				SaveGuard::Release(ref->GetFormID());
				break;
			case FriendFrame::Leave::kWait:
				WaitForSendOut(ref.get(), a_placedAt);  // nothing buries a copy with anyone in it (see DeleteFrame)
				break;
			case FriendFrame::Leave::kBury:
				BuryFrame(ref.get(), a_placedAt);
				break;
			}
			return;
		}
		Bury({ .actor = a_ref, .spawnedAt = a_placedAt });
	}

	RE::ObjectRefHandle PlaceFrameCopy(std::uint32_t a_base, RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_at, float a_heading)
	{
		const auto base = RE::TESForm::GetFormByID<RE::TESFurniture>(a_base);
		if (!a_cell || !Equipment::IsPowerArmorFrame(base)) {
			return {};
		}
		return PlaceCopy(base, a_cell->IsInterior() ? a_cell : nullptr, a_cell->IsInterior() ? nullptr : a_cell->worldSpace, a_at, a_heading);
	}

	RE::ObjectRefHandle TakeParkedCopy(std::uint32_t a_owner, std::uint32_t a_base, const RemoteEdits::Spot& a_spot)
	{
		const auto it = players.find(a_owner);
		if (it == players.end()) {
			return {};
		}
		auto&      player = it->second;
		const auto copy = player.parkedCopy.get();
		const auto base = copy && !copy->IsDeleted() ? copy->GetObjectReference() : nullptr;
		if (!base || base->GetFormID() != a_base || OurFrame(copy.get()) || FrameInUse(copy.get())) {
			return {};
		}
		const auto from = DistanceFrom(copy.get(), { a_spot.cell, a_spot.worldspace, { a_spot.x, a_spot.y, a_spot.z } });
		if (!from || !(*from <= ArmorFrames::ORIGINAL_RADIUS)) {
			return {};
		}
		// Drawn and solid from now on, as a copy just placed is (solid once nobody stands in it).
		SetShown(copy.get(), true);
		RestoreCollision(player.parkedCollisionOff, copy.get());
		REX::INFO("RemotePlayers: player {}'s parked frame copy {:08X} is now our copy of the frame their game shares", a_owner, copy->GetFormID());
		const auto handle = player.parkedCopy.handle;
		player.parkedCopy = {};
		player.parkedCollisionOff = nullptr;
		return handle;
	}

	namespace
	{
		// Copies let go of by what held them (the friend leaving, their game sharing the frame again, a copy placed anew, a
		// save) while someone our game sends out was in them (FriendFrame::Leave::kWait): still ours, our player still kept
		// out and the one in them still sent out, and buried once nobody is in them (BuryWaitedOut).
		struct WaitingCopy
		{
			RE::ObjectRefHandle handle;
			std::uint32_t       id = 0;
			std::uint32_t       owner = 0;  // the friend whose copy it was (FriendFrame::Facts::waitingFor)
			Clock::time_point   placedAt{};
		};
		std::vector<WaitingCopy> waitingOut;
		std::uint32_t            copiesWaited = 0;  // let go of while someone was being sent out of them

		// A copy kept through a save, with the companion being sent out of it saved wearing it (Spawns::DiscardCopies,
		// DespawnAll): noted as it is kept, written into that save's co-save (SaveRecord), and read back only with it
		// (LoadRecord): its companion wears the copy still, so it is waited on again (see OnGameLoaded). keptNow is what the
		// save or load coming now keeps; the save's is kept as keptAtSave (BeforeSave).
		std::vector<FriendFrame::KeptCopy> keptNow;
		std::vector<FriendFrame::KeptCopy> keptAtSave;
		std::vector<FriendFrame::KeptCopy> keptLoaded;  // what the save being loaded says; used (and let go of) by OnGameLoaded

		std::uint32_t WaitingFor(RE::TESObjectREFR* a_frame)
		{
			const auto it = std::ranges::find_if(waitingOut, [&](const WaitingCopy& a_waiting) { return a_waiting.handle.get().get() == a_frame; });
			return it != waitingOut.end() ? it->owner : 0;
		}

		struct FrameFriend
		{
			std::uint32_t owner = 0;     // the friend whose frame it is, when our player is kept out of it (KeptOutFor)
			const char*   kind = "";     // which copy of ours it is
		};

		FrameFriend FriendOf(RE::TESObjectREFR* a_frame)
		{
			FriendFrame::Facts facts;
			facts.ours = OurFrame(a_frame);
			facts.quest = a_frame->extraList && a_frame->extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
			facts.created = a_frame->IsCreated();
			for (const auto& [id, player] : players) {
				if (player.parkedCopy.get().get() == a_frame) {
					facts.parkedFor = id;
				}
				if (player.frame.get().get() == a_frame) {
					facts.leftFor = id;
				}
			}
			facts.sharedBy = Spawns::FrameCopyOwnerOf(a_frame->GetFormID());
			facts.waitingFor = WaitingFor(a_frame);
			return { FriendFrame::KeptOutFor(facts), facts.parkedFor ? "parked" : facts.leftFor ? "their stand-in's" : "their game's" };
		}

		// The furniture the actor is in, or none.
		RE::NiPointer<RE::TESObjectREFR> FurnitureOf(RE::Actor* a_actor)
		{
			const auto middle = a_actor && a_actor->currentProcess ? a_actor->currentProcess->middleHigh : nullptr;
			return middle ? middle->occupiedFurniture.get() : nullptr;
		}

		// The power armor frame the actor is in, or none: the one the engine has them in (ExtraPowerArmor's), else the one
		// they sit in as furniture. Once an NPC is all the way in, the engine no longer has them in it as furniture (on
		// the rig a companion ordered in was then never sent out, and the copy it wore was taken for one without its 3D).
		RE::NiPointer<RE::TESObjectREFR> FrameOf(RE::Actor* a_actor)
		{
			if (auto worn = Equipment::PowerArmorFrameOf(a_actor)) {
				return worn;
			}
			auto in = FurnitureOf(a_actor);
			return in && Equipment::IsPowerArmorFrame(in->GetObjectReference()) ? in : nullptr;
		}

		// Whether our game sends this actor out of a frame kept from our player for a_owner (FriendFrame::SendsOut).
		bool SendsOut(RE::Actor* a_actor, std::uint32_t a_owner)
		{
			const auto runner = NpcSync::Owner(a_actor->GetFormID());
			const FriendFrame::Occupant occupant{ .player = a_actor->IsPlayerRef(), .standIn = Puppets::IsPuppet(a_actor),
				.runsHere = runner == 0 || runner == NpcSync::LocalPlayer() };
			return FriendFrame::SendsOut(occupant, a_owner);
		}

		struct SendingOut
		{
			std::uint32_t     frame = 0;  // the frame copy they are in
			Clock::time_point askedAt{};  // when they were last asked to get out
		};
		std::unordered_map<std::uint32_t, SendingOut>        sendingOut;  // actors being sent out of a friend's frame copy
		std::unordered_map<std::uint32_t, Clock::time_point> settling;    // frame copies just got out of, and when
		std::uint32_t                                         othersSentOut = 0;
		std::uint32_t                                         sendOutsFailed = 0;
		std::uint32_t                                         sendOutsHeld = 0;       // not asked: a load was queued (LoadComing)
		std::uint32_t                                         sendOutsDropped = 0;    // cancelled by the VM (a load drops its queued calls)
		std::uint32_t                                         sendOutsAfterLoad = 0;  // ran after a load that came after it was asked
		constexpr auto                                        SEND_OUT_AGAIN = 3s;    // asked again while they are still in it

		// Each load as it comes (BeforeLoad): a send-out asked before one and run after it would have someone of the loaded
		// game out of their own suit (a companion's form ID is the same in every save).
		std::atomic<std::uint32_t> loadsSeen{ 0 };

		// What the VM did with a send-out (told on one of its threads, read on the main thread).
		struct SendOutDone
		{
			std::uint32_t actor = 0;
			std::uint32_t askedAt = 0;  // loadsSeen when it was asked
			std::uint32_t doneAt = 0;   // loadsSeen when the VM ran or cancelled it
			bool          ran = false;
		};
		std::mutex               sendOutLock;
		std::vector<SendOutDone> sendOutsDone;
		constexpr std::size_t    MAX_SEND_OUTS_DONE = 64;

		class SendOutAnswer final :
			public RE::BSScript::IStackCallbackFunctor
		{
		public:
			SendOutAnswer(std::uint32_t a_actor, std::uint32_t a_askedAt) :
				actor(a_actor),
				askedAt(a_askedAt)
			{}

			void CallQueued() override {}
			void CallCanceled() override { Give(false); }
			void StartMultiDispatch() override {}
			void EndMultiDispatch() override {}
			void operator()(RE::BSScript::Variable) override { Give(true); }

		private:
			void Give(bool a_ran)
			{
				if (given.exchange(true)) {
					return;
				}
				std::scoped_lock l{ sendOutLock };
				if (sendOutsDone.size() < MAX_SEND_OUTS_DONE) {
					sendOutsDone.push_back({ actor, askedAt, loadsSeen.load(), a_ran });
				}
			}

			std::uint32_t     actor;
			std::uint32_t     askedAt;
			std::atomic<bool> given{ false };
		};

		// A load is queued (the menu's, a quickload, the console's): it comes before the VM runs a call asked now, so none is.
		bool LoadComing()
		{
			using Task = RE::BGSSaveLoadManager::QUEUED_TASK;
			constexpr auto LOADS = static_cast<std::uint32_t>(std::to_underlying(Task::kLoadMostRecentSave) | std::to_underlying(Task::kQuickLoad) | std::to_underlying(Task::kLoadGame) |
															  std::to_underlying(Task::kSysUtilLoadGame) | std::to_underlying(Task::kMissingContentLoad) | std::to_underlying(Task::kConfirmModsLoad));
			const auto saves = RE::BGSSaveLoadManager::GetSingleton();
			return saves && (saves->queuedTasks & LOADS) != 0;
		}

		void TakeSendOutsDone()
		{
			std::vector<SendOutDone> done;
			{
				std::scoped_lock l{ sendOutLock };
				done.swap(sendOutsDone);
			}
			for (const auto& d : done) {
				if (d.askedAt == d.doneAt) {
					continue;
				}
				if (d.ran) {
					++sendOutsAfterLoad;
					REX::WARN("RemotePlayers: a send-out of {:08X} asked before a load ran after it", d.actor);
				} else {
					++sendOutsDropped;
					REX::INFO("RemotePlayers: a send-out of {:08X} asked before a load was dropped with it", d.actor);
				}
			}
		}

		// Anyone our game runs found in a friend's frame copy (a companion ordered into it) is sent out once they are in:
		// Actor.SwitchToPowerArmor with None, which has them out at once, the frame left standing where it was. Told and
		// counted once each time; asked again while they are still in it (a call made as they finish getting in is lost).
		void SendOutOfFriendsFrames(Clock::time_point a_now)
		{
			TakeSendOutsDone();
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return;
			}
			std::vector<std::uint32_t> stillIn;
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				const auto frame = actor ? FrameOf(actor.get()) : nullptr;
				if (players.empty() || !frame || !Equipment::IsPowerArmorFrame(frame->GetObjectReference()) || !Equipment::InPowerArmor(actor.get()) ||
					!SendsOut(actor.get(), FriendOf(frame.get()).owner)) {
					continue;
				}
				const auto id = actor->GetFormID();
				stillIn.push_back(id);
				const auto [it, fresh] = sendingOut.try_emplace(id);
				it->second.frame = frame->GetFormID();
				if (fresh) {
					static_cast<void>(KeepOutOfFrame(frame.get(), Equipment::FrameAsk::kOther, actor.get()));  // counted, logged and told
					++othersSentOut;
				} else if (a_now - it->second.askedAt < SEND_OUT_AGAIN) {
					continue;
				}
				if (LoadComing()) {
					++sendOutsHeld;  // asked after the load, if they are still in it then
					continue;
				}
				it->second.askedAt = a_now;
				const auto self = Papyrus::BoundObject(actor.get(), "Actor", actor->IsCreated());
				const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> answer{ new SendOutAnswer(id, loadsSeen.load()) };
				const auto none = [](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
					a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 1 };
					a_out[0] = nullptr;  // None: out of the one they are in
				};
				const bool asked = self && Papyrus::CallOn(self, "SwitchToPowerArmor", none, answer);
				if (!asked) {
					++sendOutsFailed;
					REX::WARN("RemotePlayers: could not send {:08X} out of {:08X}", id, frame->GetFormID());
				}
			}
			std::erase_if(sendingOut, [&](const auto& a_entry) {
				if (std::ranges::find(stillIn, a_entry.first) != stillIn.end()) {
					return false;
				}
				settling[a_entry.second.frame] = a_now;
				return true;
			});
			// Left as it is until its 3D is back (FriendFrame::Settling).
			std::erase_if(settling, [&](const auto& a_entry) {
				const auto frame = SaveGuard::LookUp<RE::TESObjectREFR>(a_entry.first);
				const bool back = !frame || frame->IsDeleted() || frame->Get3D() != nullptr;
				return !FriendFrame::Settling(back, a_now - a_entry.second);
			});
		}

		// Someone our game sends out of this copy is in it, getting in, or was asked out of it last frame (whose 3D the
		// engine takes away as they get out, before SendOutOfFriendsFrames sees them out). a_standIn: the stand-in the copy
		// was placed for, never sent out anyway.
		bool SendingOutOf(RE::TESObjectREFR* a_frame, const RE::Actor* a_standIn = nullptr)
		{
			if (!a_frame || !Equipment::IsPowerArmorFrame(a_frame->GetObjectReference())) {
				return false;
			}
			const auto id = a_frame->GetFormID();
			if (std::ranges::any_of(sendingOut, [&](const auto& a_entry) { return a_entry.second.frame == id; })) {
				return true;
			}
			const auto lists = RE::ProcessLists::GetSingleton();
			const auto owner = FriendOf(a_frame).owner;
			if (!lists || owner == 0) {
				return false;
			}
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (actor && actor.get() != a_standIn && FrameOf(actor.get()).get() == a_frame && SendsOut(actor.get(), owner)) {
					return true;
				}
			}
			return false;
		}

		FriendFrame::Leave LeaveOf(RE::TESObjectREFR* a_frame, const RE::Actor* a_standIn)
		{
			return FriendFrame::ChooseLeave({ .ours = OurFrame(a_frame), .sendingOut = SendingOutOf(a_frame, a_standIn), .inUse = FrameInUse(a_frame, a_standIn) });
		}

		// Called while what held the copy still holds it, so the friend it is for is still known.
		void WaitForSendOut(RE::TESObjectREFR* a_frame, Clock::time_point a_placedAt)
		{
			if (WaitingFor(a_frame) != 0) {
				return;
			}
			if (players.empty()) {
				// The session is over (Spawns' copies go after the friends): nobody is sent out any more.
				REX::INFO("RemotePlayers: someone here is in frame copy {:08X} as the session ends; leaving it", a_frame->GetFormID());
				SaveGuard::Release(a_frame->GetFormID());
				return;
			}
			const auto owner = FriendOf(a_frame).owner;
			waitingOut.push_back({ a_frame->GetHandle(), a_frame->GetFormID(), owner, a_placedAt });
			++copiesWaited;
			REX::INFO("RemotePlayers: frame copy {:08X} (player {}'s) stays until the one being sent out of it is out", a_frame->GetFormID(), owner);
		}

		// The copies waited on, once nobody is in them: buried as every copy of ours. With the session over (nobody to
		// keep them for, nobody sent out any more), left to whoever is in them, as the game's.
		void BuryWaitedOut()
		{
			std::erase_if(waitingOut, [&](const WaitingCopy& a_waiting) {
				const auto ref = a_waiting.handle.get();
				if (!ref || ref->IsDeleted()) {
					return true;
				}
				if (players.empty() || OurFrame(ref.get())) {
					REX::INFO("RemotePlayers: frame copy {:08X} is left to the game{}", a_waiting.id, players.empty() ? " (the session is over)" : "");
					SaveGuard::Release(a_waiting.id);
					return true;
				}
				if (SendingOutOf(ref.get()) || FrameInUse(ref.get())) {
					return false;
				}
				REX::INFO("RemotePlayers: nobody is in frame copy {:08X} any more; it goes", a_waiting.id);
				BuryFrame(ref.get(), a_waiting.placedAt);
				return true;
			});
		}

		// The frame gate's word for the engine's seating thread (FriendFrame::Kept): what each frame here was kept for at the
		// main thread's last frame. That thread reads only this (KeptOutHere).
		std::mutex                     keptLock;
		std::vector<FriendFrame::Kept> keptFrames;

		void PutKept(std::vector<FriendFrame::Kept> a_kept)
		{
			std::scoped_lock l{ keptLock };
			keptFrames = std::move(a_kept);
		}

		// Which copies our player is kept out of now, for the container menu's hook (Equipment::SetTransfersKeptOut): it
		// closes Transfer on such a copy as the menu is shown, on the UI's thread, before anything can be moved into it. And
		// what every frame here is kept for, for the frame gate on the engine's seating thread (PutKept): our own frames lent
		// out first, as KeepOutOfFrame asks.
		void ShareKeptOut()
		{
			std::vector<RE::ObjectRefHandle> kept;
			std::vector<FriendFrame::Kept>   gate;
			for (const auto& [local, borrower] : FrameLoans::LentOutFrames()) {
				gate.push_back({ .frame = local, .lentTo = borrower });
			}
			const auto add = [&](const RE::ObjectRefHandle& a_handle) {
				const auto ref = a_handle.get();
				if (!ref) {
					return;
				}
				const auto [owner, kind] = FriendOf(ref.get());
				if (owner == 0) {
					return;
				}
				kept.push_back(a_handle);
				const auto local = ref->GetFormID();
				const auto spawn = Spawns::CopyIdOf(local);
				gate.push_back({ .frame = local, .owner = owner, .kind = kind, .spawnId = spawn != 0 && Spawns::FrameCopyOwnerOf(local) == owner ? spawn : 0 });
			};
			for (const auto& [id, player] : players) {
				add(player.parkedCopy.handle);
				add(player.frame.handle);
			}
			for (const auto& waiting : waitingOut) {
				add(waiting.handle);
			}
			for (const auto& handle : Spawns::FrameCopies()) {
				add(handle);
			}
			Equipment::SetTransfersKeptOut(std::move(kept));
			PutKept(std::move(gate));
		}

		// Someone kept out of a_local, our copy of a_owner's frame: logged and the HUD told, once a while per frame for
		// anyone but our player (a companion is asked about again while it is still in it). a_by: who, 0 for our player.
		// Main thread.
		void TellKeptOut(std::uint32_t a_local, std::uint32_t a_owner, const char* a_kind, Equipment::FrameAsk a_ask, std::uint32_t a_by)
		{
			const auto now = Clock::now();
			if (a_by && a_local == lastKeptOut && now - lastKeptOutAt < KEPT_OUT_RETELL) {
				return;
			}
			lastKeptOut = a_local;
			lastKeptOutAt = now;
			const auto who = a_by ? std::format("{:08X}", a_by) : std::string{ "our player" };
			const auto what = a_ask == Equipment::FrameAsk::kTransfer ? "opened the inventory of" : a_ask == Equipment::FrameAsk::kOther ? "got into" : "tried to get into";
			REX::INFO("RemotePlayers: {} {} {:08X}, our copy of player {}'s frame ({}); {}", who, what, a_local, a_owner, a_kind, a_ask == Equipment::FrameAsk::kOther ? "sent out" : "kept out");
			Hud::Notify(Text::Format("party.friends_frame", { { "player", NameOf(a_owner) } }));
		}

		// Our player getting in (kEnter), or the look at the frame that comes with it (kLook), on the engine's seating thread
		// (Equipment's UseHook), or the look on the main thread (the log, paframes): answered from the main thread's last
		// word (keptFrames), with nothing else of the main thread's read; what is told, and the HUD, go to the main thread.
		bool KeptOutHere(RE::TESObjectREFR* a_frame, Equipment::FrameAsk a_ask)
		{
			const auto local = a_frame->GetFormID();
			FriendFrame::Kept kept;
			bool              found = false;
			{
				std::scoped_lock l{ keptLock };
				if (const auto at = FriendFrame::Find(keptFrames, local)) {
					kept = *at;
					found = true;
				}
			}
			const auto at = found ? &kept : nullptr;
			if (a_ask == Equipment::FrameAsk::kLook) {
				return FriendFrame::Looked(at);  // nobody told, nothing counted
			}
			switch (FriendFrame::ChooseEnter(at)) {
			case FriendFrame::Enter::kIn:
				return false;
			case FriendFrame::Enter::kLent:
				// Our own frame, lent to a friend who wears it (FrameLoans): nobody here gets into it or takes its pieces.
				++framesKeptOut;
				MainThread::Post([borrower = kept.lentTo] { Hud::Notify(Text::Format("party.frame_is_lent", { { "player", NameOf(borrower) } })); });
				return true;
			case FriendFrame::Enter::kBorrow:
				// Our copy of a frame a friend's game made and shares: borrowed (FrameLoans), which asks its owner for it, or says
				// why not, and lets them in once it is lent and its pieces are in it.
				if (!FrameLoans::KeepOut(a_frame, kept.spawnId, kept.owner)) {
					REX::INFO("RemotePlayers: our player gets into {:08X}, our copy of player {}'s frame, lent to us", local, kept.owner);
					return false;
				}
				++framesKeptOut;
				return true;
			case FriendFrame::Enter::kKeptOut:
				break;
			}
			++framesKeptOut;
			MainThread::Post([local, owner = kept.owner, kind = kept.kind] { TellKeptOut(local, owner, kind, Equipment::FrameAsk::kEnter, 0); });
			return true;
		}
	}

	bool KeepOutOfFrame(RE::TESObjectREFR* a_frame, Equipment::FrameAsk a_ask, const RE::Actor* a_by)
	{
		if (!a_frame || !Equipment::IsPowerArmorFrame(a_frame->GetObjectReference())) {
			return false;
		}
		// Our player getting in, and the look at the frame: the engine asks these on its seating thread, beside the main one.
		if (a_ask == Equipment::FrameAsk::kEnter || a_ask == Equipment::FrameAsk::kLook) {
			return KeptOutHere(a_frame, a_ask);
		}
		// The rest on the main thread: our player's Transfer, and anyone else here in a frame.
		// Our own frame, lent to a friend who wears it (FrameLoans): nobody here gets into it or takes its pieces.
		if (const auto borrower = FrameLoans::LentOutTo(a_frame->GetFormID())) {
			++framesKeptOut;
			if (!a_by) {
				Hud::Notify(Text::Format("party.frame_is_lent", { { "player", NameOf(borrower) } }));
			}
			return true;
		}
		const auto [owner, kind] = FriendOf(a_frame);
		if (owner == 0) {
			return false;
		}
		++framesKeptOut;
		TellKeptOut(a_frame->GetFormID(), owner, kind, a_ask, a_by ? a_by->GetFormID() : 0);
		return true;
	}

	bool BeingSentOut(RE::TESObjectREFR* a_frame)
	{
		const auto lists = RE::ProcessLists::GetSingleton();
		if (!a_frame || !lists || !Equipment::IsPowerArmorFrame(a_frame->GetObjectReference())) {
			return false;
		}
		if (settling.contains(a_frame->GetFormID())) {
			return true;  // just got out of: its 3D is on its way back
		}
		// Someone sent out of it last frame: the frame they get out the engine takes its 3D away, before
		// SendOutOfFriendsFrames (later in the frame than Spawns) sees them out and starts it settling.
		return SendingOutOf(a_frame);
	}

	bool SomeoneSentOutOf(RE::TESObjectREFR* a_frame)
	{
		return a_frame && LeaveOf(a_frame) == FriendFrame::Leave::kWait;
	}

	void NoteKeptThroughSave(RE::TESObjectREFR* a_frame)
	{
		const auto base = a_frame ? a_frame->GetObjectReference() : nullptr;
		if (base) {
			keptNow.push_back({ a_frame->GetFormID(), base->GetFormID(), FriendOf(a_frame).owner });
		}
	}

	void BeforeSave()
	{
		// The copies waited on are saved with their wearers too (DespawnAll buried the ones with nobody in them).
		for (const auto& waiting : waitingOut) {
			if (const auto ref = waiting.handle.get(); ref && ref->GetObjectReference()) {
				keptNow.push_back({ waiting.id, ref->GetObjectReference()->GetFormID(), waiting.owner });
			}
		}
		keptAtSave = std::exchange(keptNow, {});
	}

	std::vector<std::uint8_t> SaveRecord()
	{
		return FriendFrame::Encode(keptAtSave);
	}

	void LoadRecord(const std::vector<std::uint8_t>& a_bytes)
	{
		keptLoaded = FriendFrame::Decode(a_bytes);
	}

	void RevertRecord()
	{
		keptLoaded.clear();  // a load or a new game: only what its own save says is read back
	}

	void BeforeLoad()
	{
		++loadsSeen;
		sendingOut.clear();
		settling.clear();
		keptNow.clear();  // kept for the world about to go, not for the save loaded
	}

	std::optional<Protocol::PlayerState> LastStateOf(std::uint32_t a_id)
	{
		const auto it = players.find(a_id);
		if (it == players.end() || it->second.states.snapshots.empty()) {
			return std::nullopt;
		}
		return it->second.place.Where(std::optional{ it->second.states.snapshots.back().state });
	}

	std::optional<RE::NiPoint3> PositionOf(std::uint32_t a_id)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		return PositionIn(a_id, player ? player->GetParentCell() : nullptr);
	}

	std::optional<RE::NiPoint3> PositionIn(std::uint32_t a_id, RE::TESObjectCELL* a_cell, std::string* a_why)
	{
		const auto say = [&](const char* a_text) {
			if (a_why) {
				*a_why = a_text;
			}
		};
		const auto it = players.find(a_id);
		if (it == players.end()) {
			say("not in the session");
			return std::nullopt;
		}
		if (it->second.states.snapshots.empty()) {
			say("no state of theirs yet");
			return std::nullopt;
		}
		if (it->second.place.beyond) {
			say("somewhere our game lacks");
			return std::nullopt;
		}
		if (!a_cell) {
			say("no cell to compare with");
			return std::nullopt;
		}
		const auto& last = it->second.states.snapshots.back().state;
		const bool here = a_cell->IsInterior() ? last.cell == a_cell->GetFormID() : (a_cell->worldSpace && last.worldspace == a_cell->worldSpace->GetFormID());
		if (!here) {
			if (a_why) {
				*a_why = a_cell->IsInterior() ? std::format("in cell {:08X}, not {:08X}", last.cell, a_cell->GetFormID()) :
				                                std::format("in worldspace {:08X} cell {:08X}, not the worldspace's {:08X}", last.worldspace, last.cell, a_cell->worldSpace ? a_cell->worldSpace->GetFormID() : 0);
			}
			return std::nullopt;
		}
		return RE::NiPoint3{ last.x, last.y, last.z };
	}

	void OnGameLoaded()
	{
		// Handles and runtime forms from before the load name other things now (or nothing): a graveyard
		// entry resolved after the load could delete some unrelated object, a stale one in deleting would
		// keep an unrelated reference out of every save, and a face base made before it may be gone. A
		// stand-in among the graveyard's is no longer a puppet either (forgotten without reading it). The load
		// took them, not the plugin: no conversation of theirs is the plugin's to end (see Release).
		for (const auto& grave : graveyard) {
			if (grave.puppet) {
				Puppets::Unregister(grave.puppet, grave.puppetId);
			}
		}
		graveyard.clear();
		deleting.clear();
		lostOnWayOut.Clear();
		pendingSolid.clear();
		// Who was being sent out of which copy, the copies just got out of and the copies waited on name the old world's
		// forms (or the loaded game's, under the same ids): a copy kept through the load went with the old world.
		sendingOut.clear();
		settling.clear();
		waitingOut.clear();
		// The save loaded may be the one that kept a copy with a companion in it: they wear it still, as an ordinary frame
		// unless it is waited on again (our player kept out of it, the companion sent out, the copy buried once they are out).
		// Only what that save's co-save says, and only when the id still names that frame.
		for (const auto& kept : std::exchange(keptLoaded, {})) {
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(kept.id);
			const auto base = ref ? ref->GetObjectReference() : nullptr;
			if (!ref || !players.contains(kept.owner) || !FriendFrame::SameCopy(kept.base, base ? base->GetFormID() : 0, ref->IsCreated(), ref->IsDeleted()) ||
				!Equipment::IsPowerArmorFrame(base)) {
				continue;
			}
			SaveGuard::Track(ref);
			waitingOut.push_back({ ref->GetHandle(), kept.id, kept.owner, Clock::now() });
			++copiesWaited;
			REX::INFO("RemotePlayers: frame copy {:08X} (player {}'s) was kept through the save loaded; it stays until the one in it is sent out", kept.id, kept.owner);
		}
		Equipment::SetTransfersKeptOut({});
		ourHead = {};  // the head the loaded save gives our player is its own
		for (auto& [id, player] : players) {
			player.faceBaseId = 0;
			player.faceTried = false;
			player.faceOwnHead = false;
			player.faceWatch = {};
			StandInDraw::Afresh(player.draw);  // their own face and body get their chance again in the new world
			player.original = {};  // a hidden frame's 3D went with the old world; looked for again at once (not a new hide)
			player.originalHidden = nullptr;
			player.originalCollisionOff = nullptr;
			player.originalChoice = -1;
			player.originalCheckAt = {};
			player.originalMoved = false;  // moved in the old world; looked at afresh in this one
			// The frame copy went before the load (DespawnAll), with its stand-in; a handle from before it names something
			// else now, or nothing.
			player.frame = {};
			player.frameCollisionOff = nullptr;
			player.parkedCopy = {};  // went before the load too (DespawnAll); placed again where their frame stands
			player.parkedCollisionOff = nullptr;
			player.parkedTaken.reset();
			player.switchTries = 0;
			player.switchGaveUp = false;
			player.stillKept = false;
			player.pickSince.reset();
			player.keyPutAt = {};
			ForgetSeat(player);  // our copy of their furniture is looked for again in the loaded world
		}
	}

	void SetLight(std::uint32_t a_id, bool a_on)
	{
		if (const auto it = players.find(a_id); it != players.end()) {
			it->second.lightOn = a_on;  // Update() keeps the light with the stand-in
		}
	}

	void SetMenu(std::uint32_t a_id, std::uint8_t a_menu)
	{
		if (const auto it = players.find(a_id); it != players.end()) {
			it->second.menu = a_menu;  // Update() raises their Pip-Boy, and the tag follows (NameTag differs from shownName)
			it->second.statusAt = Clock::now();
		}
	}

	std::uint32_t ActorIdOf(std::uint32_t a_id)
	{
		const auto it = players.find(a_id);
		const auto actor = it != players.end() ? it->second.actor.get() : nullptr;
		return actor ? actor->GetFormID() : 0;
	}

	void SetPowerArmor(std::uint32_t a_id, bool a_on, std::uint32_t a_frameBase, std::uint32_t a_frameRef, const std::optional<Protocol::ParkedFrame>& a_parked)
	{
		if (const auto it = players.find(a_id); it != players.end()) {
			auto& player = it->second;
			// A pre-placed frame they have just got into: where they are now is where they got in (their status names the
			// frame as they climb in), and ours is looked at afresh for this wear (see ArmorFrames::ChooseOriginal). Where
			// they are is their newest state if it came just now, else the next one. Ours hidden while theirs stood parked
			// elsewhere, and they got into that one, stays hidden wherever they got in (ArmorFrames::OriginalFacts::away).
			if (a_on && a_frameBase && a_frameRef != 0 && (!player.powerArmorOn || a_frameRef != player.powerArmorFrameRef)) {
				// Hidden as their parked suit, or to be once its 3D comes (we have not been near it since they parked theirs).
				const auto hidden = player.original.get();
				const bool stillHidden = hidden && hidden->GetFormID() == a_frameRef;
				const bool hidesWhenLoaded = player.originalParked && player.originalChoice == static_cast<int>(ArmorFrames::Original::kNotLoaded);
				player.originalAway = player.parked && player.parked->ref == a_frameRef && (stillHidden || hidesWhenLoaded);
				player.wornAt.reset();
				player.wornAtWanted = true;
				player.originalMoved = false;
				player.originalChoice = -1;
				player.originalCounted = player.originalAway && stillHidden;  // still the hide counted as theirs was parked
				if (!player.states.snapshots.empty() && ArmorFrames::FreshEnough(Clock::now() - player.states.arrived)) {
					TakeWornAt(player, player.states.snapshots.back().state);
				}
			} else if (!a_on) {
				player.wornAtWanted = false;
			}
			// Where the frame they got out of last stands (see UpdateParked). A new wear lets any frame be shown parked again.
			player.parked = a_on ? std::nullopt : a_parked;
			if (a_on) {
				player.parkedTaken.reset();
			}
			if (a_on != player.powerArmorOn) {
				StandInGear::Redress(player.gear);  // dressed again (see Outfit)
				player.switchTries = 0;             // a new wear: the stand-in is tried afresh
				player.switchGaveUp = false;
				player.stillKept = false;
				player.pickSince.reset();
				player.keyPutAt = {};
				player.pickLogged = -1;
			}
			// The frame is kept until they tell another (see ArmorFrames::Hear).
			const auto heard = ArmorFrames::Hear({ player.powerArmorOn, player.powerArmorFrame, player.powerArmorFrameRef }, a_on, a_frameBase, a_frameRef);
			player.powerArmorOn = heard.on;
			player.powerArmorFrame = heard.frame;
			player.powerArmorFrameRef = heard.frameRef;
		}
	}

	void SetSeat(std::uint32_t a_id, const std::optional<Protocol::Seat>& a_seat)
	{
		if (const auto it = players.find(a_id); it != players.end() && it->second.seat != a_seat) {
			it->second.seat = a_seat;
			ForgetSeat(it->second);  // other furniture, or none: looked for and tried afresh (see UpdateSeat)
		}
	}

	void SetRide(std::uint32_t a_id, const std::optional<Protocol::Ride>& a_ride)
	{
		const auto it = players.find(a_id);
		if (it == players.end() || it->second.ride == a_ride) {
			return;
		}
		auto& player = it->second;
		if (!a_ride && player.ride) {
			REX::INFO("RemotePlayers: player {} rides {:08X} (quest {:08X} alias {}) no more; their stand-in walks again", a_id, player.ride->vehicle, player.ride->quest, player.ride->alias);
		}
		// Another vehicle, or none: where its stand-in rides is chosen and said afresh (RideMotion).
		// The same quest alias is the same ride, however its reference comes and goes (their game shares the bird as a spawn
		// while it fights): the stand-in is not stood up for that (StandInRide::SameRide).
		if (!a_ride || !player.ride || !StandInRide::SameRide(*a_ride, *player.ride)) {
			player.rideMounted = false;
			player.rideVehicle = 0;
			player.rideWhy.reset();
			player.rideShown = 0;
			player.rideOccupants.clear();
			player.rideBeside.reset();
			player.rideBesideLogged.reset();
			player.rideBesideAboard.clear();
			player.rideSeatClashes = 0;
			// A new ride: its seat's snaps, seatings and give-up start afresh. A stand-in
			// in a seat of the old one is stood up by the next update (UpdateRideSeat), which keeps what it holds.
			player.rideSeatTries = 0;
			player.rideSeatings.count = 0;
			player.rideSeatGaveUp = false;
			player.rideSeatWhy.reset();
		}
		player.ride = a_ride;
	}

	void SetLightForm(std::uint32_t a_formId)
	{
		friendLightForm = a_formId;
		for (auto& [id, player] : players) {
			DeleteLight(player);  // placed again with the new form
		}
	}

	int GridsToLoad()
	{
		static std::optional<int> grids;
		if (!grids) {
			const auto setting = RE::GetINISetting("uGridsToLoad:General");
			const auto type = setting ? setting->GetType() : RE::Setting::SETTING_TYPE::kNone;
			grids = type == RE::Setting::SETTING_TYPE::kUInt ? static_cast<int>(setting->GetUInt()) :
			        type == RE::Setting::SETTING_TYPE::kInt  ? setting->GetInt() :
			                                                   StandInRange::DEFAULT_GRIDS;
			const bool read = type == RE::Setting::SETTING_TYPE::kUInt || type == RE::Setting::SETTING_TYPE::kInt;
			REX::INFO("RemotePlayers: uGridsToLoad {} ({}): friends outside are drawn up to {} cells from ours", *grids, read ? "from the ini" : "default", StandInRange::LoadedRadius(*grids));
		}
		return *grids;
	}

	void RebuildFaces()
	{
		for (auto& [id, player] : players) {
			player.faceBaseId = 0;
			player.faceTried = false;
			player.faceOwnHead = false;
			player.faceFallback = false;  // the dev asked for these pieces: their own head gets its chances again
			StandInDraw::Restart(player.draw);  // the budget kept: only a load or a new look refills it
			DeleteActor(player);
		}
	}

	namespace
	{
		// What hangs on a stand-in's skeleton: the pieces of body and clothes the engine has loaded for it (pointers read, no tree walked).
		int PartsOn(RE::Actor* a_actor)
		{
			const auto biped = a_actor->biped.get();
			if (!biped) {
				return 0;
			}
			int parts = 0;
			for (auto slot = 0; slot < std::to_underlying(RE::BIPED_OBJECT::kEditorTotal); ++slot) {
				parts += biped->GetBipObject(static_cast<RE::BIPED_OBJECT>(slot))->partClone.get() != nullptr;
			}
			return parts;
		}

		// The engine's actor fade on a stand-in (StandInFade.h): what its process and 3D say this frame.
		StandInFade::Facts FadeFacts(RE::Actor* a_actor, RE::PlayerCharacter* a_player)
		{
			StandInFade::Facts facts;
			const auto root = a_actor->Get3D();
			const auto process = a_actor->currentProcess;
			facts.has3D = root != nullptr;
			facts.gone = a_actor->IsDisabled() || a_actor->IsDeleted();
			facts.process = process != nullptr;
			facts.high = process && process->processLevel == 0;
			if (facts.high && process->high) {
				facts.state = static_cast<std::uint32_t>(process->high->fadeState.underlying());
				facts.alpha = process->high->fadeAlpha;
				facts.door = process->high->teleportFadeRef != nullptr;
			}
			if (process && process->middleHigh) {
				facts.scriptAlpha = process->middleHigh->alphaMult;
			}
			if (const auto values = RE::ActorValue::GetSingleton(); values && values->invisibility) {
				facts.invisibility = static_cast<RE::ActorValueOwner*>(a_actor)->GetActorValue(*values->invisibility);
			}
			facts.root = root ? root->fadeAmount : 1.0f;
			facts.away = a_player ? a_actor->data.location.GetDistance(a_player->data.location) : 0.0f;
			return facts;
		}

		// What the engine's fade on a stand-in is made of, for the log: its state, alpha, what SetAlpha last wrote, its invisibility
		// and script alpha (the factors of Actor::UpdateAlpha, +CDDEA0) and its process level.
		std::string DescribeFade(RE::Actor* a_actor)
		{
			const auto process = a_actor->currentProcess;
			const auto high = process ? process->high : nullptr;
			const auto middle = process ? process->middleHigh : nullptr;
			const auto values = RE::ActorValue::GetSingleton();
			const float invisibility = values && values->invisibility ? static_cast<RE::ActorValueOwner*>(a_actor)->GetActorValue(*values->invisibility) : -1.0f;
			const auto  root = a_actor->Get3D();
			return std::format("level={} state={} alpha={:.2f} lastSet={:.2f} invisibility={:.2f} scriptAlpha={:.2f} root={:.2f}", process ? static_cast<int>(process->processLevel) : -1,
				high ? StandInFade::Name(static_cast<std::uint32_t>(high->fadeState.underlying())) : "none", high ? high->fadeAlpha : -1.0f, high ? high->maxAlpha : -1.0f, invisibility,
				middle ? middle->alphaMult : -1.0f, root ? root->fadeAmount : -1.0f);
		}

		// A stand-in kept out of the engine's actor fade (StandInFade.h), each frame, on the main thread: a fade of the engine's
		// ended its own way (+D0B410, ID 2231944: fadeAlpha 1, state normal, Actor::UpdateAlpha), or, its process not high (where
		// the engine writes no fade on its 3D), its 3D's fade set to 1 as Actor::SetAlpha (+CDE010) would. Only the live
		// stand-in's own 3D, read this frame, is written.
		void KeepShown(RemotePlayer& a_remote, RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			const auto actor = GetActor(a_remote);
			if (!actor) {
				a_remote.fadeApplied = {};
				return;
			}
			const auto facts = FadeFacts(actor, a_player);
			const auto act = StandInFade::Decide(facts);
			// kNone, or a kApply already applied in this spell (once a spell, not each frame).
			if (!StandInFade::Carry(a_remote.fadeApplied, act)) {
				return;
			}
			const auto before = DescribeFade(actor);
			if (act == StandInFade::Act::kEnd) {
				using EndFadeFn = void (*)(RE::AIProcess*, RE::Actor*);
				static REL::Relocation<EndFadeFn> endFade{ END_FADE };
				endFade(actor->currentProcess, actor);
				++fadesEnded;
				if (fadeEndPace.Due(a_now)) {
					REX::INFO("RemotePlayers: player {} stand-in {:08X} was in the engine's actor fade {} at {:.2f}, its 3D at {:.2f}, {:.0f} units from us: ended it the "
							  "engine's way ({}; after: {}) ({} since the last line, {} so far)",
						a_remote.id, actor->GetFormID(), StandInFade::Name(facts.state), facts.alpha, facts.root, facts.away, before, DescribeFade(actor), fadeEndPace.Since(),
						fadeEndPace.Count());
				}
				return;
			}
			if (act == StandInFade::Act::kApply) {
				using UpdateAlphaFn = void (*)(RE::Actor*);
				const auto vtable = *reinterpret_cast<const UpdateAlphaFn* const*>(actor);
				vtable[UPDATE_ALPHA_INDEX](actor);
				++fadesApplied;
				if (fadeApplyPace.Due(a_now)) {
					REX::WARN("RemotePlayers: player {} stand-in {:08X} had its fade normal at 1 and its 3D at {:.2f}, {:.0f} units from us: applied it (Actor::UpdateAlpha; {}; "
							  "after: {}) ({} since the last line, {} so far)",
						a_remote.id, actor->GetFormID(), facts.root, facts.away, before, DescribeFade(actor), fadeApplyPace.Since(), fadeApplyPace.Count());
				}
				return;
			}
			if (const auto root = actor->Get3D()) {
				root->fadeAmount = 1.0f;
			}
			++fadesRooted;
			if (fadeRootPace.Due(a_now)) {
				REX::WARN("RemotePlayers: player {} stand-in {:08X} has a process that is not high, where the engine writes no fade on its 3D, and its 3D stood at fade {:.2f} "
						  "{:.0f} units from us: set to 1 ({}) ({} since the last line, {} so far)",
					a_remote.id, actor->GetFormID(), facts.root, facts.away, before, fadeRootPace.Since(), fadeRootPace.Count());
			}
		}

		std::string DescribeDrawn(const RemotePlayer& a_remote, RE::Actor* a_actor, const StandInDraw::Facts& a_facts, Clock::time_point a_now)
		{
			if (!a_actor) {
				// With what their states were doing: none to draw from is the newest one stamped STALE_AFTER behind now, which is
				// states that stopped, states that come and are not taken (refused), or stamps that run behind.
				const auto& states = a_remote.states;
				const auto  ms = [&](Clock::time_point a_then) {
					return a_then == Clock::time_point{} ? -1 : std::chrono::duration_cast<std::chrono::milliseconds>(a_now - a_then).count();
				};
				return std::format("none: {}; their states: {} held, the newest taken {} ms ago and stamped {} ms behind now, {} refused since (the last {} ms ago), sequence {}", a_remote.noStandIn,
					states.snapshots.size(), ms(states.arrived), states.snapshots.empty() ? -1 : ms(states.snapshots.back().stamp), states.refused, ms(states.refusedAt),
					states.snapshots.empty() ? 0 : states.snapshots.back().state.sequence);
			}
			const auto cell = a_actor->GetParentCell();
			const auto root = a_actor->Get3D();
			return std::format("{:08X}{} cell={:08X}{} 3D={} culled={} fade={:.2f} scale={:.2f} flags={:X} parts={} off={:.0f} away={:.0f} disabled={} faceCopy={:08X} fresh={}/{} rebuilt={} seat={}/{} down={} armor={} menu={} process={} modelState={}", a_actor->GetFormID(),
				a_remote.draw.plain ? " plain" : "", cell ? cell->GetFormID() : 0, cell && cell->IsAttached() ? "" : " (not drawn)", root != nullptr, a_facts.culled, a_facts.fade, a_facts.scale,
				root ? static_cast<std::uint64_t>(root->GetFlags()) : 0, a_facts.parts, a_facts.off, a_facts.away, a_actor->IsDisabled(), a_remote.faceBaseId, a_remote.draw.replaces, StandInDraw::MAX_REPLACES,
				a_remote.draw.rebuilt, a_remote.seat.has_value(), a_remote.seatHeld, a_remote.downed, a_remote.inPowerArmor, a_remote.menu, a_actor->currentProcess != nullptr, static_cast<int>(a_actor->modelState));
		}

		// A friend who stands near us (by their newest state, what the compass goes by) and is not shown, whatever the way: said,
		// its 3D asked for again, placed again, placed again plain, then left and said (StandInDraw.h). After the stand-ins'
		// own pass, so that none of its ways out keeps a friend from being looked at.
		void WatchDrawn(RemotePlayer& a_remote, RE::PlayerCharacter* a_player, RE::TESObjectCELL* a_localCell, bool a_loading, Clock::time_point a_now)
		{
			const auto actor = GetActor(a_remote);
			const auto& snaps = a_remote.states.snapshots;
			const auto newest = snaps.empty() ? std::nullopt : a_remote.place.Where(std::optional{ snaps.back().state });
			StandInDraw::Facts facts;
			if (newest && a_player && a_localCell && !a_loading && SameSpace(*newest, a_localCell)) {
				const RE::NiPoint3 there{ newest->x, newest->y, newest->z };
				// Only while their states still come: one taken, or one that came and was not (StateBuffer's refused), within
				// STALE_AFTER. A friend whose states have stopped (their own loading screen, their game stopped or gone) is where
				// they were, as the compass has them, and their stand-in is rightly gone; that is no friend near us.
				// (Their face on its way, none is placed yet: FACE_GRACE.)
				const auto heard = (std::max)(a_remote.states.arrived, a_remote.states.refusedAt);
				facts.away = there.GetDistance(a_player->data.location);
				facts.wanted = facts.away <= StandInDraw::NEAR && a_now - heard <= StateBuffer::STALE_AFTER && (a_remote.face || a_now - a_remote.knownAt >= FACE_GRACE);
				facts.placed = actor != nullptr;
				facts.spawnFailed = a_remote.spawnFailed;
				if (actor) {
					const auto cell = actor->GetParentCell();
					const auto root = actor->Get3D();
					// The dev's `standindraw`: this stand-in's 3D is culled, or faded out, so the steps can be seen on the rig. A fade
					// counts only within FADE_NEAR of us, as a real one.
					if (root && drawTest == DrawTest::kHold) {
						root->SetAppCulled(true);
					} else if (root && drawTest == DrawTest::kFade) {
						root->fadeAmount = 0.0f;
					}
					facts.busy = Equipment::InPowerArmor(actor) || a_remote.inPowerArmor;
					facts.rebuildHeld = RebuildHeld(actor);
					facts.cellDrawn = cell && cell->IsAttached();
					facts.has3D = root != nullptr;
					facts.culled = root && root->GetAppCulled();
					facts.fade = root ? root->fadeAmount : 0.0f;
					facts.scale = root ? root->local.scale : 0.0f;
					facts.parts = root ? PartsOn(actor) : 0;
					facts.off = there.GetDistance(actor->data.location);
				}
			}
			// Well apart from us by their newest state (in another space, or farther than APART): what was tried is forgotten.
			if (newest && a_player && a_localCell && !a_loading) {
				const bool sameSpace = SameSpace(*newest, a_localCell);
				facts.apart = StandInDraw::Apart(sameSpace, RE::NiPoint3{ newest->x, newest->y, newest->z }.GetDistance(a_player->data.location));
				facts.located = sameSpace;
				facts.at = { newest->x, newest->y, newest->z };
			}
			const auto before = a_remote.draw;
			const auto then = StandInDraw::Frame(a_remote.draw, facts, a_now);
			if (then == StandInDraw::Then::kNothing) {
				return;
			}
			const auto why = StandInDraw::Name(StandInDraw::WhyNot(facts));
			// This friend's budget of fresh stand-ins, as it stands after this frame's.
			const auto fresh = std::format("fresh stand-ins this hour {}/{}", StandInDraw::FreshInWindow(a_remote.draw, a_now), StandInDraw::FRESH_MOST);
			// Faded out though KeepShown ran first: what the engine's fade is made of (Actor::UpdateAlpha's factors), said with each step.
			if (actor && StandInDraw::WhyNot(facts) == StandInDraw::Why::kFaded) {
				REX::WARN("RemotePlayers: player {} stand-in {:08X} faded out, the engine's fade: {}", a_remote.id, actor->GetFormID(), DescribeFade(actor));
			}
			switch (then) {
			case StandInDraw::Then::kSay:
				++unseenSaid;
				REX::WARN("RemotePlayers: player {} is near us and not shown: {} ({})", a_remote.id, why, DescribeDrawn(a_remote, actor, facts, a_now));
				break;
			case StandInDraw::Then::kRebuild:
				++unseenRebuilds;
				REX::WARN("RemotePlayers: player {} is near us and not shown: {}; asked the engine to build its 3D again ({})", a_remote.id, why, DescribeDrawn(a_remote, actor, facts, a_now));
				AskRebuild(a_remote, actor, a_now);
				// Culled: the root is shown now, the same root object the rebuild keeps with its cull as it was (StandInDraw::
				// ShowAtRebuild), not when the rebuild is seen to come in, a sign a plain stand-in's rebuild never gives. The
				// dev's `standindraw hold` culls it again next frame, so its steps go on as before.
				if (StandInDraw::ShowAtRebuild(facts) && actor) {
					if (const auto root = actor->Get3D(); root && root->GetAppCulled()) {
						root->SetAppCulled(false);
						REX::INFO("RemotePlayers: player {} stand-in {:08X}'s root, culled when its rebuild was asked for, is shown: the rebuild keeps the root as it was",
							a_remote.id, actor->GetFormID());
					}
				}
				break;
			case StandInDraw::Then::kRebuildHeld:
				++unseenHeld;
				REX::INFO("RemotePlayers: player {} is near us and not shown: {}; rebuild waits: the engine would drop one asked now ({})", a_remote.id, why, DescribeDrawn(a_remote, actor, facts, a_now));
				break;
			case StandInDraw::Then::kReplace:
				++unseenReplaced;
				REX::WARN("RemotePlayers: player {} is near us and still not shown: {}; placed again, {} ({})", a_remote.id, why, fresh, DescribeDrawn(a_remote, actor, facts, a_now));
				DeleteActor(a_remote);
				break;
			case StandInDraw::Then::kPlain:
				++unseenPlain;
				REX::WARN("RemotePlayers: player {} is near us and still not shown: {}; placed again plain, as the default settler without their face and body, {} ({})", a_remote.id,
					why, fresh, DescribeDrawn(a_remote, actor, facts, a_now));
				if (actor) {
					DeleteActor(a_remote);
				}
				break;
			case StandInDraw::Then::kGiveUp:
				++unseenKept;
				REX::WARN("RemotePlayers: player {} is near us and not shown after {} fresh stand-ins, the last one plain: {}; left as it is ({})", a_remote.id, StandInDraw::MAX_REPLACES, why,
					DescribeDrawn(a_remote, actor, facts, a_now));
				break;
			case StandInDraw::Then::kRetry:
				++unseenRetried;
				REX::WARN("RemotePlayers: player {} is near us and still not shown {} s after the last try: {}; a fresh stand-in again, retry {} since it was left, {} ({})",
					a_remote.id, std::chrono::duration_cast<std::chrono::seconds>(StandInDraw::RETRY_AFTER).count(), why, a_remote.draw.retries, fresh,
					DescribeDrawn(a_remote, actor, facts, a_now));
				DeleteActor(a_remote);
				break;
			case StandInDraw::Then::kCapped:
				++unseenCapped;
				REX::WARN("RemotePlayers: player {} is near us and still not shown: {}; a fresh stand-in is due, but {} were placed for them in the last hour, the most: none "
						  "until the oldest is an hour old, a load, or a new look from them; not said again until then ({})",
					a_remote.id, why, StandInDraw::FRESH_MOST, DescribeDrawn(a_remote, actor, facts, a_now));
				break;
			case StandInDraw::Then::kMovedOn:
				++unseenMovedOn;
				REX::WARN("RemotePlayers: player {} moved on {:.1f} units (more than {:.0f}) from where they were as they stopped being shown, after fresh stand-ins were "
						  "tried for them; that is forgotten and they are watched afresh from here, {}",
					a_remote.id, StandInDraw::Shown(StandInDraw::Distance2(facts.at, before.spot)), StandInDraw::MOVED_ON, fresh);
				break;
			case StandInDraw::Then::kApart:
				++unseenApart;
				REX::WARN("RemotePlayers: player {} moved well apart from us (farther than {:.0f} units, or in another space) after fresh stand-ins were tried for them; "
						  "that is forgotten, and they are watched afresh",
					a_remote.id, StandInDraw::APART);
				break;
			case StandInDraw::Then::kSeenAgain:
				++seenAgain;
				REX::WARN("RemotePlayers: player {} is shown again, after {} ({})", a_remote.id,
					before.retries > 0                                            ? "a fresh stand-in was placed again after it was left" :
					before.gaveUp                                                 ? "it was left as it is" :
					before.plain && before.replaces >= StandInDraw::MAX_REPLACES ? "a plain stand-in was placed: what was wrong came with their face or body data" :
					before.replaces                                               ? "a fresh stand-in was placed" :
					before.rebuilt                                                ? "its 3D was built again" :
					                                                                "none stood for them a while",
					DescribeDrawn(a_remote, actor, facts, a_now));
				break;
			case StandInDraw::Then::kNothing:
				break;
			}
		}
	}

	std::string SetDrawTest(std::string_view a_mode)
	{
		if (a_mode == "hold") {
			drawTest = DrawTest::kHold;
		} else if (a_mode == "fade") {
			drawTest = DrawTest::kFade;
		} else if (a_mode == "once") {
			// The stand-ins standing now, once: the ones placed after are left alone.
			drawTest = DrawTest::kOff;
			for (auto& [id, player] : players) {
				const auto actor = GetActor(player);
				if (const auto root = actor ? actor->Get3D() : nullptr) {
					root->SetAppCulled(true);
				}
			}
		} else if (a_mode == "off") {
			drawTest = DrawTest::kOff;
			// The stand-ins it culled or faded go, and with them what was tried for them: fresh ones are placed, as before the
			// test. Not the budget of fresh stand-ins: only a load or a new look refills that.
			for (auto& [id, player] : players) {
				StandInDraw::Restart(player.draw);
				DeleteActor(player);
			}
		} else if (a_mode == "reset") {
			// For the rig: every friend's watch as a load leaves it, budgets full (StandInDraw::Afresh).
			for (auto& [id, player] : players) {
				StandInDraw::Afresh(player.draw);
			}
		} else if (!a_mode.empty()) {
			return "usage: standindraw [off|once|hold|fade|reset]";
		}
		const auto now = Clock::now();
		std::string out = std::format("standindraw: {} (unseen said/rebuilt/placed again/plain/left={}/{}/{}/{}/{} retried={} capped={} movedOn={} apart={})",
			drawTest == DrawTest::kHold ? "hold" : drawTest == DrawTest::kFade ? "fade" : "off", unseenSaid, unseenRebuilds, unseenReplaced, unseenPlain, unseenKept,
			unseenRetried, unseenCapped, unseenMovedOn, unseenApart);
		for (const auto& [id, player] : players) {
			out += std::format(" player {} fresh {}/{}", player.id, StandInDraw::FreshInWindow(player.draw, now), StandInDraw::FRESH_MOST);
		}
		return out;
	}

	std::string SetPassTest(std::string_view a_mode)
	{
		if (a_mode == "on") {
			passOn = true;
		} else if (a_mode == "off") {
			passOn = false;  // each stand-in's flag of ours comes off on its next frame (Pass)
		} else if (!a_mode.empty()) {
			return "usage: standinpass [on|off]";
		}
		const auto  us = RE::PlayerCharacter::GetSingleton();
		const auto  now = Clock::now();
		std::string out = std::format("standinpass: {} letThrough={} inside={} frames={}", passOn ? "on" : "off", passedPushed, passedInside, passFrames);
		for (auto& [id, player] : players) {
			const auto actor = GetActor(player);
			const auto controller = actor ? ControllerOf(actor) : nullptr;
			out += std::format("; player {}: through={}{} pushedMs={} flag={} ours={}", id, player.pass.through,
				player.pass.why == StandInPass::Why::kInside ? "(inside)" : player.pass.why == StandInPass::Why::kPushed ? "(pushed)" : "",
				std::chrono::duration_cast<std::chrono::milliseconds>(StandInPass::Pushed(player.pass, now)).count(),
				controller ? ((controller->flags & CONTROLLER_LETS_THROUGH) != 0 ? "on" : "off") : "none", player.passOurs);
			if (actor && us) {
				const auto& a = actor->data.location;
				const auto& b = us->data.location;
				out += std::format(" apart={:.1f} dz={:.1f}", std::hypot(a.x - b.x, a.y - b.y), a.z - b.z);
			}
		}
		return out;
	}

	namespace
	{
		// A stand-in goes for a_why (Update's reasons): said in the log, with how many of our NPCs fought it and wait for
		// the next. Before this, the ones Update took away for being out of sight, left behind or gone from under us went
		// without a word, and a new form ID for the same friend was all the log showed.
		void TakeAway(RemotePlayer& a_remote, RE::Actor* a_actor, std::string_view a_why)
		{
			const auto id = a_actor ? a_actor->GetFormID() : a_remote.registeredId;
			DeleteActor(a_remote);
			const auto& foes = a_remote.foes;
			REX::INFO("RemotePlayers: player {} stand-in {:08X} taken away: {}{}", a_remote.id, id, a_why,
				!foes.Empty() && foes.from == id ? std::format("; {} NPC(s) of ours fighting it wait for the next one", foes.foes.size()) : std::string{});
		}

		// Their stand-in kept through a silence past STALE_AFTER (StandInSilence::Silent): said as it begins and as it ends.
		void NoteSilence(RemotePlayer& a_remote, const RE::Actor* a_actor, bool a_held, Clock::duration a_silence)
		{
			const bool silent = StandInSilence::Silent(a_held, a_silence);
			if (silent) {
				a_remote.silentFor = (std::max)(a_remote.silentFor, a_silence);
			}
			if (silent && !a_remote.silent) {
				++silentHolds;
				REX::INFO("RemotePlayers: player {} has sent nothing for {} ms; their stand-in {:08X} is kept where it stands, frozen, for up to {} s of silence", a_remote.id,
					std::chrono::duration_cast<std::chrono::milliseconds>(a_silence).count(), a_actor ? a_actor->GetFormID() : 0,
					std::chrono::duration_cast<std::chrono::seconds>(StandInSilence::HOLD_LIMIT).count());
			} else if (!silent && a_remote.silent && a_held) {
				++silentOutlasted;
				REX::INFO("RemotePlayers: player {} is heard again after about {} ms of silence; their stand-in {:08X} stood through it", a_remote.id,
					std::chrono::duration_cast<std::chrono::milliseconds>(a_remote.silentFor).count(), a_actor ? a_actor->GetFormID() : 0);
			}
			if (!silent) {
				a_remote.silentFor = {};
			}
			a_remote.silent = silent;
		}

		// The NPCs of ours that fought their last stand-in as it went (StandInSilence::Book) are turned on a_standIn once it can be
		// fought: each still free, here and near. Left alone they stood with no target for over a minute (0.29.3 on the rig, an 8 s
		// silence of the friend's game). Main thread.
		void TurnFoes(RemotePlayer& a_remote, RE::Actor* a_standIn, Clock::time_point a_now)
		{
			auto& book = a_remote.foes;
			if (book.Empty()) {
				return;
			}
			if (const auto expired = book.Expire(a_now)) {
				foesDropped += static_cast<std::uint32_t>(expired);
				REX::INFO("RemotePlayers: player {}: {} NPC(s) that fought their last stand-in waited {} s for a new one that could be fought; let go", a_remote.id, expired,
					std::chrono::duration_cast<std::chrono::seconds>(StandInSilence::FOE_KEEP).count());
				return;
			}
			if (!a_standIn || a_standIn->GetFormID() == book.from) {
				return;
			}
			const StandInSilence::Target target{
				.standing = !a_standIn->IsDisabled() && !a_standIn->IsDeleted(),
				.has3D = a_standIn->Get3D() != nullptr,
				.process = a_standIn->currentProcess != nullptr,
				.dead = a_standIn->IsDead(false),
			};
			if (!StandInSilence::Ready(target)) {
				return;
			}
			const auto standInCell = a_standIn->GetParentCell();
			const auto from = book.from;
			std::erase_if(book.foes, [&](std::uint32_t a_id) {
				const auto foe = SaveGuard::LookUp<RE::Actor>(a_id);
				StandInSilence::Foe facts;
				facts.present = foe && !foe->IsDeleted() && !foe->IsDisabled() && foe->GetParentCell();
				if (facts.present) {
					facts.dead = foe->IsDead(false);
					const auto session = NpcSync::SessionId(a_id);
					facts.ours = !Puppets::IsPuppet(foe) && !(session && NpcSync::Mirrored(session));
					facts.process = foe->currentProcess != nullptr;
					facts.hostile = !facts.process || foe->GetHostileToActor(a_standIn);  // Actor::GetHostileToActor, +C7BBA0 ID 2229968
					facts.talking = CombatReactions::InDialogue(foe);
					const auto onWhom = foe->currentCombatTarget.get();
					facts.onNew = onWhom.get() == a_standIn;
					facts.onOther = onWhom && !facts.onNew && onWhom->GetFormID() != from;
					const auto cell = foe->GetParentCell();
					facts.sameSpace = cell == standInCell || (standInCell && !cell->IsInterior() && !standInCell->IsInterior() && cell->worldSpace == standInCell->worldSpace);
					facts.distance = foe->data.location.GetDistance(a_standIn->data.location);
				}
				auto verdict = StandInSilence::Judge(facts);
				if (verdict == StandInSilence::Verdict::kTurn && !CombatReactions::StartCombat(foe, a_standIn)) {
					verdict = StandInSilence::Verdict::kWait;  // the native's own checks said not now: looked at again next frame
				}
				if (!StandInSilence::Done(verdict)) {
					return false;
				}
				if (verdict == StandInSilence::Verdict::kTurn) {
					++foesTurned;
				} else {
					++foesDropped;
				}
				REX::INFO("RemotePlayers: player {}: {:08X}, which fought their stand-in {:08X} as it went, {} (the new one {:08X})", a_remote.id, a_id, from,
					StandInSilence::Name(verdict), a_standIn->GetFormID());
				return true;
			});
			if (book.Empty()) {
				book.Clear();
			}
		}
	}

	void Update()
	{
		Drop3D::Frame();  // the roots held through the engine's last task drain are let go of (Drop3D::Hold)
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto localCell = player ? player->GetParentCell() : nullptr;
		const bool loading = Hud::LoadingScreenUp();

		const auto now = Clock::now();
		ReleaseNetSim(now);
		ReadOurRide(player);  // the actor our player rides, which a friend's stand-in may sit in (StandInRideSeat)
		if (!loading) {
			SendOutOfFriendsFrames(now);  // a companion ordered into a friend's frame copy
			BuryWaitedOut();
			ShareKeptOut();
			Equipment::ShareSeat();  // our player as the frame use hook (the engine's seating thread) reads them
		} else {
			PutKept({});  // the world is going: none of its frames is asked about until it is back, and what the gate had may name another
			Equipment::ClearSeat();
		}
		const auto playedNow = played.Advance(now, loading || GameStop::Now());
		// Our own player's head, for FaceWatch: missing from a loaded 3D (a loading screen takes all 3D; not that).
		const bool oursGone = player && !loading && player->Get3D() && !Face::HasHead(player);
		// What waits in the graveyard, or to be let go of by the engine, and has lost its cell has its record dropped
		// each frame: any change the engine makes to it makes a new one, and the engine unloading it would write that
		// out and crash on the cell it no longer has.
		lostOnWayOut.Keep([](std::uint32_t a_id) { return static_cast<const void*>(RE::TESForm::GetFormByID(a_id)); });
		std::erase_if(graveyard, [&](Grave& a_grave) {
			const auto actor = a_grave.actor.get();
			if (!actor) {
				// Its handle no longer resolves: the engine took it out with its cell (a door, a coc, a fast travel) while it
				// waited, or the handle failed with it still there, which goes on by its id (Lost).
				return Lost(a_grave, now, false);
			}
			if (!actor->GetParentCell()) {
				SaveGuard::ExcludeOurs(actor.get());
			}
			if (!a_grave.disabledAt) {
				if (!SafeToDisable(a_grave, actor.get(), now) || HeldForConversation(a_grave, actor.get(), now) ||
					WaitsForWearer(a_grave, actor.get())) {
					// A stand-in still standing (kept for the player's conversation, mostly) is kept calm like one in use:
					// with its AI off, a fight on it would never end, and would keep us in combat while it waits.
					if (const auto standIn = a_grave.puppet ? actor->As<RE::Actor>() : nullptr) {
						KeepCalm(a_grave.calm, a_grave.player, standIn, player, now);
					}
					return false;
				}
				Disable(a_grave, actor.get(), now);
				return false;
			}
			if (!DeferredDelete::MayDelete(now - *a_grave.disabledAt)) {
				return false;
			}
			actor->SetDelete(true);
			SaveGuard::ExcludeOurs(actor.get());  // marking it deleted made a record of the change
			deleting.push_back({ a_grave.actor, a_grave.id });
			return true;
		});
		std::erase_if(deleting, [](const Deleting& a_deleting) {
			const auto ref = a_deleting.ref.get();
			if (!ref) {
				REX::INFO("RemotePlayers: {:08X}, marked for deletion, is gone", a_deleting.id);
				LetGoOfLost(a_deleting.id);
				return true;
			}
			if (!ref->GetParentCell()) {
				SaveGuard::ExcludeOurs(ref.get());
			}
			return false;
		});
		SaveGuard::Frame();
		UpdatePendingSolid();
		for (auto& [id, remote] : players) {
			remote.states.Frame(now);
			const auto& snaps = remote.states.snapshots;
			movingFrames += !snaps.empty() && snaps.back().state.speed > 0.0f && now - remote.states.arrived < 1s;
			// A stand-in that stands is kept through a silence up to HOLD_LIMIT, held at their newest state (StandInSilence): it
			// used to go at STALE_AFTER, and the NPCs fighting it lost their target.
			const auto standing = GetActor(remote);
			const auto silence = snaps.empty() ? Clock::duration::zero() : now - snaps.back().stamp;
			remote.states.staleAfter = StandInSilence::StaleAfter(standing != nullptr);
			const auto sampled = remote.states.Sample(now);
			NoteSilence(remote, standing, standing && sampled, silence);
			// The newest state's own speed, as for movingFrames: Sample stops a long hold's speed, and those are the holds to count.
			heldFrames += sampled && sampled->held && snaps.back().state.speed > 0.0f && now - remote.states.arrived < 1s;
			aheadFrames += sampled && sampled->ahead && now - remote.states.arrived < 1s;
			// Nowhere we can draw them while they are somewhere our game lacks (their stand-in goes as for a friend elsewhere).
			const auto state = sampled && !remote.place.beyond ? std::optional{ sampled->state } : std::nullopt;

			// A frame copy the engine unloaded with its cell (we walked or travelled off): back under its id with the cell, it
			// is held again; gone, it is forgotten and its record dropped, so the cell never brings it back beside a new one.
			Refresh(remote.frame, remote.id, "frame copy");
			Refresh(remote.parkedCopy, remote.id, "parked frame copy");

			// A light or frame copy the cells were cleared under (a door, a coc, a fast travel) goes, its record first: the
			// engine unloading it would write the record out and crash on the cell it no longer has. A frame copy the
			// stand-in is in is the engine's: only its record goes (it goes with the stand-in).
			if (const auto light = remote.light.get(); Adrift(light.get(), remote.lightTrack.placedAt, now)) {
				++adrift;
				DeleteLight(remote);
			}
			if (const auto frame = remote.frame.get(); Adrift(frame.get(), remote.framePlacedAt, now)) {
				const auto standIn = GetActor(remote);
				if (!standIn || Equipment::PowerArmorFrameOf(standIn).get() != frame.get()) {
					++adrift;
					DeleteFrame(remote, standIn);
				}
			}

			// In power armor with no frame of theirs here to place a copy of, for a second (the first status of a wear names
			// none): from then on their stand-in goes into a copy of a frame every game has (see WornFrame).
			if (remote.frameUnknown.Update(remote.powerArmorOn, ToldFrame(remote) != nullptr, now)) {
				const auto standIn = WornFrame(remote);
				REX::WARN("RemotePlayers: player {} is in power armor, but the frame they told ({:08X}) is {}; their stand-in goes into a copy of {:08X}{}", remote.id, remote.powerArmorFrame,
					remote.powerArmorFrame ? "no frame in this game" : "none", ArmorFrames::STAND_IN_FRAME, standIn ? "" : ", which is no frame in this game either: it wears their clothes, out of its armor");
			}

			if (const auto parked = remote.parkedCopy.get(); Adrift(parked.get(), remote.parkedPlacedAt, now)) {
				++adrift;
				DeleteParked(remote);
			}

			// Before the stand-in is looked at: a friend out of sight can still be wearing our copy of a frame, or have left
			// their frame parked where we are.
			UpdateOriginal(remote, now);
			UpdateParked(remote, GetActor(remote), localCell, player, loading, now);

			auto actor = GetActor(remote);
			// A loading screen (a door, a coc, a fast travel): a stand-in in furniture gets up while its cell is still there
			// (see DeleteActor). Its friend still in it, it sits down again once it is placed.
			if (actor && loading && remote.seatHeld) {
				Puppets::StandUp(actor);
				remote.seatHeld = false;
				remote.seatTries = 0;  // sent in afresh once it is placed and ready again
				remote.seatTryLogged = 0;
				remote.seatLogged = false;
				remote.seatReadySince.reset();
			}
			// So does one in a seat of our copy of what its friend rides (StandInRideSeat), or on its way into one: it rides
			// standing after the load, and is sent in again by the same rules. Its seat keyword stays on it until the engine
			// has let it out (ForgetRideSeat owes it back, and the next updates take it off once it is out).
			if (actor && loading && (remote.rideSeatHeld || remote.rideSeatIn)) {
				Puppets::StandUp(actor);
				ForgetRideSeat(remote);
				remote.rideSeatings.Stood();  // the seat the engine still reports while it gets out is no new seating
				remote.seatReadySince.reset();
			}
			if (!actor && remote.registered) {
				// The game removed our puppet (e.g. cell unload); forget the stale registration. Its form may still be
				// there: it is kept out of saves while it is.
				SaveGuard::Forget(remote.registeredId);
				TakeAway(remote, nullptr, "the game took it from under us (its cell unloaded, or it was deleted)");
			}
			// Down because we laid it down for its downed friend (DownRules::StandInDown) is not broken.
			const bool laid = actor && remote.standInDown.Laid() && DownRules::IsDownState(LifeState(actor)) && !actor->IsDisabled();
			// Its essential override kept (a dead one is replaced below, not made essential).
			const bool dead = actor && DownRules::Dead(LifeState(actor), actor->IsDead(false));
			if (actor && !dead && !actor->IsDisabled() && Puppets::KeepEssential(actor) && essentialPace.Due(now)) {
				REX::WARN("RemotePlayers: player {} stand-in {:08X} was no longer essential here (something took its override away); made essential again ({} since the last line, {} in all)",
					remote.id, actor->GetFormID(), essentialPace.Since(), essentialPace.Count());
			}
			// Down here, not by us (a lethal blow on the essential stand-in): it gets up again where it is, or, its friend down too,
			// lies on as theirs (StandInDown lays it down); replaced only if it won't get up (StandInDown's kReplace, below).
			const bool knocked = actor && !laid && !actor->IsDisabled() && DownRules::IsDownState(LifeState(actor));
			if (knocked) {
				const auto lifeState = LifeState(actor);
				if (remote.standInDown.KnockedDown(remote.downed, now) == DownRules::StandInDown::Do::kGetUp) {
					Puppets::SetDown(actor, false);
					++downedStandIns;
					if (knockedPace.Due(now)) {
						REX::INFO("RemotePlayers: player {} stand-in {:08X} knocked down here (life state {}) while its friend is up; stood up again ({} since the last line, {} in all)",
							remote.id, actor->GetFormID(), lifeState, knockedPace.Since(), knockedPace.Count());
					}
				}
			} else if (actor && !laid && IsBroken(actor)) {
				// Killed here despite being essential (a script's KillEssential), or disabled by something not ours: said, with who
				// killed it, so a stand-in is never replaced without a word.
				++brokenStandIns;
				const auto killer = actor->myKiller.get();
				REX::WARN("RemotePlayers: player {} stand-in {:08X} {} here (life state {}{}) while its friend is {}; placed again", remote.id, actor->GetFormID(),
					actor->IsDisabled() ? "was disabled" : "died", LifeState(actor), killer ? std::format(", killed by {}", RefTag::Of(killer.get())) : std::string{ actor->IsDead(false) ? ", killer unknown" : "" },
					remote.downed ? "down" : "up");
				DeleteActor(remote);
				actor = nullptr;
			}
			// Whether they are drawn here, and whether a stand-in left in a cell that is not ours (we went through a door, or
			// the engine stopped drawing its cell) stays: always replaced when we are inside, and outside when its cell is an
			// interior or the engine no longer draws it (a neighbouring exterior cell is fine, and so is one still attaching).
			// A stand-in used to stay when we stepped from an interior into the open: stuck in the unloaded interior, never
			// moving, with its power armor frame placed at that stale spot.
			StandInRange::Sight sight;
			sight.sameSpace = state && localCell && !loading && SameSpace(*state, localCell);
			if (sight.sameSpace) {
				sight.weInside = localCell->IsInterior();
				sight.x = state->x;
				sight.y = state->y;
				sight.ourX = player->data.location.x;
				sight.ourY = player->data.location.y;
				sight.gridsToLoad = GridsToLoad();
				sight.standIn = StandInOf(actor, localCell);
			}
			const auto look = StandInRange::Frame(remote.range, sight, now);
			if (!look.visible) {
				const StandInSilence::NoneFacts none{
					.sampled = sampled.has_value(),
					.heardAny = !snaps.empty(),
					.silence = silence,
					.beyond = remote.place.beyond,
					.loading = loading,
					.sameSpace = sight.sameSpace,
				};
				remote.noStandIn = StandInSilence::WhyNone(none);
				if (actor) {
					silentTakenAway += !none.sampled && none.heardAny && none.silence > StandInSilence::HOLD_LIMIT;
					TakeAway(remote, actor, remote.noStandIn);
				}
				continue;
			}
			// Their spot, unless it is ours: never through our own body (StandInSpace). Placed, followed by its frame copy, checked
			// for holding still and put there each frame from this.
			const auto spot = SpotOf(remote, *state, player);

			if (actor && look.left != StandInRange::Left::kKeep) {
				++leftBehind;
				respawnWaits += look.left == StandInRange::Left::kReplaceLater;
				TakeAway(remote, actor, look.left == StandInRange::Left::kReplaceLater ? "never drawn where it was placed (none placed again for a moment)" : "left in a cell that is not ours, or one no longer drawn");
				actor = nullptr;
			}

			// Out of their armor while the stand-in is still in its frame: it goes, and a fresh one is placed just below. So
			// does one the engine has in its frame but never gave the power armor skeleton (the rebuild the switch-in queued
			// did not come): the fresh one is tried afresh, and the tries of this wear add up (ArmorFrames::MAX_SWITCH_TRIES).
			// So does one in its frame on the power armor skeleton whose legs stay still while they walk in our sight: its
			// graph plays nothing (ArmorFrames::STILL_LIMIT).
			if (actor) {
				UpdateStride(remote, actor, *state, player, playedNow);
				switch (ArmorFrames::ChooseSwitch(SwitchFactsOf(remote, actor, now, playedNow))) {
				case ArmorFrames::Switch::kOut:
					LeaveArmor(remote, actor, localCell, now, playedNow);
					actor = nullptr;
					break;
				case ArmorFrames::Switch::kStuck:
					++remote.switchTries;
					++switchFails;
					REX::WARN("RemotePlayers: player {} stand-in {:08X} is still on its own skeleton {} ms after it was switched into its frame copy; placed again (try {} of {})", remote.id, actor->GetFormID(),
						std::chrono::duration_cast<std::chrono::milliseconds>(playedNow - remote.switchedAt).count(), remote.switchTries, ArmorFrames::MAX_SWITCH_TRIES);
					DeleteActor(remote);
					actor = nullptr;
					break;
				case ArmorFrames::Switch::kStill:
					++remote.switchTries;
					++switchFails;
					++stillStandIns;
					REX::WARN("RemotePlayers: player {} stand-in {:08X} in its frame plays no walk: its legs stayed still {} ms while they walked; placed again (try {} of {}; {})", remote.id, actor->GetFormID(),
						std::chrono::duration_cast<std::chrono::milliseconds>(remote.stride.Still()).count(), remote.switchTries, ArmorFrames::MAX_SWITCH_TRIES, GraphInfo::Describe(actor));
					DeleteActor(remote);
					actor = nullptr;
					break;
				case ArmorFrames::Switch::kRemedy:
					{
						// Tried in place first, a different way each time (ArmorFrames::Remedy), each with STILL_LIMIT again.
						const auto remedy = ArmorFrames::RemedyOf(remote.remedies);
						++remote.remedies;
						++remediesTried;
						REX::WARN("RemotePlayers: player {} stand-in {:08X} in its frame plays no walk: its legs stayed still {} ms while they walked; {} (remedy {} of {}; {}; {})", remote.id,
							actor->GetFormID(), std::chrono::duration_cast<std::chrono::milliseconds>(remote.stride.Still()).count(),
							remedy == ArmorFrames::Remedy::kSetUp ? "its graph is set up afresh" : "the engine runs its own update a moment", remote.remedies, ArmorFrames::MAX_REMEDIES,
							Puppets::DescribeGraphSetUp(actor), GraphInfo::Describe(actor));
						if (remedy == ArmorFrames::Remedy::kSetUp) {
							Puppets::ForceGraphSetUp(actor);
						} else {
							// As around every switch-in before 0.8.10, when the stand-ins in their frames walked: its own update,
							// AI and all, whose tail sets up a graph the rebuild left waiting; then it is driven again from its base state.
							Puppets::AllowAI(actor, std::chrono::duration_cast<std::chrono::milliseconds>(ArmorFrames::OWN_UPDATE));
							remote.ownUpdateUntil = now + ArmorFrames::OWN_UPDATE;
							Puppets::GraphRebuilt(actor);
						}
						remote.stride = {};
					}
					break;
				case ArmorFrames::Switch::kKept:
					// No try left: in its frame it stays, as its friend is in theirs. Placed again, it was shown out of its armor
					// beside an empty frame (live 2026-10-18).
					if (!remote.stillKept) {
						remote.stillKept = true;
						++keptStill;
						REX::WARN("RemotePlayers: player {} stand-in {:08X} in its frame plays no walk: its legs stayed still {} ms while they walked; no try left, kept in its frame ({})", remote.id,
							actor->GetFormID(), std::chrono::duration_cast<std::chrono::milliseconds>(remote.stride.Still()).count(), GraphInfo::Describe(actor));
					}
					break;
				default:
					break;
				}
			}

			if (!actor) {
				if (!remote.face && now - remote.knownAt < FACE_GRACE) {
					continue;  // their face is on its way
				}
				if (!look.mayPlace) {
					remote.noStandIn = "the last one was never drawn where it stood: none placed for a moment";
					continue;  // the last one was never drawn where it stood
				}
				auto placed = *state;
				placed.x = spot.x;
				placed.y = spot.y;
				placed.z = spot.z;
				actor = Spawn(remote, placed, localCell);
				if (!actor) {
					remote.spawnFailed = true;
					remote.noStandIn = "placing one failed";
					continue;
				}
				++spawns;
				StandInRange::Placed(remote.range, now);
				remote.actor = actor->GetHandle();
				remote.registered = actor;
				remote.registeredId = actor->GetFormID();
				StandInGear::Placed(remote.gear);
				remote.shownName.clear();
				remote.lastTarget.reset();
				remote.calm = {};
				// Still in their armor (it was replaced through a door, after a load, with a new look, or for a skeleton that
				// never came): this one goes into a copy as soon as both are loaded, at once. The tries that did not take in
				// this wear are kept: placed again and again for a rebuild that never comes, it would never give up.
				remote.switchTriedAt = {};
				remote.switchedAt = {};
				remote.armorSkeleton = nullptr;
				remote.stride = {};
				remote.switchGaveUp = false;
				remote.stillKept = false;
				remote.remedies = 0;
				remote.standInDown = {};  // a fresh stand-in stands: laid down again if they are down
				remote.pickSince.reset();
				remote.keyPutAt = {};
				remote.pickLogged = -1;
				if (remote.faceOwnHead && !remote.draw.plain) {
					FaceWatch::Placed(remote.faceWatch, now);
				}
				remote.spawnFailed = false;
				remote.noStandIn = "";
				StandInDraw::Placed(remote.draw);
				remote.root3D = {};
			}
			// Its 3D as this frame finds it: when it came or changed, and whether a rebuild we asked for came in.
			See3D(remote.root3D, remote.id, actor, now, "");
			// The NPCs that fought their last stand-in as it went, turned on this one once it can be fought.
			TurnFoes(remote, actor, now);

			// Placed with their own head: the engine builds it as the stand-in loads, or is asked once more, or their head
			// is given up here, for the settler's (FaceWatch.h). Our own head is watched meanwhile: it once went with such a
			// copy. In power armor its 3D is the frame's (ArmorFrames), not looked at.
			if (remote.faceOwnHead && !remote.draw.plain) {
				FaceWatch::Facts facts;
				// A 3D still loading (or no process) is not yet "loaded with no head": a rebuild asked then is dropped by the
				// engine (RebuildHeld), so the watch waits as for a load.
				facts.has3D = actor->Get3D() != nullptr && !RebuildHeld(actor);
				facts.hasFace = facts.has3D && Face::HasHead(actor);
				facts.busy = Equipment::InPowerArmor(actor) || remote.inPowerArmor;
				facts.oursGone = oursGone;
				const auto outcome = FaceWatch::Frame(remote.faceWatch, facts, now);
				switch (outcome.then) {
				case FaceWatch::Then::kRebuild:
					REX::INFO("RemotePlayers: player {} stand-in {:08X} loaded with no head on it; asked the engine to build its 3D again", remote.id, actor->GetFormID());
					AskRebuild(remote, actor, now);
					break;
				case FaceWatch::Then::kGiveUp:
					Face::GaveUp(remote.id, outcome.why == FaceWatch::Why::kOurs);
					if (outcome.why == FaceWatch::Why::kOurs) {
						FaceWatch::TakenBy(ourHead, now);
					}
					remote.faceFallback = true;
					remote.faceBaseId = 0;  // a copy with the settler's face is made at the next placement
					remote.faceTried = false;
					remote.faceOwnHead = false;
					DeleteActor(remote);
					continue;
				case FaceWatch::Then::kBuilt:
					Face::Built(remote.id, actor->GetFormID());
					break;
				case FaceWatch::Then::kNothing:
					break;
				}
			}

			UpdateLight(remote, actor, localCell, now);
			UpdatePowerArmor(remote, actor, localCell, spot, state->heading, now, playedNow);
			// Held for their furniture, it is not where its target is: no hold to check. Nor riding (in our copy of their vertibird
			// it is not at their spot either).
			if (UpdateSeat(remote, actor, spot, now, playedNow) || remote.ride || remote.rideSeatHeld) {
				remote.lastTarget.reset();
			} else {
				CheckHold(remote, actor, spot, sampled->OwnSpeed(), now);
			}

			// Its switch into its frame still under way: its 3D is being swapped.
			const bool switching = remote.inPowerArmor && !(Equipment::InPowerArmor(actor) && OnArmorSkeleton(remote, actor, playedNow)) &&
			                       remote.switchTries < ArmorFrames::MAX_SWITCH_TRIES;
			// Down in their game: lying where they lie here too, in or out of its frame, and up again when they are
			// (DownRules::StandInDown). Not while its frame switch is still under way (it would lie down beside the empty
			// frame, then be switched in lying), nor in furniture.
			{
				const bool ready = actor->Get3D() != nullptr && !switching && !remote.seatHeld && !Puppets::FurnitureOf(actor);
				const bool lying = DownRules::IsDownState(LifeState(actor));
				const auto& down = remote.standInDown;
				const auto  stoodUp = down.stoodUp;
				switch (remote.standInDown.Frame(remote.downed, ready, lying, now)) {
				case DownRules::StandInDown::Do::kLieDown:
					Puppets::SetDown(actor, true);
					++laidDown;
					REX::INFO("RemotePlayers: player {} is down; stand-in {:08X} lies down where they are (in power armor={}, life state {})", remote.id, actor->GetFormID(), Equipment::InPowerArmor(actor),
						LifeState(actor));
					break;
				case DownRules::StandInDown::Do::kGetUp:
					Puppets::SetDown(actor, false);
					REX::INFO("RemotePlayers: player {} is up; stand-in {:08X} gets up (life state {})", remote.id, actor->GetFormID(), LifeState(actor));
					break;
				case DownRules::StandInDown::Do::kReplace:
					++wouldNotGetUp;
					REX::WARN("RemotePlayers: player {} is up, but stand-in {:08X} stayed down (life state {}); placed again", remote.id, actor->GetFormID(), LifeState(actor));
					DeleteActor(remote);
					continue;
				case DownRules::StandInDown::Do::kNone:
					break;
				}
				if (down.stoodUp != stoodUp) {
					++stoodUpDown;
					Puppets::SetDown(actor, false);  // driven again until it is laid down again
					REX::WARN("RemotePlayers: player {} is down, but stand-in {:08X} got up here (life state {}); laid down again in a moment", remote.id, actor->GetFormID(), LifeState(actor));
				}
			}

			// Shown when looking at them, instead of the NPC's name, with their health when hurt.
			if (auto label = NameTag(remote); label != remote.shownName && actor->extraList) {
				actor->extraList->SetOverrideName(label.c_str());
				remote.shownName = std::move(label);
			}

			// Dressed as the engine has it (ArmorFrames::ChooseDress; StandInGear::Dress says what goes on). Apply empties the
			// inventory first (it keeps the frame item, but would take the rest of what the frame put on it), so in a frame only the pieces and
			// weapons are put on; what it wears besides them is not looked at there. In its frame but still on its own body
			// (the rebuild the switch-in queued has not run), nothing is put on or looked at: the pieces would hang off the
			// wrong skeleton. A change they reported while it is dressed is put on over what it wears (WearOnStandIn takes off what
			// they no longer have on and leaves the rest), at most once a StandInGear::CHANGE_GAP; its gun is put away and
			// drawn again only when it was taken off it or swapped: over a hat or their last grenade, their shots went silent.
			const bool inArmor = Equipment::InPowerArmor(actor);
			const auto dress = ArmorFrames::ChooseDress(inArmor, inArmor && OnArmorSkeleton(remote, actor, playedNow));
			const auto shown = [&] { return dress == ArmorFrames::Dress::kArmor ? Kept(Equipment::Read(actor), dress) : Equipment::Read(actor); };
			const auto dressing = StandInGear::Dress(remote.gear, dress, actor->Get3D() != nullptr && Equipment::ReadyForItems(actor, "stand-in dressing"), now, HandWeapon,
				[&](const std::vector<std::uint32_t>& a_worn) { return StandInGear::Wears(Wearable(shown()), Wearable(Kept(a_worn, dress)), HandWeapon); });
			switch (dressing.put) {
			case StandInGear::Put::kApply:
				if (Equipment::Apply(actor, Outfit(remote, dress), remote.gear.mods)) {
					StandInGear::TookAway(remote.gear, now);
				}
				break;
			case StandInGear::Put::kWear:
				if (Equipment::WearOnStandIn(actor, Outfit(remote, dress), remote.gear.mods)) {
					StandInGear::TookAway(remote.gear, now);  // the gun's new copy goes on in a moment
				}
				break;
			case StandInGear::Put::kWearInArmor:
				if (Equipment::WearInArmor(actor, Outfit(remote, dress), remote.gear.mods)) {
					StandInGear::TookAway(remote.gear, now);
				}
				break;
			case StandInGear::Put::kNone:
				break;
			}
			// Told to the game as loaded again once dressed (StandInLoaded.h). Mods that change a character's look (High Heels
			// System's lift) look at it at its load event, when it was still naked.
			if (dressing.put != StandInGear::Put::kNone) {
				std::vector<std::uint32_t> armor;
				for (const auto item : Outfit(remote, dress)) {
					if (const auto form = RE::TESForm::GetFormByID(item); form && form->GetFormType() == RE::ENUM_FORM_ID::kARMO) {
						armor.push_back(item);
					}
				}
				std::ranges::sort(armor);
				StandInLoaded::Dressed(remote.loadTold, now, std::move(armor), dressing.put == StandInGear::Put::kApply);
			}
			if (StandInLoaded::Pending(remote.loadTold) &&
				StandInLoaded::Due(remote.loadTold, actor->Get3D() != nullptr, Equipment::BipedHolds(actor, Outfit(remote, dress)), now)) {
				Equipment::SendLoaded(actor);
				++loadsTold;
			}
			gearChanges += dressing.change;
			// Gear put on or taken off, a gun drawn again: what its tree becomes is not a rebuild of ours coming in (a swap of
			// outfit can replace as many nodes as one), so the tree watch takes it in (DeferredDelete::GearChanged).
			if (dressing.put != StandInGear::Put::kNone || dressing.redraw) {
				DeferredDelete::GearChanged(remote.root3D, now);
			}
			// The grenade it carries for their throws shows in its hand only while it plays one.
			WeaponFire::SweepHand(actor);
			if (dressing.redraw) {
				Puppets::RedrawWeapon(actor);
				++redraws;
			}
			if (dressing.refit) {
				++equipmentFixesTotal;
				std::string worn, wanted;
				for (const auto item : Wearable(shown())) worn += std::format("{:08X} ", item);
				for (const auto item : Wearable(Kept(remote.gear.worn, dress))) wanted += std::format("{:08X} ", item);
				REX::INFO("RemotePlayers: player {} stand-in isn't wearing their gear; dressing it again (wears {} wants {})", remote.id, worn, wanted);
			}

			// In their Pip-Boy: the stand-in checks its own wrist, again and again, and lowers it as they close theirs
			// (StandInPipboy). Only standing on its own feet and still: not in its frame or furniture, not down.
			StandInPipboy::Facts pipboyFacts;
			pipboyFacts.inPipboy = remote.menu == Protocol::MenuKind::kPipboy;
			pipboyFacts.standIn = actor->GetFormID();
			pipboyFacts.ready = actor->Get3D() && !inArmor && !remote.inPowerArmor && !remote.powerArmorOn && !remote.seat && !remote.seatHeld && !remote.rideSeatHeld && !remote.downed &&
			                    remote.health > 0 && state->speed < 1.0f;
			const auto pipboyDo = StandInPipboy::Frame(remote.pipboy, pipboyFacts, now);
			if (pipboyDo != StandInPipboy::Do::kNothing) {
				ClickWatch::Note(ClickRates::Source::kEmote);
			}
			switch (pipboyDo) {
			case StandInPipboy::Do::kRaise:
				{
					const auto npc = actor->GetNPC();
					ConsoleQueue::Run(std::format("{:08X}.playidle {}", actor->GetFormID(), StandInPipboy::RaiseFor(npc && npc->IsFemale())));
				}
				break;
			case StandInPipboy::Do::kLower:
				ConsoleQueue::Run(std::format("{:08X}.playidle {}", actor->GetFormID(), StandInPipboy::LOWER));
				break;
			case StandInPipboy::Do::kNothing:
				break;
			}

			KeepCalm(remote.calm, remote.id, actor, player, now);
			// Our player let through it while held by it or with it put inside our body (StandInPass).
			Pass(remote, actor, player, spot, now);

			// No 3D yet (a fresh stand-in, for about a second): no update of the engine's runs for it, so nothing of Puppets'
			// moves it, and it stood where it was placed, where its friend's path was a moment before their travel or teleport
			// reached the state it is drawn from. Its 3D came in there, 400 to 3400 units from them, a frame before our update
			// put it on its path, with the mode on or off. Its reference goes with them here instead: the engine makes its
			// character controller where the reference stands as its 3D comes in (Actor's +C5F600, ID 2229704, from
			// data.location, +CBFDB0), and Actor::SetPosition (+C60B50, ID 2229706) with no controller sets the reference alone.
			// Not one marked for deletion, nor while it is held for furniture or switching into its power armor frame (both
			// place it themselves).
			if (!actor->Get3D() && !actor->IsDeleted() && !remote.seat && !remote.seatHeld && !switching) {
				actor->SetPosition(spot, true);
			}

			// Pushed off our own spot (StandInSpace): its path, which the engine's update goes by, is moved as far.
			auto path = sampled->path;
			for (std::uint8_t i = 0; i < path.count; ++i) {
				path.points[i].x += spot.x - state->x;
				path.points[i].y += spot.y - state->y;
				path.points[i].z += spot.z - state->z;
			}
			Puppets::Motion motion{
				.position = spot,
				.heading = state->heading,
				.speed = state->speed,
				.direction = Protocol::UnpackDirection(state->direction),
				.pitch = sampled->pitch,
				.moveMode = state->moveMode,
				.flags = state->flags,
				.path = path,
				.rate = RealTime::PlayerRate(remote.id),
				.place = switching,  // not glided across the swap of its 3D (Puppets::Drive)
			};
			// Riding a vertibird: legs still, never falling, in our copy of the bird when we have it where theirs is, and seated in
			// it while our player rides it too (StandInRideSeat); got up out of it the moment that ends.
			const auto rideCopy = remote.ride ? RideMotion(remote, actor, spot, motion) : nullptr;
			UpdateRideSeat(remote, actor, rideCopy, state->flags, motion, playedNow);
			Puppets::SetTarget(actor, motion);
		}
		// Each friend near us, shown or not: after the pass above, whichever way it left them (StandInDraw.h).
		for (auto& [id, remote] : players) {
			// Out of the engine's actor fade first (StandInFade.h): a fade it holds a stand-in in is ended here, not mended by placing
			// it again (a fresh one starts the same fade).
			if (!loading) {
				KeepShown(remote, player, now);
			}
			WatchDrawn(remote, player, localCell, loading, now);
		}
		KeepUsCalm(player, now);
		// Our head still gone a moment after the stand-in that took it went: asked back, once.
		if (FaceWatch::RepairDue(ourHead, oursGone, now)) {
			Face::RepairOurs();
		}
	}


	std::string Describe()
	{
		std::string out;
		for (const auto& [id, remote] : players) {
			const auto actor = GetActor(remote);
			const auto& snaps = remote.states.snapshots;
			const auto& last = snaps.empty() ? Protocol::PlayerState{} : snaps.back().state;
			// Average time between the states we hold (about the last second).
			const auto gap = snaps.size() > 1 ? std::chrono::duration_cast<std::chrono::milliseconds>(snaps.back().stamp - snaps.front().stamp).count() /
			                                        static_cast<long long>(snaps.size() - 1) :
			                                    0;
			// In power armor: whether the engine has the stand-in in its frame (and switch-ins that did not take), whether its
			// 3D is on the power armor skeleton yet, how many of their pieces it has on, and its frame copy (worn by it,
			// loading, hidden or shown).
			std::string armor;
			const bool  in = actor && Equipment::InPowerArmor(actor);
			if (actor && (remote.powerArmorOn || remote.inPowerArmor || in)) {
				const auto pieces = [](const std::vector<std::uint32_t>& a_items) { return std::ranges::count_if(Wearable(a_items), PowerArmorPiece); };
				const auto frame = remote.frame.get();
				const bool engaged = in && frame && Equipment::PowerArmorFrameOf(actor).get() == frame.get();
				const auto root = frame ? frame->Get3D() : nullptr;
				armor = std::format(" in={} skel={} tries={} pieces={}/{} copy={} stillMs={}", in, Equipment::HasPowerArmorSkeleton(actor), remote.switchTries, pieces(Equipment::Read(actor)), pieces(remote.gear.items),
					!frame ? "none" : engaged ? "worn" : !root ? "loading" : root->GetAppCulled() ? "hidden" : "shown",
					std::chrono::duration_cast<std::chrono::milliseconds>(remote.stride.Still()).count());
			}
			// Their frame when every game has it, and whether ours is hidden while they wear theirs.
			if (remote.powerArmorFrameRef || remote.original) {
				const auto original = remote.original.get();
				armor += std::format(" frameRef={:08X} oursHidden={}", remote.powerArmorFrameRef, original != nullptr);
			}
			// The furniture they use: theirs (reference, base), ours of it, and whether the stand-in is held for it and in it.
			if (remote.seat) {
				const auto ourSeat = remote.seatRef.get();
				const auto seatIn = actor ? Puppets::FurnitureOf(actor) : RE::NiPointer<RE::TESObjectREFR>{};
				armor += std::format(" seat={:08X}/{:08X} ours={:08X} held={} in={:08X} tries={}", remote.seat->ref, remote.seat->base, ourSeat ? ourSeat->GetFormID() : 0, remote.seatHeld, seatIn ? seatIn->GetFormID() : 0, remote.seatTries);
			}
			// The actor they ride (a vertibird), its race, their spot in it, and whether the stand-in rides in our copy of it.
			if (remote.ride) {
				armor += std::format(" ride={:08X}/{:08X} quest={:08X}/{} at=({:.0f},{:.0f},{:.0f}) inCopy={} copy={:08X} ridesInCopy={} ridesAtSpot={}", remote.ride->vehicle, remote.ride->race, remote.ride->quest,
					remote.ride->alias, remote.ride->x, remote.ride->y, remote.ride->z, remote.rideMounted, remote.rideVehicle, ridesInCopy, ridesAtSpot);
			}
			// Whether its stand-in sits in a seat of our copy (StandInRideSeat), why or why not, and the counts for every friend.
			if (remote.ride || remote.rideSeatHeld || remote.rideSeatIn) {
				armor += std::format(" rideSeat={} seat={} held={} carry={} tries={} seatings={} clashes={} gaveUp={} missed={} ourRide={:08X} ourMarker={} flown={:.0f} aboard={} beside={} seatsTaken={} stands={} misses={} notCarried={} clashed={} bridged={} ridesBeside={}",
					remote.rideSeatWhy ? StandInRideSeat::WhyText(*remote.rideSeatWhy) : "-", remote.rideSeatKeys.given ? StandInRideSeat::SeatName(remote.rideSeatKeys.given->seat) : std::string_view{ "-" }, remote.rideSeatHeld, remote.rideSeatCarry, remote.rideSeatTries, remote.rideSeatings.count,
					remote.rideSeatClashes, remote.rideSeatGaveUp, remote.rideSeatMissedAt.has_value(), ourRide, ourRideMarker, ourBoard.farthest, remote.rideOccupants.size(), remote.rideBeside.has_value(), rideSeatsTaken,
					rideSeatStands, rideSeatMisses, rideSeatNotCarried, rideSeatClashed, rideSeatBridged, ridesBeside);
			}
			// The menu they are in, and the Pip-Boy raises (and early lowers) played on their stand-ins.
			if (remote.menu != Protocol::MenuKind::kNone || remote.pipboy.raises) {
				armor += std::format(" menu={} pipboyRaises={} lowers={} raised={}", remote.menu, remote.pipboy.raises, remote.pipboy.lowers, remote.pipboy.raised);
			}
			// Moving, found elsewhere than its last update put it (Puppets::EngineMovesOf): the engine moved it between our updates.
			const auto moves = actor ? Puppets::EngineMovesOf(actor) : Puppets::EngineMoves{};
			out += std::format("{}[{} '{}' puppet={:08X} x={:.0f} y={:.0f} cell={:08X} ws={:08X} gapMs={} delayMs={} pa={}/{} frame={:08X} offSpot={}/{} worst={:.1f} engineMoved={}/{} movedWorst={:.1f}{}]",
				out.empty() ? "" : " ", id, remote.name, actor ? actor->GetFormID() : 0,
				last.x, last.y, last.cell, last.worldspace, gap, static_cast<int>(remote.states.delay * 1000.0f), remote.powerArmorOn, remote.inPowerArmor, remote.powerArmorFrame,
				remote.hold.off, remote.hold.frames, remote.hold.worst, moves.moved, moves.frames, moves.worst, armor);
		}
		if (originalsHidden) {
			out += std::format(" originalsHidden={}", originalsHidden);
		}
		if (parkedPlaced) {
			out += std::format(" parkedFrames={}", parkedPlaced);
		}
		if (framesBack || framesUnloaded) {
			out += std::format(" framesUnloaded={} framesBack={}", framesUnloaded, framesBack);
		}
		if (framesKeptOut) {
			out += std::format(" framesKeptOut={}", framesKeptOut.load());
		}
		if (othersSentOut || sendOutsFailed) {
			out += std::format(" othersSentOut={} sendOutsFailed={}", othersSentOut, sendOutsFailed);
		}
		if (sendOutsHeld || sendOutsDropped || sendOutsAfterLoad) {
			out += std::format(" sendOutsHeld={} sendOutsDropped={} sendOutsAfterLoad={}", sendOutsHeld, sendOutsDropped, sendOutsAfterLoad);
		}
		if (copiesWaited || !waitingOut.empty()) {
			out += std::format(" copiesWaited={} waiting={}", copiesWaited, waitingOut.size());
		}
		if (seatsEntered || seatsMissed || seatsLeft) {
			out += std::format(" seatsIn={} seatsMissed={} seatsLeft={}", seatsEntered, seatsMissed, seatsLeft);
		}
		if (switchesIn || switchesOut || switchFails) {
			out += std::format(" armorIn={} armorOut={} armorFails={} armorStill={} armorKept={} armorRemedies={}", switchesIn, switchesOut, switchFails, stillStandIns, keptStill, remediesTried);
		}
		if (movingFrames) {
			out += std::format(" held={}/{} ahead={}", heldFrames, movingFrames, aheadFrames);
			out += std::format(" lights={} frames={}/{} spawns={} leftBehind={} standInsKnocked={} standInsKilled={} respawnWaits={} adrift={} graveyard={}/{} keptThroughSave={}/{} notKeptForSave={}/{}", lightsPlaced, framesPlaced, framesFollowed, spawns, leftBehind, downedStandIns, brokenStandIns, respawnWaits, adrift,
				graveyard.size(), flushedBeforeSave, standInsKept, framesKept, notKept, npcCopiesNotKept);
			if (unseenSaid || unseenRebuilds || unseenReplaced || unseenPlain || unseenKept || seenAgain || unseenHeld) {
				out += std::format(" unseen={}/{}/{}/{}/{}/{} unseenRetried={} unseenCapped={} unseenMovedOn={} unseenApart={} unseenHeld={}", unseenSaid, unseenRebuilds, unseenReplaced,
					unseenPlain, unseenKept, seenAgain, unseenRetried, unseenCapped, unseenMovedOn, unseenApart, unseenHeld);
			}
			if (settleCapped || rebuildsIn || goneWithCell || lostButThere || lostOther || treeAgain) {
				out += std::format(" rebuildsIn={} settleCapped={} goneWithCell={} lostButThere={} lostOther={} treeAgain={}", rebuildsIn, settleCapped, goneWithCell,
					lostButThere, lostOther, treeAgain);
			}
			if (fadesEnded || fadesRooted || fadesApplied) {
				out += std::format(" fades={}/{}/{}", fadesEnded, fadesRooted, fadesApplied);
			}
		}
		// Silences a stand-in was kept through, and the NPCs that fought one as it went (StandInSilence).
		out += std::format(" silentHolds={} silentOutlasted={} silentTakenAway={} foesKept={} foesTurned={} foesDropped={}", silentHolds, silentOutlasted, silentTakenAway, foesKept,
			foesTurned, foesDropped);
		if (laidDown || wouldNotGetUp) {
			out += std::format(" laidDown={} stoodUpDown={} wouldNotGetUp={}", laidDown, stoodUpDown, wouldNotGetUp);
		}
		if (spacedFrames) {
			out += std::format(" spaced={}", spacedFrames);
		}
		if (passedPushed || passedInside) {
			out += std::format(" letThrough={} letThroughInside={} letThroughFrames={}", passedPushed, passedInside, passFrames);
		}
		if (equipmentFixesTotal) {
			out += std::format(" gearFixes={}", equipmentFixesTotal);
		}
		if (gearChanges || redraws) {
			out += std::format(" gearChanges={} redraws={}", gearChanges, redraws);
		}
		if (loadsTold) {
			out += std::format(" loadsTold={}", loadsTold);
		}
		if (calmed || ours.clears) {
			out += std::format(" calmed={} oursCalmed={}", calmed, ours.clears);
		}
		if (const auto puppets = Puppets::Describe(); !puppets.empty()) {
			out += " " + puppets;
		}
		if (lostKept) {
			out += std::format(" lostOnWayOut={}/{}", lostOnWayOut.Size(), lostKept);
		}
		if (heldForConversation) {
			out += std::format(" heldForTalk={}", heldForConversation);
		}
		return out.empty() ? "none" : out;
	}
}
