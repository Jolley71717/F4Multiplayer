#include "game/NpcSync.h"

#include "MainThread.h"
#include "AttackBook.h"
#include "NpcNames.h"
#include "game/ActorMods.h"
#include "game/AmbushShare.h"
#include "game/ConsoleQueue.h"
#include "game/OurActs.h"
#include "game/AimPoint.h"
#include "game/ArmorFrames.h"
#include "game/CombatReactions.h"
#include "game/CommandMeter.h"
#include "game/CopyDown.h"
#include "game/CopyWatch.h"
#include "game/CreatureGait.h"
#include "game/DownRules.h"
#include "game/EffectHold.h"
#include "game/EffectWatch.h"
#include "game/CompanionRules.h"
#include "game/Companions.h"
#include "game/Dialogue.h"
#include "game/EnableParents.h"
#include "game/Equipment.h"
#include "game/FrameClock.h"
#include "game/FrameLoans.h"
#include "game/FrameShare.h"
#include "game/FriendlyHandOff.h"
#include "game/Gait.h"
#include "game/GameStop.h"
#include "game/HandOffClaim.h"
#include "game/Hud.h"
#include "game/LinkedTargets.h"
#include "game/LoadingNotice.h"
#include "game/MirrorClock.h"
#include "game/MirrorFrames.h"
#include "game/ParkedSuits.h"
#include "game/MirrorGait.h"
#include "game/MirrorGear.h"
#include "game/MotionDrive.h"
#include "game/MoveSync.h"
#include "game/NpcClaims.h"
#include "game/NpcHands.h"
#include "game/NpcHold.h"
#include "game/NpcNameRules.h"
#include "game/NpcNaming.h"
#include "game/NpcPlace.h"
#include "game/NpcSeatCopy.h"
#include "game/NpcSeatRules.h"
#include "game/OpenMenus.h"
#include "game/Papyrus.h"
#include "game/PauseHandOff.h"
#include "game/PlacedScenes.h"
#include "game/Prediction.h"
#include "game/Puppets.h"
#include "game/QuestNpcHold.h"
#include "game/QuestPlacements.h"
#include "game/QuestPutBack.h"
#include "game/QuestStageLayout.h"
#include "game/QuestSync.h"
#include "game/RaidWard.h"
#include "game/RealTime.h"
#include "game/RemoteEdits.h"
#include "game/RemotePlayers.h"
#include "game/RetryBudget.h"
#include "game/RolledGear.h"
#include "game/RollHook.h"
#include "game/Rolls.h"
#include "game/SaveGuard.h"
#include "game/Seats.h"
#include "game/SessionDeaths.h"
#include "game/SettlerCommand.h"
#include "game/Spawns.h"
#include "game/StageLog.h"
#include "game/StageRules.h"
#include "game/StandInRange.h"
#include "game/StoreLinks.h"
#include "game/TakeoverFight.h"
#include "game/TalkOwner.h"
#include "game/TalkReplay.h"
#include "Text.h"
#include "game/Story.h"
#include "game/WaveOrder.h"
#include "game/WeaponFire.h"
#include "game/WeaponOut.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"
#include "net/PlayerHitRules.h"

#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_set>

namespace NpcSync
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr auto SCAN_INTERVAL = 250ms;
		constexpr auto PUT_BACK_INTERVAL = 2s;  // looks for NPCs a quest placed that stand elsewhere (QuestPutBack)
		// NPCs fighting or near a player send 20 states a second, the rest 10 (every other tick).
		constexpr auto  STATE_INTERVAL = 50ms;
		constexpr float FAST_RANGE = 3000.0f;  // game units from any player
		// While we talk to an NPC we run, we claim it again this often so nobody takes it over
		// mid-conversation (the server refuses takeovers within 5 s of a claim). What our hits ask for: NpcClaims.
		constexpr auto TALK_CLAIM_INTERVAL = 2s;
		// Render far enough in the past to have two states to blend: less for NPCs sending 20 a
		// second than for those sending 10. Changes are eased in so the NPC doesn't jump.
		constexpr auto  FAST_DELAY = 100ms;
		constexpr auto  SLOW_DELAY = 150ms;
		constexpr auto  FAST_GAP = 70ms;  // average time between states for FAST_DELAY
		constexpr float DELAY_SLEW_MS = 2.0f;  // per frame
		// A slow game reads the network once a frame: the delay also covers one of our frames.
		constexpr float DELAY_SLACK_MS = 20.0f;
		constexpr float MAX_DELAY_MS = 250.0f;
		float           frameMs = 1000.0f / 60.0f;  // ours, smoothed
		Clock::time_point lastFrame{};
		constexpr auto STALE_AFTER = 1s;
		// No states for this long, or the owner's copy this far from ours: ours runs its own AI (NpcPlace::Follows).
		constexpr auto  LOST_AFTER = NpcPlace::LOST_AFTER;
		constexpr float MAX_FOLLOW_DISTANCE = NpcPlace::MAX_FOLLOW_DISTANCE;
		// An NPC we run that is this far from us, and much nearer a friend, is given to their game:
		// our game's AI only reacts to our player, so it would ignore the friend standing next to it.
		constexpr float HANDOFF_FROM = 6000.0f;
		constexpr float HANDOFF_TO = 4000.0f;  // the friend must be this close (and at most half as far)
		// Not claimed back for HandOffClaim::CLAIM_WAIT (the friend's game claims it), not handed off again for
		// HandOffClaim::RETRY, and one that came back to us unclaimed from the same player twice in a row not for that
		// player for HandOffClaim::BACKOFF (HandOffClaim.h). Not for a friend whose game a menu stops (PauseHandOff::Stopped).
		// A friendly NPC is handed to a friend standing next to it much sooner (FriendlyHandOff.h): a copy runs no AI, so
		// it never greets them, turns to them or plays its idles for them.
		constexpr std::size_t MAX_SNAPSHOTS = 16;

		constexpr std::uint32_t CURRENT_COMPANION_FACTION = 0x00023C01;

		struct Snapshot
		{
			Clock::time_point  received;
			Protocol::ActorState state;
		};

		// How far a copy is on its way into the furniture its owner's game told of (StepSeat).
		struct SeatWork
		{
			std::optional<Protocol::Seat>        told;    // the seat the rest is for
			Seats::Search                        search;  // ours of it
			std::optional<ArmorFrames::PlayTime> readySince;
			bool                                 held = false;  // held for it (Puppets::Hold): no one else's hold
			int                                  tries = 0;     // ways in asked for, for the log (NpcSeatRules::Copies counts its own)
			int                                  triesLogged = 0;
			ArmorFrames::PlayTime                triedAt{};
			bool                                 logged = false;  // whether it got in, or did not, was logged for this seat
		};

		// An NPC run by another player that we copy.
		struct Mirror
		{
			std::deque<Snapshot> snapshots;
			MirrorClock::Stamps  stamps;                // when each state is drawn: the owner's clock, or the arrivals evened out
			RE::Actor*           registered = nullptr;  // as registered with Puppets
			std::uint32_t        registeredId = 0;      // its form ID then (a copy of a friend's spawn has its own, not the spawn's)
			std::optional<Clock::time_point> registeredAt;  // when: its blows hurt nobody from then (PlayerHits::ActsHere)
			float                delayMs = std::chrono::duration<float, std::milli>(SLOW_DELAY).count();
			// Let go to its own AI (UpdateMirrors: the owner's copy silent, far or elsewhere) since then: when it is mirrored
			// again, how far it walked off meanwhile is the jump its owner's next state puts it through (snapBacks).
			std::optional<Clock::time_point> fellBackAt;
			// Held still at its owner's last state since then (UpdateMirrors: the owner's game silent, stopped by a menu or
			// loading; NpcPlace::WhileSilent), until their states come back or the hold runs out.
			std::optional<Clock::time_point> heldAt;
			// While held: when its owner's status last named a menu that stops their game, or their game was last loading
			// (their notice, LoadingNotice.h). Once neither holds, the hold lasts NpcPlace::RESUME_GRACE past this (the status,
			// or the state that ends the load, can land before the NPC states that follow it).
			std::optional<Clock::time_point> stoppedSeenAt;
			// What stopped the owner's game as the hold began, for its logs: "stopped by a menu", "loading (a load door)".
			std::string heldFor;
			// Its spell on its own AI is counted and logged (NoteFallback): once a spell, whether or not it was ever
			// mirrored. One never mirrored (the owner's copy far or elsewhere from its first state on) was let go silently,
			// so a copy left standing where it was showed in no log line and no counter.
			bool lostNoted = false;
			SeatWork seat;  // the furniture it sits in there (StepSeat)
		};

		// An NPC we run.
		struct Owned
		{
			RE::NiPoint3       lastPosition;
			Clock::time_point  lastTime{};
			Puppets::GaitGraph graph;  // which locomotion graph it has (Puppets::GaitGraphOf), asked again while it had none
			Clock::time_point  ranSince{};  // when the server gave it to us (FriendlyHandOff::SETTLED)
			AmbushShare::Seat  seat;        // the ambush furniture it lay in at the last look (WatchSeats)
			// Our companion waiting where our player left it, its 3D unloaded here: kept, and said standing at its last state
			// (CompanionRules::KeepsUnloaded, Standing).
			std::optional<Protocol::ActorState> lastState;  // the last state sent while it was loaded
			bool                                leftWaiting = false;
			Clock::time_point                   standingSentAt{};
		};

		std::uint32_t localId = 0;
		std::uint32_t waitingKept = 0;  // our companions kept, waiting, after their 3D unloaded here (KeepWaiting)

		std::unordered_map<std::uint32_t, std::uint32_t>     owners;     // NPC -> player (absent = nobody)
		NpcClaims::Book                                      claimBook;  // claims awaiting an answer, companion claims refused, and what our hits asked for
		NpcHold::Book                                        hold;       // NPCs our player fights, and ours that are dying
		std::uint32_t                                        talkingTo = 0;  // the NPC in our conversation, by its session id
		std::uint32_t                                        talkingRef = 0; // the same NPC as our game's reference (another id for one made at run time)
		// One conversation per NPC (TalkOwner): talkingTo is the NPC of the conversation that is ours, and talkFirm that it is
		// the engine's own speaker (a guess from an activation or the nearest NPC is never told to friends: it could keep one
		// of them from an NPC we don't talk to). What friends' statuses say they talk to is peerTalks. A conversation the engine
		// opened with an NPC a friend talks to is ended here (refused) with a notice, and it goes on being tried until our dialogue
		// menu is gone; the NPC stays a mirror here, so our player hears the friend's lines (Conversations::Apply).
		bool                                                 talkFirm = false;
		TalkOwner::Book                                      peerTalks;
		// NPCs left unclaimed while a friend's stage of their quest waits here, and those a quest placed that are put back.
		QuestNpcHold::Book                                   questHold;
		QuestPutBack::Book                                   questPutBack;
		Clock::time_point                                    nextPutBack{};
		std::unordered_set<std::uint32_t>                    keptApart;  // copies not brought in for a stage the games disagree about, logged once each
		std::uint32_t                                        refusedTalk = 0;  // the NPC of a conversation we are ending (0: none)
		std::uint32_t                                        refusedOwner = 0;
		Clock::time_point                                    refusedAt{};
		Clock::time_point                                    nextTalkEnd{};
		std::uint32_t                                        talksRefused = 0;
		std::uint32_t                                        talksForced = 0;  // refused ones that needed the forced ending, not the menu's own cancel
		std::vector<std::uint32_t>                           holding;        // loaded NPCs holding our player (Dialogue::Holds), as of the last scan
		std::unordered_set<std::uint32_t>                    yieldedHolds;   // ...left unclaimed while a friend talks to them (TalkOwner::KeepsHold), logged once each
		Clock::time_point                                    nextTalkClaim{};
		// Workshop mode (SettlerCommand): the workbench our player is at, and its shared settlers as of the last scan.
		std::uint32_t                                        commandBench = 0;
		std::vector<SettlerCommand::Judged>                  commanding;
		std::uint32_t                                        settlerTakeovers = 0;
		// NPCs our player put something lasting on (a pacify perk, Robotics Expert's hack, a spell or a weapon's effect):
		// taken over and kept while it lasts (EffectHold.h). effectHolds: holds begun; effectsBooked: effects booked as ours.
		EffectHold::Book  effectHold;
		Clock::time_point nextEffectJudge{};
		std::uint32_t     effectHolds = 0;
		std::uint32_t     effectsBooked = 0;
		std::uint32_t                                        conversations = 0;
		std::uint32_t                                        localFallbacks = 0;  // mirrors handed to local AI (owner far, quiet or elsewhere)
		// Why (NpcPlace::Lost, by number), how many while the owner's status named a menu that stops their game (their
		// world stood still: the copy's own walk is for nothing), and the jumps the copies went through when mirrored again:
		// how many were a body's length (SNAP_BACK) or more, and the longest.
		std::uint32_t                                        fallbackWhy[4] = {};
		std::uint32_t                                        fallbacksPaused = 0;
		std::uint32_t                                        snapBacks = 0;
		float                                                snapBackMax = 0.0f;
		constexpr float                                      SNAP_BACK = 64.0f;
		// Copies held still while their owner's game was stopped by a menu instead of let go (NpcPlace::WhileSilent):
		// how many holds, how many ran out (their statuses stopped coming, or a fight began, so let go after all), and the longest.
		std::uint32_t                                        holds = 0;
		std::uint32_t                                        holdsRanOut = 0;
		std::uint32_t                                        holdsForLoad = 0;  // holds for an owner whose game is loading (their notice)
		float                                                holdMax = 0.0f;
		// Who runs each NPC and how often that changes (NpcHands.h): each change restarts its AI somewhere.
		NpcHands::Book                                       hands;
		// NPCs we run found with their movement blocked (a script's doing, or a puppet's flag left on one: Puppets.cpp's
		// SUPPRESSED_BEHAVIOR), each logged once, and how many of ours fight a friend's stand-in as of the last scan.
		std::unordered_set<std::uint32_t>                    ownedBlocked;
		std::uint32_t                                        fightingStandIns = 0;
		std::uint32_t                                        broughtOver = 0;     // mirrors teleported after their owner's copy outdoors
		std::uint32_t                                        broughtIn = 0;       // copies moved to where their owner's stands: from an unloaded cell, or from another space ours was left in
		std::uint32_t                                        switchedOn = 0;      // copies that were off here while their owner's ran (Enable)
		std::uint32_t                                        switchedOnParents = 0;  // of those tries, the ones that switched on an enable parent
		// Left alone, each counted once: characters of our own story off here (not switched on: MaySwitchOn), and
		// copies not moved to their owner's because the owner's stand-in is not beside it (OwnerNear), by
		// BringIn and by the bring-over of a far mirror.
		std::uint32_t                                        keptOffStory = 0, notBroughtOwnerFar = 0, notBroughtOverOwnerFar = 0, notBroughtBusy = 0;
		std::unordered_set<std::uint32_t>                    keptOff, notBrought, notBroughtOver, keptBusy;
		// Friends' NPCs our game has no reference of (Spawns::Absent) that our player hit, each logged once: no takeover asked.
		std::unordered_set<std::uint32_t>                    absentFought;
		// Plugin NPCs whose runner's game sent a state while our copy lay dead, and when (HeardDead): alive there, since a
		// runner sends none for one dead or dying in its game.
		std::unordered_map<std::uint32_t, Clock::time_point> heardDead;
		constexpr std::size_t                                MAX_HEARD_DEAD = 256;
		RetryBudget::Budget                                  switchOns{ 5s, RetryBudget::ROUND_GAP };  // SwitchOn, per NPC: three tries, three more a minute after
		RetryBudget::Budget                                  bringIns{ 10s };  // BringIn, the same
		CommandMeter::Meter                                  meter;  // console commands a frame, and copies taken over a frame
		// Ours handed to a friend's game, by any of the three hand-offs, and the strikes of the ones that came back unclaimed
		// (HandOffClaim: by NPC and the player it was let go for).
		HandOffClaim::Book                                   handOffBook;
		// NPCs we ran and let go (a hand-off, an unload), and when: a friend's damage the server sent us for one, crossing
		// our release on the wire, is refused as not ours rather than held for the server's word (LetGoLately).
		std::unordered_map<std::uint32_t, Clock::time_point> letGoAt;
		constexpr auto                                       LET_GO_KEPT = 30s;
		std::uint32_t                                        handOffs = 0;
		std::uint32_t                                        handOffsCameBack = 0;  // of those, the ones no game claimed
		FriendlyHandOff::Book                                friendly;  // ours that a friend stands next to (FriendlyHandOff)
		std::uint32_t                                        friendlyHandOffs = 0;
		// Ours or nobody's, down here (essential-down: SessionDeaths::RunnerKeeps), kept till they are up: each down once.
		std::unordered_set<std::uint32_t>                    downNow;
		std::uint32_t                                        downKept = 0;
		// Handed to a friend standing next to them, and back with us unclaimed (the friend's game could not claim it:
		// switched off in their story, refused, or stopped by a menu we don't count; or its claim was late): twice in a
		// row and it is not offered to that friend again for HandOffClaim::BACKOFF, or it would go and come back every
		// HandOffClaim::RETRY while they stand there.
		std::uint32_t                                        friendlyCameBack = 0;
		std::uint32_t                                        handOffsExcused = 0;  // back unclaimed from a player in a menu: no strike
		// Our game stopped by a menu (GameStop), and for how long as of this frame: past PauseHandOff::AFTER, Scan offers
		// to run nothing new and hands ours to friends near them.
		GameStop::Clock                                      stop;
		Clock::duration                                      stoppedFor{};
		std::uint32_t                                        pauseHandOffs = 0;
		std::uint32_t                                        stateTick = 0;
		std::uint32_t                                        fastNpcs = 0;  // owned NPCs sent at 20 Hz on the last tick
		// Gear: each game rolls NPC gear on its own, so owners report what their NPCs wear and the
		// others dress their copies the same.
		constexpr auto                                                GEAR_INTERVAL = 1s;
		Clock::time_point                                             nextGear{};
		constexpr auto                                                SEAT_INTERVAL = 250ms;  // how often the seats of the NPCs we run are looked at (WatchSeats)
		Clock::time_point                                             nextSeats{};
		std::unordered_map<std::uint32_t, Protocol::NpcEquipment>      sentGear;   // owned NPCs: what was last reported
		MirrorGear::Known                                             mirrorGear;  // what we keep of the gear of the NPCs friends' games run, each by its name below
		auto&                                                         knownGear = mirrorGear.gear;  // mirrored NPCs: what their owner reported
		std::uint32_t                                                 gearSent = 0;
		std::uint32_t                                                 gearApplied = 0;
		// Mirrored NPCs whose owner's gear could not go on yet (Equipment::ReadyForItems: no 3D yet, or a new one): dressed in a later
		// frame, from knownGear (WearOrLater, RetryWears).
		std::unordered_set<std::uint32_t>                             wearLater;
		// The owner's last report of a mirrored NPC that says its rolled gear (NpcEquipment::rolledRead): our copy is dressed to
		// it (Equipment::WearRolled, RolledGear.h), given and taken what its own roll differs in. A gun of it only taken away is
		// dressed again at dressAgainAt (StandInGear::REGIVE_GAP). rolledBook gives up on a copy the engine keeps undoing.
		auto&                                                         knownRolled = mirrorGear.rolled;
		std::unordered_map<std::uint32_t, Clock::time_point>          dressAgainAt;
		auto&                                                         rolledBook = mirrorGear.dressings;
		// What the dressings gave each copy, and found it holding of its owner's (RolledGear::Given, Matched): its own from then
		// on, never given again (RolledGear::Rollable).
		auto&                                                         givenBook = mirrorGear.given;
		std::uint32_t                                                 rolledDressings = 0;  // dressings that changed something
		std::uint32_t                                                 rolledTaken = 0;
		std::uint32_t                                                 rolledGiven = 0;
		std::uint32_t                                                 rolledOwn = 0;  // copies left to their own gear: a companion's, a settler's
		std::unordered_set<std::uint32_t>                             rolledOwnSaid;
		// What our copies of friends' companions are lent (CompanionGear.h), by wire ID: given back as we stop mirroring each
		// (StopMirroring), so before every save and load, at the session's end and when it stops being a friend's companion (CheckLoans).
		auto&                                                         loans = mirrorGear.loans;
		std::uint32_t                                                 loanLends = 0;       // items lent
		std::uint32_t                                                 loanGivenBack = 0;   // items given back
		std::uint32_t                                                 loanPutAway = 0;     // items of the copies' own put away
		std::uint32_t                                                 loansLost = 0;       // loans whose copy was gone when it ended (warned)
		auto&                                                         loanRedresses = mirrorGear.redresses;  // lent copies dressed again since their last report or mirroring (CheckLoans)
		std::uint32_t                                                 loansRedressed = 0;
		// Our reference a dressing gives to (RolledGear::Given): a copy we placed is known by its handle too.
		UsedIds::Reference GivenTo(RE::Actor* a_actor)
		{
			return UsedIds::Of(a_actor->GetFormID(), a_actor->GetHandle().get_handle());
		}
		// A loan once given back: kept only to remember what was taken from the copy (CompanionGear::Loan::taken), for the session.
		void KeepTakenOnly(std::unordered_map<std::uint32_t, CompanionGear::Loan>::iterator a_loan)
		{
			if (!CompanionGear::KeepsTaken(a_loan->second)) {
				loans.erase(a_loan);
			}
		}
		// The copies dressed to their owner's roll, looked at again every ROLLED_CHECK while loaded (CheckRolled): the engine
		// undoes a dressing on its own (it rolls the outfit again when a copy holds none of its outfit's items, and puts the
		// outfit's items back on: RolledGear.h), and one that no longer matches is dressed again. undone: found so in a row;
		// past RolledGear::MAX_DRESSINGS it is left until its owner's report changes.
		struct RolledWatch
		{
			Clock::time_point dressedAt{};
			Clock::time_point checkAt{};
			int               undone = 0;
		};
		std::unordered_map<std::uint32_t, RolledWatch>                rolledWatch;
		constexpr auto                                                ROLLED_CHECK = 2s;
		std::uint32_t                                                 rolledUndone = 0;  // looks that found a dressed copy changed
		std::uint32_t                                                 rolledUndoneSaid = 0;
		constexpr std::uint32_t                                       ROLLED_UNDONE_SAID_MAX = 32;
		std::uint32_t                                                 leftoversSaid = 0;  // copies given up on whose leftovers were taken, logged
		// The mods on a mirrored NPC's own reference (a robot's parts: ActorMods), as its owner reported them: given to our
		// copy in one go (ApplyActorMods).
		auto& modWork = mirrorGear.mods;
		// Owned NPCs: the build (their own mods) we said first in this run of each (ActorMods::Say): a later one that differs
		// is our player's change, which replaces the session's.
		std::unordered_map<std::uint32_t, std::optional<std::vector<Protocol::ItemMod>>> runBuilds;
		ActorMods::BenchHold benchHold;        // builds held back while our player looks through parts at the robot workbench
		Clock::time_point    worldLoadedAt{};  // the last load: a menu of the world before it holds nothing
		auto&                             modNoScript = mirrorGear.noScript;  // NPCs seen with no Actor script object, whose mods are left as they are (ActorMods::Work::noScript)
		std::unordered_set<std::uint32_t> modNoScriptRaces;   // their races, the first MOD_NO_SCRIPT_SAID of a session said
		std::unordered_set<std::uint32_t> modScriptLateSaid;  // NPCs whose script object a later look found, said once a session each
		constexpr std::size_t             MOD_NO_SCRIPT_SAID = 4;
		std::uint32_t                     modsGiven = 0, modChanges = 0, modsRefused = 0, modsGaveUp = 0;  // copies made the build, attaches and removals made, looks refused, given up on
		// The name a player gave an NPC (common/NpcNames.h): the session's, and what each one we run was called at the last
		// look (NpcNameRules::Look), which goes with the run, as runBuilds does.
		auto&                                                    knownNames = mirrorGear.names;
		std::unordered_map<std::uint32_t, NpcNameRules::Look>    nameLooks;
		std::uint32_t                                            namesSaid = 0;  // names our game reported
		std::uint32_t                                            namesPut = 0;   // names put on our references
		// The power armor frame a mirrored NPC is in in its owner's game (NpcEquipment::frame): our copy isn't put in one
		// (a frame of its own would be a frame of this world, in its saves), so it is said once a session for each.
		std::unordered_set<std::uint32_t>                frameSaid;
		std::uint32_t                                    framesNotShown = 0;  // in a frame our game lacks there: shown out of one (MirrorFrames)
		auto&                                            knownFrame = mirrorGear.frame;  // NPC -> the frame base its owner's copy is in (0 out)
		// Rolls: each game rolls a leveled NPC (and its legendary chance) on its own, so owners report what theirs was
		// rolled as and the others make theirs that roll (NpcRoll.h); a spawn's copy takes its factions too.
		NpcRoll::Sent                                                 sentRolls;  // owned NPCs: what was last reported
		NpcRoll::Book                                                 rolls;      // mirrored NPCs: their owners' reports
		NpcRoll::Book                                                 vendors;    // a plugin NPC's vendor factions, as the others' scripts have them (the server's union)
		NpcRoll::VendorSent                                           sentVendors;  // ...and ours, as last told
		Clock::time_point                                             nextVendors{};
		static constexpr auto                                         VENDOR_INTERVAL = std::chrono::seconds(2);
		std::uint32_t                                                 vendorsSent = 0;  // vendor lists we told
		std::uint32_t                                                 vendorsSet = 0;   // ...and tries to put ours in the others'
		std::unordered_set<std::uint32_t>                             vendorRefusedFrom;  // players whose vendor list named a faction no store has (said once each)
		std::uint32_t                                                 rollsSent = 0, rollsWritten = 0, rollsKept = 0, factionsSet = 0;
		std::unordered_set<std::uint32_t>                             rollsDiffered;  // NPCs whose runner's report differed from ours (counted once)
		std::uint32_t                                        lastActivated = 0;
		Clock::time_point                                    lastActivatedAt{};
		constexpr auto                                       ACTIVATION_TO_TALK = 5s;
		constexpr float                                      TALK_RANGE = 400.0f;  // game units

		RE::Actor* LoadedActor(std::uint32_t a_id);
		void       SayHeldBuild(std::uint32_t a_id);
		// Power armor frames (defined with the rest of their kind, after OursOf).
		RE::TESObjectREFR*                   FrameRef(std::uint32_t a_id);
		void                                 ScanFrames(Clock::time_point a_now, std::unordered_set<std::uint32_t>& a_loaded, std::vector<Protocol::ActorClaim>& a_claims);
		std::optional<Protocol::ActorState> FrameState(std::uint32_t a_id, Clock::time_point a_now);

		// Who the player is talking to: the speaker of the conversation the engine has open (an NPC that started it, a
		// forced greeting or a scene's, is the speaker too), else the NPC they activated, else the nearest NPC.
		// (MenuTopicManager::speaker was thought unreliable: the library's ID for it is MenuControls', Dialogue::TopicManager
		// reads the right one and checks it.)
		// a_firm: it is the engine's own speaker, not a guess.
		std::uint32_t FindPartner(Clock::time_point a_now, bool& a_firm)
		{
			a_firm = false;
			if (const auto topics = Dialogue::TopicManager(); topics && topics->menuOpen) {
				const auto speaker = topics->speaker.get();
				const auto id = TalkOwner::Named(
					speaker && speaker->As<RE::Actor>() ? speaker->GetFormID() : 0u, [](std::uint32_t a_local) { return SessionId(a_local); },
					[](std::uint32_t a_id) { return owners.contains(a_id); });
				if (id && LoadedActor(id)) {
					a_firm = true;
					return id;
				}
			}
			if (lastActivated && a_now - lastActivatedAt < ACTIVATION_TO_TALK && LoadedActor(lastActivated)) {
				return lastActivated;
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			std::uint32_t nearest = 0;
			float         best = TALK_RANGE;
			for (const auto& [id, entry] : owners) {
				const auto actor = LoadedActor(id);
				if (actor && !actor->IsDead(false)) {
					const float distance = actor->data.location.GetDistance(player->data.location);
					if (distance < best) {
						best = distance;
						nearest = id;
					}
				}
			}
			return nearest;
		}

		// The conversation the engine opened with a_npc, which player a_owner talks to already, is ended: our player is told
		// who has it, and the engine is asked to close the dialogue (EndRefused, again until it is). The NPC is no part of
		// our conversation (talkingTo stays 0), so it keeps being mirrored here and our player hears what its owner's
		// conversation says.
		void EndRefused(Clock::time_point a_now);
		void Refuse(std::uint32_t a_npc, std::uint32_t a_owner, Clock::time_point a_now)
		{
			refusedTalk = a_npc;
			refusedOwner = a_owner;
			refusedAt = a_now;
			nextTalkEnd = {};
			++talksRefused;
			const auto actor = LoadedActor(a_npc);
			const auto npcName = actor ? actor->GetDisplayFullName() : nullptr;
			auto       friendName = RemotePlayers::NameOf(a_owner);
			if (friendName.empty()) {
				friendName = Text::Get("party.a_friend");
			}
			REX::INFO("NpcSync: not talking to {:08X}: player {} is in a conversation with it (the first to start owns it); ours is ended, with a notice, and it stays mirrored here ({} refused so far)", a_npc, a_owner, talksRefused);
			Hud::Notify(Text::Format("talk.busy", { { "npc", npcName && *npcName ? npcName : Text::Get("party.ping_something") }, { "player", friendName } }));
			EndRefused(a_now);
		}

		// Our dialogue menu is still up: the engine is asked to close it, every half second; with no cancel taken for REFUSE_CANCELS
		// tries, the conversation is ended as a stranded one is (a greeting that can't be skipped).
		void EndRefused(Clock::time_point a_now)
		{
			constexpr auto TALK_END_INTERVAL = 500ms;
			constexpr int  REFUSE_CANCELS = 4;
			if (a_now < nextTalkEnd) {
				return;
			}
			nextTalkEnd = a_now + TALK_END_INTERVAL;
			const bool forced = a_now - refusedAt >= TALK_END_INTERVAL * REFUSE_CANCELS;
			const auto why = Dialogue::End(forced);
			if (forced && why.empty()) {
				++talksForced;
				REX::WARN("NpcSync: the conversation with {:08X} took no cancel for {:.1f} s: ended by the engine's reset", refusedTalk, std::chrono::duration<float>(a_now - refusedAt).count());
			} else if (!why.empty() && a_now - refusedAt >= 2 * TALK_END_INTERVAL) {
				REX::INFO("NpcSync: the conversation with {:08X} is not ended yet: {}", refusedTalk, why);
			}
		}
		std::unordered_map<std::uint32_t, Mirror>            mirrors;
		PlayerHits::SavedPuppets                             savedPuppets;  // mirrors let go of for a save only (ReleaseMirrors, ActsHere)
		std::unordered_map<std::uint32_t, Owned>             owned;

		std::vector<Outgoing> outgoing;

		// ---- NPCs in furniture (NpcSeatRules.h): what ours sit in is told, and our copies of friends' are put in the same ----

		NpcSeatRules::Teller seatTeller;  // of the NPCs we run
		NpcSeatRules::Copies seatCopies;  // of those other games run, by session id; kept while one is unloaded here (nothing is told again)
		ArmorFrames::Played  seatPlayed;  // the time the game ran: a menu or a load is not an entry that failed
		// Copies whose owner changed, and when: the new one's word of a seat is waited for (NpcSeatCopy::WaitsForWord).
		std::unordered_map<std::uint32_t, Clock::time_point> seatOwnerSince;
		std::uint32_t seatsTold = 0;     // seats of ours told, getting up included
		std::uint32_t seatsHeard = 0;    // ... and heard of friends'
		std::uint32_t seatsEntered = 0;  // copies the engine put in their owner's furniture
		std::uint32_t seatsMissed = 0;   // ... and left beside it: the ways in did not take, or no such furniture here
		std::uint32_t seatsLeft = 0;     // stood up out of it

		void ForgetSeats(std::uint32_t a_id)
		{
			seatTeller.Forget(a_id);
			seatCopies.Forget(a_id);
			seatOwnerSince.erase(a_id);
		}

		void ClearSeats()
		{
			seatTeller.Clear();
			seatCopies.Clear();
			seatOwnerSince.clear();
		}
		Clock::time_point     nextScan{};
		Clock::time_point     nextStates{};

		// Power armor frames standing in the world, shared as NPCs are (FrameShare.h): furniture references, found by a
		// walk of the loaded cells now and then rather than among the actors, claimed and released through the same
		// book, their states sent among the NPCs' (once a second, and at once when one moved), and never mirrored:
		// ours is moved to where its owner's game has it, and left there.
		constexpr auto                               FRAME_WALK_INTERVAL = 2s;
		Clock::time_point                            nextFrameWalk{};
		bool                                         hosting = false;  // our server is the session's (Frame)
		std::unordered_set<std::uint32_t>            standingFrames;   // frames found standing, loaded, by the last walk
		std::unordered_set<std::uint32_t>            usedFrames;       // frames our player got into or out of, or had left last: ours to run
		// Frames our game made (0xFF......), shared as spawns (FrameShare::SharesMade, Spawns::ShareFrame), by their ids here.
		constexpr std::size_t                        MAX_MADE_SEEN = 256;  // standing ones looked at (friends' copies among them), and our player's own kept, at most
		std::size_t                                  madeWaiting = 0;     // ours to share, but with every place taken, at the last scan
		bool                                         madeWaitingSaid = false;
		std::unordered_set<std::uint32_t>            standingMade;        // found standing, loaded, by the last walk
		std::unordered_set<std::uint32_t>            usedMade;            // our player got into or out of, had left last, or put a piece on
		// Containers our game made that our player put something into, as the event said it (OnPlayerPutInMade), for the next scan.
		std::mutex                                   putInMadeLock;
		std::vector<std::uint32_t>                   putInMade;
		std::uint32_t                                wornFrame = 0;    // the frame our player was in at the last scan (0: none)
		struct SentFrame
		{
			RemoteEdits::Spot at;
			float             heading = 0.0f;
			Clock::time_point sentAt{};
		};
		std::unordered_map<std::uint32_t, SentFrame> sentFrames;  // owned frames: where each was last reported
		std::uint32_t                                framesNudged = 0;   // moved in place to where their owner's game has them
		std::uint32_t                                framesBrought = 0;  // moved there through the console (from an unloaded cell, or far)
		std::uint32_t                                frameStates = 0;    // states sent for frames we run
		std::uint32_t                                ghostsCleared = 0;  // copies an older version's workshop sync left in the save, found standing and buried (FrameShare::Ghost)


		// Our game's NPC under an id NpcSync and the wire use: a plugin's reference is the same in every game, unless our
		// game has no reference of it (a temporary one a friend's quest took out of a cell we have not loaded): then it is
		// our copy of theirs (Spawns::Absent); under a spawn id (Spawns) is our own NPC shared so, or our copy of a
		// friend's. 0: none.
		std::uint32_t LocalId(std::uint32_t a_id)
		{
			if (Protocol::IsSpawnRef(a_id)) {
				return Spawns::LocalOf(a_id);
			}
			if (!Protocol::IsShareableRef(a_id)) {
				return 0;  // the player or a stand-in: never something to mirror
			}
			const auto copy = Spawns::LocalOf(a_id);
			return copy != 0 ? copy : a_id;
		}

		RE::Actor* LoadedActor(std::uint32_t a_id)
		{
			const auto local = LocalId(a_id);
			if (local == 0) {
				return nullptr;
			}
			const auto actor = SaveGuard::LookUp<RE::Actor>(local);
			return actor && !actor->IsDeleted() && !actor->IsDisabled() && actor->Get3D() && !actor->IsPlayerRef() && !Puppets::IsPuppet(actor) ? actor : nullptr;
		}

		// The game's wait for a companion (FollowersScript.FollowerWait, read off the game's scripts): its FollowerState
		// actor value set to the global iFollower_Com_Wait. FollowerState is one of the engine's own actor values, made in
		// code (+6F9400 ID 2209707 registers it at index 0x88; the ActorValueInfo it makes, +6FD1E0 ID 2209711, takes the
		// form id 700 past its index), so its id is the same in every game; the global is Fallout4.esm's, read as it is.
		constexpr std::uint32_t FOLLOWER_STATE_AV = 0x00000344;
		constexpr std::uint32_t FOLLOWER_WAIT_GLOBAL = 0x0002A107;  // iFollower_Com_Wait

		// Our companion, told to wait, whose 3D unloaded here as our player walked off (CompanionRules::KeepsUnloaded): kept
		// ours to run rather than released, said standing where its last state had it (SendOwnedStates), so a friend's game
		// near it neither claims it as nobody's nor lets its copy run its own AI, and it stays put there too. The NPC itself
		// is read (not its 3D): an unloaded persistent reference keeps its actor values and factions, and the Actor's
		// GetActorValue (+CC93D0 ID 2230980) reads the stored value whether or not it has a process (it uses the process's
		// cache only when there is one).
		bool KeepWaiting(std::uint32_t a_id, Owned& a_track)
		{
			static const auto followerState = RE::TESForm::GetFormByID<RE::ActorValueInfo>(FOLLOWER_STATE_AV);
			static const auto waitGlobal = RE::TESForm::GetFormByID<RE::TESGlobal>(FOLLOWER_WAIT_GLOBAL);
			const auto        local = LocalId(a_id);
			const auto        actor = local != 0 && !Protocol::IsSpawnRef(a_id) ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
			const bool        usable = actor && !actor->IsDeleted() && !actor->IsDisabled() && !actor->IsDead(false) && !actor->IsPlayerRef() && !Puppets::IsPuppet(actor);
			const float       state = usable && followerState ? static_cast<RE::ActorValueOwner*>(actor)->GetActorValue(*followerState) : -1.0f;
			const bool        keep = usable && waitGlobal && CompanionRules::KeepsUnloaded(IsOurCompanion(actor), state, waitGlobal->value, true, a_track.lastState.has_value());
			if (keep && !a_track.leftWaiting) {
				++waitingKept;
				REX::INFO("NpcSync: our companion {:08X} waits where our player left it, its 3D unloaded here: still ours to run, said standing there ({} such so far)", a_id, waitingKept);
			} else if (!keep && a_track.leftWaiting) {
				REX::INFO("NpcSync: our companion {:08X}, kept waiting while unloaded, no longer waits here (told to follow, dismissed, or gone): let go", a_id);
			}
			a_track.leftWaiting = keep;
			return keep;
		}

		// NPCs we can share: loaded, alive, from a plugin file, and not a player or a stand-in.
		// The workbench a settler is linked to as one of its workshop's (the keyword WorkshopNPCScript links them with); 0 if none.
		// The ID as the entry names it (LinkedTargets::IdUnder): it may hold the bench's form ID rather than its address.
		std::uint32_t BenchIdOf(const RE::TESObjectREFR& a_ref)
		{
			constexpr std::uint32_t WORKSHOP_ITEM_KEYWORD = 0x00054BA6;
			return LinkedTargets::IdUnder(a_ref, WORKSHOP_ITEM_KEYWORD);
		}

		// Alive, or down and getting up again (SessionDeaths::RunnerKeeps): the game keeps a knocked-down protected or
		// essential NPC, and so does the game that runs it.
		bool RunnerKeeps(RE::Actor* a_actor)
		{
			return SessionDeaths::RunnerKeeps(a_actor->IsDead(false), static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState), WorldSync::IsEssential(a_actor));
		}

		bool IsCandidate(RE::Actor* a_actor)
		{
			return a_actor && !a_actor->IsPlayerRef() && Protocol::IsShareableRef(a_actor->GetFormID()) && !Puppets::IsPuppet(a_actor) &&
			       !a_actor->IsDisabled() && a_actor->Get3D() && RunnerKeeps(a_actor);
		}

		// Where a reference is, as sent in states: (interior cell, 0) or (0, worldspace).
		std::pair<std::uint32_t, std::uint32_t> SpaceOf(const RE::TESObjectREFR* a_actor)
		{
			const auto cell = a_actor->GetParentCell();
			if (!cell) {
				return { 0, 0 };
			}
			if (cell->IsInterior()) {
				return { cell->GetFormID(), 0 };
			}
			return { 0, cell->worldSpace ? cell->worldSpace->GetFormID() : 0 };
		}

		std::uint32_t copiesDowned = 0;  // copies laid down with their runner's NPC (CopyDown), and stood up again
		std::uint32_t copiesUp = 0;

		// Our copy a_actor (our form id a_local) stands up from lying down for its runner's (CopyDown::Act::kStandUp): alive,
		// its health back, which CopyWatch takes as where it stands (its runner's next report sets the health it got up with).
		void StandUp(std::uint32_t a_local, RE::Actor* a_actor, std::string_view a_why)
		{
			if (!Puppets::SetNpcDown(a_actor, false)) {
				return;
			}
			if (const auto values = RE::ActorValue::GetSingleton(); values && values->health) {
				CopyWatch::HealthSet(a_local, static_cast<RE::ActorValueOwner&>(*a_actor).GetActorValue(*values->health));
			}
			if (++copiesUp <= 20) {
				REX::INFO("NpcSync: our copy {:08X} gets up: {}", a_local, a_why);
			}
		}

		// Our copy a_actor lies down with its runner's NPC, or gets up with it (CopyDown::Decide), by its runner's latest state.
		void MirrorDown(std::uint32_t a_id, RE::Actor* a_actor, std::uint32_t a_owner, const Snapshot* a_latest)
		{
			const bool runnerDown = a_latest && a_latest->state.life == Protocol::ActorLife::kDown;
			switch (CopyDown::Decide(runnerDown, a_actor->IsDead(false), Puppets::IsNpcDown(a_actor))) {
			case CopyDown::Act::kPutDown:
				if (Puppets::SetNpcDown(a_actor, true) && ++copiesDowned <= 20) {
					REX::INFO("NpcSync: {:08X} is down in player {}'s game: our copy {:08X} lies down with it (life state {} now)", a_id, a_owner, a_actor->GetFormID(),
						static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState));
				}
				break;
			case CopyDown::Act::kStandUp:
				StandUp(a_actor->GetFormID(), a_actor, std::format("{:08X} is up again in player {}'s game", a_id, a_owner));
				break;
			case CopyDown::Act::kNone:
				break;
			}
		}

		std::uint32_t copiesKeptDown = 0;  // copies lying down for their runner's that stayed down as their runner changed

		// a_runnerChanged: we stop because our game runs it now, or nobody's does (CopyDown::AtLetGo).
		void StopMirroring(std::uint32_t a_id, Mirror& a_mirror, std::string_view a_why = "mirroring stops", bool a_runnerChanged = false)
		{
			savedPuppets.Forget(a_id);    // let go of for a reason of its own: it acts (ReleaseMirrors notes a save's after this)
			WeaponFire::EndShield(a_id);  // a ghost made against a friend's explosion, if it is one now
			a_mirror.heldAt.reset();      // a hold ends with the mirror (UpdateMirrors counts the ones it ends itself)
			a_mirror.stoppedSeenAt.reset();
			// Its hold ends with the puppet. Seated, it stays so: the engine's own packages find it sitting (+C63050, ID 2229728) and get
			// it up their way before it walks (InitiateGetUpPackage, +C81A00, ID 2230001), or keep it there if the seat is the one
			// they want. A save made meanwhile holds it as any NPC sitting (AIProcess's save +D02F40, ID 2231909); the seat's taken
			// place is not saved with the seat, but taken again for the NPC at the load (+D08710, ID 2231911).
			a_mirror.seat = {};
			if (!a_mirror.registered) {
				return;
			}
			WeaponFire::ReleaseSoundsOf(a_mirror.registeredId);  // a replayed burst may still follow the actor's 3D
			WeaponFire::DropHandThrowable(a_mirror.registeredId);
			// Out of the frame copy it was shown in, while it is still a mirror (MirrorFrames): the exit only ever takes a mirror
			// out, so this comes before Puppets lets it go. Before a load, at the session's end, and whenever its owner's game
			// stops running it here, it is never left in a frame of ours. Before a save, a mirror kept in the world through it
			// (ReleaseMirrors, RemotePlayers::KeepNpcCopyThroughSave) does not come here; none in a frame is ever kept, and
			// MirrorFrames::LeaveAll took every mirror out of its copy just before. (One silent in its copy is held a while
			// before it comes here: UpdateMirrors, MirrorFrames::HoldWhileSilent.)
			MirrorFrames::Leave(a_mirror.registeredId, a_why);
			const auto loan = loans.find(a_id);
			loanRedresses.erase(a_id);  // mirrored again, it may be dressed again afresh
			if (SaveGuard::LookUp<RE::Actor>(a_mirror.registeredId) == a_mirror.registered) {
				// What a friend's companion was lent goes back while it is still a mirror, and what it put away of its own goes on
				// again (CompanionGear.h): no save holds the friend's gear on it.
				if (loan != loans.end() && CompanionGear::GivesBackAtStop(Spawns::IsSettlerCopy(a_id), a_runnerChanged)) {
					loanGivenBack += Equipment::GiveBackCompanionGear(a_mirror.registered, loan->second);
					KeepTakenOnly(loan);
				}
				// Lying down for its runner's (CopyDown): up first, as its own AI won't be kept down by us (before a save too: no
				// save holds our hold of it). The next state that says down lays it down again. Not when its runner changed (ours
				// to run now, or nobody's): it stays down as it is, and ReleaseNpc ends our hold of it (its own essential override
				// back, its own recovery), so it gets up when the engine stands it up here, as it would have there; till then our
				// states say down and the others' copies lie down with it.
				switch (CopyDown::AtLetGo(Puppets::IsNpcDown(a_mirror.registered), a_runnerChanged)) {
				case CopyDown::LetGo::kStandUp:
					StandUp(a_mirror.registeredId, a_mirror.registered, a_why);
					break;
				case CopyDown::LetGo::kStaysDown:
					if (++copiesKeptDown <= 20) {
						REX::INFO("NpcSync: our copy {:08X} of {:08X} lay down for its runner's and stays down as it is: {} (life state {})", a_mirror.registeredId, a_id, a_why,
							static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_mirror.registered).lifeState));
					}
					break;
				case CopyDown::LetGo::kNone:
					break;
				}
				Puppets::ReleaseNpc(a_mirror.registered);
				meter.Released();  // and its evp
			} else {
				Puppets::Unregister(a_mirror.registered, a_mirror.registeredId);  // the actor is gone; just forget it
				if (loan != loans.end()) {
					if (!loan->second.Empty()) {
						++loansLost;
						REX::WARN("NpcSync: our copy {:08X} of {:08X}, a friend's companion, was gone before its loan was given back ({} lent, {} put away): {}",
							a_mirror.registeredId, a_id, loan->second.lent.size(), loan->second.putAway.size(), a_why);
					}
					KeepTakenOnly(loan);  // what was lent is gone with the actor
				}
			}
			a_mirror.registered = nullptr;
			a_mirror.registeredId = 0;
		}

		void StopMirroring(std::uint32_t a_id, bool a_runnerChanged = false)
		{
			savedPuppets.Forget(a_id);  // one let go of for a save and not mirrored again yet has no mirror here
			if (const auto it = mirrors.find(a_id); it != mirrors.end()) {
				StopMirroring(a_id, it->second, a_runnerChanged ? "its runner changed" : "mirroring stops", a_runnerChanged);
				mirrors.erase(it);
			}
		}

		std::uint32_t OwnerOf(std::uint32_t a_id)
		{
			const auto it = owners.find(a_id);
			return it != owners.end() ? it->second : 0;
		}

		template <class T>
		void SendList(const std::vector<T>& a_items, auto a_encode, bool a_reliable)
		{
			for (std::size_t i = 0; i < a_items.size(); i += Protocol::MAX_ACTORS_PER_PACKET) {
				const auto end = (std::min)(a_items.size(), i + Protocol::MAX_ACTORS_PER_PACKET);
				outgoing.push_back({ a_encode(std::vector<T>(a_items.begin() + i, a_items.begin() + end)), a_reliable });
			}
		}

		// Our companion's claims held back while a friend talks to it (Scan), a stretch of scans counted once, and when last.
		std::uint32_t                                        companionWaits = 0;
		std::unordered_map<std::uint32_t, Clock::time_point> companionWaitedAt;

		// Our companion a_owner's game runs is not claimed while a friend talks to it (Scan): counted, and logged now and then.
		void NoteCompanionWait(std::uint32_t a_id, std::uint32_t a_owner, std::uint32_t a_talker, Clock::time_point a_now)
		{
			if (companionWaitedAt.size() >= 512) {
				companionWaitedAt.clear();
			}
			const auto last = std::exchange(companionWaitedAt[a_id], a_now);
			if (last != Clock::time_point{} && a_now - last < 2s) {
				return;
			}
			if (MoveSync::Loggable(++companionWaits)) {
				REX::INFO("NpcSync: our companion {:08X} is not claimed from player {} while player {} talks to it ({} such waits so far)", a_id, a_owner, a_talker,
					companionWaits);
			}
		}

		// See HANDOFF_FROM: the player it is let go for, or 0. Not our companion, the NPC we're talking to or one holding
		// us (NpcPlace::StaysWithUs), one fighting us, nor one our player hit lately (NpcHold): a long shot's target stays
		// ours, so our killing blow lands where it runs. Not for a friend whose game a menu stops (it claims nothing), nor
		// one it came back from unclaimed twice in a row (HandOffClaim): another friend near it may still take it.
		std::uint32_t ShouldHandOff(RE::Actor* a_actor, std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (RaidWard::Ours(a_id) || handOffBook.Lately(a_id, a_now)) {  // nobody else takes a settler of our raid
				return 0;
			}
			if (a_id == talkingTo || Dialogue::Holds(a_actor) || PlacedScenes::Holds(a_id) || IsOurCompanion(a_actor) || a_actor->currentCombatTarget.get().get() == player ||
				hold.FoughtLately(a_id, a_now)) {
				return 0;
			}
			if (std::ranges::any_of(commanding, [&](const SettlerCommand::Judged& a_settler) { return a_settler.id == a_id; })) {
				return 0;  // a settler of the workbench our player commands at
			}
			const auto& at = a_actor->data.location;
			const float ours = at.GetDistance(player->data.location);
			if (ours < HANDOFF_FROM) {
				return 0;
			}
			const auto space = SpaceOf(a_actor);
			for (const auto& info : RemotePlayers::List()) {
				if (!info.state || std::pair{ info.state->cell, info.state->worldspace } != space) {
					continue;
				}
				if (PauseHandOff::Stopped(info.menu, info.loading) || handOffBook.BackedOff(a_id, info.id)) {
					continue;
				}
				const float theirs = at.GetDistance(RE::NiPoint3{ info.state->x, info.state->y, info.state->z });
				if (theirs < HANDOFF_TO && theirs * 2.0f < ours) {
					return info.id;
				}
			}
			return 0;
		}

		// An NPC we run as PauseHandOff::Decide takes it.
		PauseHandOff::Npc PauseFactsOf(RE::Actor* a_actor, std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto [cell, worldspace] = SpaceOf(a_actor);
			const auto& pos = a_actor->data.location;
			return {
				.id = a_id,
				.at = { cell, worldspace, pos.x, pos.y, pos.z },
				.companion = IsOurCompanion(a_actor),
				.talkingToUs = a_id == talkingTo,
				.holdsUs = Dialogue::Holds(a_actor) || PlacedScenes::Holds(a_id),
				.commanded = std::ranges::any_of(commanding, [&](const SettlerCommand::Judged& a_settler) { return a_settler.id == a_id; }),
				.fought = hold.FoughtLately(a_id, a_now),
				.handedOffLately = handOffBook.Lately(a_id, a_now),
			};
		}

		// A friend, as FriendlyHandOff weighs them for an NPC: their stand-in here, to ask whether the NPC is hostile to it.
		struct FriendNear
		{
			FriendlyHandOff::Friend facts;
			RE::Actor*              standIn = nullptr;
		};

		// The friend standing next to an NPC we run (not one ShouldHandOff gives away) whom it goes to, after
		// FriendlyHandOff::DWELL, or 0. The cheap facts first: an NPC near us, or with no friend near it, is let be without
		// asking the engine about hostility.
		std::uint32_t ShouldHandToFriend(RE::Actor* a_actor, std::uint32_t a_id, const std::vector<FriendNear>& a_friends, Clock::time_point a_now)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto [cell, worldspace] = SpaceOf(a_actor);
			const auto& pos = a_actor->data.location;
			const RemoteEdits::Spot at{ cell, worldspace, pos.x, pos.y, pos.z };
			const auto [ourCell, ourWorldspace] = SpaceOf(player);
			const auto& ourPos = player->data.location;
			const RemoteEdits::Spot us{ ourCell, ourWorldspace, ourPos.x, ourPos.y, ourPos.z };
			const bool anyNear = std::ranges::any_of(a_friends, [&](const FriendNear& a_friend) {
				return RemoteEdits::Within(RemoteEdits::Distance(at, a_friend.facts.at), FriendlyHandOff::FRIEND_WITHIN);
			});
			if (!anyNear || RaidWard::Ours(a_id) || RemoteEdits::Within(RemoteEdits::Distance(at, us), FriendlyHandOff::RUNNER_FROM)) {
				friendly.Forget(a_id);
				return 0;
			}
			std::vector<FriendlyHandOff::Friend> friends;
			friends.reserve(a_friends.size());
			for (const auto& f : a_friends) {
				auto facts = f.facts;
				facts.hostile = f.standIn && a_actor->GetHostileToActor(f.standIn);
				facts.refused = handOffBook.BackedOff(a_id, facts.id);
				friends.push_back(facts);
			}
			const auto it = owned.find(a_id);
			const FriendlyHandOff::Npc npc{
				.at = at,
				.hostileToUs = a_actor->GetHostileToActor(player),
				.inCombat = a_actor->IsInCombat() || a_actor->currentCombatTarget.get().get() != nullptr,
				.ours = IsOurCompanion(a_actor) || a_id == talkingTo || Dialogue::Holds(a_actor) || PlacedScenes::Holds(a_id) ||
				        std::ranges::any_of(commanding, [&](const SettlerCommand::Judged& a_settler) { return a_settler.id == a_id; }),
				.fought = hold.FoughtLately(a_id, a_now),
				.handedOffLately = handOffBook.Lately(a_id, a_now),
				.ranFor = it != owned.end() && it->second.ranSince != Clock::time_point{} ? a_now - it->second.ranSince : Clock::duration{},
			};
			if (friendly.Decide(a_id, npc, us, friends, a_now) != FriendlyHandOff::Why::kRelease) {
				return 0;
			}
			const auto taker = FriendlyHandOff::TakerOf(npc, us, friends);
			return taker ? taker->id : 0;
		}

		// Whether the actor's movement is blocked, the flag Puppets sets on every copy (kMovementBlocked, Puppets.cpp's
		// SUPPRESSED_BEHAVIOR) and a script sets to hold an NPC still.
		bool MovementBlocked(const RE::Actor* a_actor)
		{
			return a_actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kMovementBlocked);
		}

		// What the engine runs an NPC of ours on: its AI process level (0 high: full AI and pathing each frame; higher is
		// less), its current package's type and form, its combat target, and whether its movement is blocked. For the
		// `mirror <ref>` readout, so a copy's walk can be read against the AI its owner's game gives it.
		std::string DescribeAi(const RE::Actor* a_actor)
		{
			const auto process = a_actor->currentProcess;
			if (!process) {
				return "ai: no process";
			}
			const auto package = process->currentPackage.package;
			const auto target = a_actor->currentCombatTarget.get();
			return std::format("ai: level={} package={:08X} packType={} target={:08X}{} combat={} blocked={} sitState={}", process->processLevel, package ? package->GetFormID() : 0,
				package ? static_cast<int>(package->data.packType) : -1, target ? target->GetFormID() : 0, target && Puppets::IsPuppet(target.get()) ? " (a stand-in)" : "",
				a_actor->IsInCombat(), MovementBlocked(a_actor), static_cast<int>(a_actor->DoGetSitSleepState()));
		}

		// An actor's combat group and its target list, as 1.11.240 lays them out (CommonLibF4 only names the classes). Mirrored
		// in tools/engine-audit/types/F4MPTypes.h. Read for the `mirror <ref>` readout only.
		// - CombatGroup (0x128 bytes, allocated by +ED4A20, ID 2240029): its targets at +08 (a BSTArray: data +08, capacity +10,
		//   size +18, entries of 0xD0 bytes; CombatGroup::AddTarget, +E922A0, ID 2238104, and the target selector's pick,
		//   +EE8D00, ID 2240429, walk it), its members at +20 (data) and +30 (size), entries of 0x18 bytes with the member's
		//   handle first (AddTarget walks them), and the lock AddTarget takes for writing at +120.
		// - CombatTarget (one entry): the target's handle at +00 (AddTarget), and at +B4 the AI timer of its last attack on
		//   the group (ID 2238154, +E95DE0, which the victim's reaction to a hit calls through its controller, ID 2216384,
		//   +879F20; AddTarget starts it at a constant).
		struct CombatTargetEntry
		{
			std::uint32_t handle;           // 00
			std::byte     pad04[0xB0];
			float         lastAttackedAt;   // B4
			std::byte     padB8[0x18];
		};
		static_assert(offsetof(CombatTargetEntry, lastAttackedAt) == 0xB4);
		static_assert(sizeof(CombatTargetEntry) == 0xD0);

		struct CombatGroupMember
		{
			std::uint32_t handle;  // 00
			std::byte     pad04[0x14];
		};
		static_assert(sizeof(CombatGroupMember) == 0x18);

		struct CombatGroupLayout
		{
			std::byte             pad00[0x08];
			CombatTargetEntry*    targets;       // 08
			std::uint32_t         targetCapacity;  // 10
			std::uint32_t         pad14;
			std::uint32_t         targetCount;   // 18
			std::uint32_t         pad1C;
			CombatGroupMember*    members;       // 20
			std::uint32_t         memberCapacity;  // 28
			std::uint32_t         pad2C;
			std::uint32_t         memberCount;   // 30
			std::byte             pad34[0xEC];
			RE::BSReadWriteLock   lock;          // 120
		};
		static_assert(offsetof(CombatGroupLayout, targets) == 0x08);
		static_assert(offsetof(CombatGroupLayout, targetCount) == 0x18);
		static_assert(offsetof(CombatGroupLayout, members) == 0x20);
		static_assert(offsetof(CombatGroupLayout, memberCount) == 0x30);
		static_assert(offsetof(CombatGroupLayout, lock) == 0x120);
		static_assert(sizeof(CombatGroupLayout) == 0x128);

		// How well a_detector detects a_target, by the engine's own read of its detection list (+C97060, ID 2230190: the
		// higher of the entry's sight and sound levels, -1000 for no entry; kind 3 as the game's callers ask it).
		int DetectionLevel(RE::Actor* a_detector, RE::Actor* a_target)
		{
			static REL::Relocation<std::int32_t (*)(RE::Actor*, RE::Actor*, std::int32_t)> level{ REL::ID(2230190) };
			return level(a_detector, a_target, 3);
		}

		std::string NameOfTarget(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return "none";
			}
			const auto actor = a_ref->As<RE::Actor>();
			const auto player = actor && Puppets::IsPuppet(actor) ? RemotePlayers::PlayerIdFor(actor->GetFormID()) : 0;
			return player != 0 ? std::format("{:08X}(player {}'s stand-in)", a_ref->GetFormID(), player)
			                   : std::format("{:08X}{}", a_ref->GetFormID(), a_ref->IsPlayerRef() ? "(our player)" : "");
		}

		// Whom an NPC we run fights and could fight, for the `mirror <ref>` readout: every entry of its combat group's target
		// list (with how long ago that target last attacked the group, "never" for none), and each friend's stand-in here
		// (whether the NPC is hostile to it, how well it detects it, the stand-in's AI process level, where it stands and how
		// far off). So a fight that leaves a friend's stand-in alone says why: never a target, never detected, or ranked
		// below another.
		std::string DescribeFight(RE::Actor* a_actor)
		{
			std::string out = "fight: targets=[";
			const auto  now = RE::AITimer::fTimer();
			if (const auto group = reinterpret_cast<CombatGroupLayout*>(a_actor->GetCombatGroup())) {
				group->lock.lock_read();
				const auto count = (std::min)(group->targetCount, 8u);
				for (std::uint32_t i = 0; i < count; ++i) {
					const auto& entry = group->targets[i];
					const auto  ref = reinterpret_cast<const RE::ObjectRefHandle*>(&entry.handle)->get();
					const float ago = now - entry.lastAttackedAt;
					out += std::format("{}{} attacked={}", i ? " " : "", NameOfTarget(ref.get()),
						entry.lastAttackedAt > 0.0f && ago >= 0.0f && ago < 1.0e6f ? std::format("{:.1f}s ago", ago) : std::string("never"));
				}
				if (group->targetCount > count) {
					out += std::format(" +{} more", group->targetCount - count);
				}
				out += std::format("] members={}", group->memberCount);
				group->lock.unlock_read();
			} else {
				out += "] no group";
			}
			for (const auto& info : RemotePlayers::List()) {
				const auto standIn = info.actor;
				if (!standIn || standIn->IsDeleted() || standIn->IsDisabled()) {
					continue;
				}
				const auto& at = standIn->data.location;
				const auto  process = standIn->currentProcess;
				out += std::format(" standIn(player {})={:08X} hostile={} detects={} level={} at=({:.0f},{:.0f},{:.0f}) dist={:.0f}", info.id, standIn->GetFormID(),
					a_actor->GetHostileToActor(standIn), DetectionLevel(a_actor, standIn), process ? static_cast<int>(process->processLevel) : -1, at.x, at.y, at.z,
					at.GetDistance(a_actor->data.location));
			}
			return out;
		}

		// An NPC we run, as Scan sees it: one with its movement blocked is logged once (its AI can't walk it anywhere
		// whatever we send of it), and one whose combat target is a friend's stand-in is counted (the stand-in can't be hurt
		// or pushed aside, so that fight paths around something that never moves or dies: `net status`, fightStandIns=).
		void NoteOwnedAi(const RE::Actor* a_actor, std::uint32_t a_id, std::uint32_t& a_fightingStandIns)
		{
			if (MovementBlocked(a_actor)) {
				if (ownedBlocked.insert(a_id).second) {
					REX::INFO("NpcSync: {:08X}, which we run, has its movement blocked; its AI walks it nowhere ({})", a_id, DescribeAi(a_actor));
				}
			} else {
				ownedBlocked.erase(a_id);
			}
			const auto target = a_actor->currentCombatTarget.get();
			if (target && Puppets::IsPuppet(target.get())) {
				++a_fightingStandIns;
			}
		}

		// An NPC a stage of a shared quest puts somewhere (QuestPlacements), as it stands in our game.
		struct Placed
		{
			const QuestPlacements::Row* row = nullptr;
			std::uint32_t               quest = 0;
			std::uint32_t               npc = 0;
			std::uint32_t               marker = 0;
			std::uint32_t               markerCell = 0;
			QuestPutBack::Side          side = QuestPutBack::Side::kNone;
		};

		// Those whose stage is done here or waits here, with the quest not past it.
		std::vector<Placed> PlacedNpcs()
		{
			std::vector<Placed> placed;
			const auto          handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return placed;
			}
			for (const auto& row : QuestPlacements::ROWS) {
				const auto quest = handler->LookupForm<RE::TESQuest>(row.quest, StageRules::FileName(static_cast<StageRules::File>(row.file)));
				if (!quest || (quest->data.flags & StageLog::QUEST_RUNNING) == 0 || !QuestSync::SharesHere(quest)) {
					continue;
				}
				const auto waiting = QuestSync::Waiting(quest->GetFormID());
				const bool goneOn = std::ranges::any_of(row.ends, [&](std::uint16_t a_end) {
					return a_end != 0 && (QuestStageLayout::IsStageDone(quest, a_end) || std::ranges::contains(waiting, a_end));
				});
				const auto side = QuestPutBack::SideOf((quest->data.flags & StageLog::QUEST_COMPLETED) == 0, QuestStageLayout::IsStageDone(quest, row.stage),
					std::ranges::contains(waiting, row.stage), goneOn);
				if (side == QuestPutBack::Side::kNone) {
					continue;
				}
				const auto held = quest->GetAliasedRef(row.alias).get();
				if (!held || !held->As<RE::Actor>() || !Protocol::IsShareableRef(held->GetFormID())) {
					continue;
				}
				const auto markerFile = StageRules::FileName(static_cast<StageRules::File>(row.markerFile));
				const auto marker = handler->LookupFormID(row.marker, markerFile);
				const auto markerCell = handler->LookupFormID(row.cell, markerFile);
				if (marker != 0 && markerCell != 0) {
					placed.push_back({ &row, quest->GetFormID(), held->GetFormID(), marker, markerCell, side });
				}
			}
			return placed;
		}

		// The stage that put the NPC where it is now, at its marker and away from our player (QuestPutBack::LetsGo), or none.
		const Placed* LeftAtMarker(const std::vector<Placed>& a_placed, std::uint32_t a_id)
		{
			const auto it = std::ranges::find(a_placed, a_id, &Placed::npc);
			const auto actor = it != a_placed.end() ? SaveGuard::LookUp<RE::Actor>(a_id) : nullptr;
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!actor || !player) {
				return nullptr;
			}
			const bool busy = IsOurCompanion(actor) || a_id == talkingTo || std::ranges::contains(holding, a_id);
			return QuestPutBack::LetsGo(it->side, SpaceOf(actor).first, it->markerCell, SpaceOf(player).first, busy) ? &*it : nullptr;
		}

		// Whether the NPC, which nobody runs, is left unclaimed for a stage of its quest that waits here (QuestNpcHold).
		bool HeldForQuest(std::uint32_t a_id, const std::unordered_map<std::uint32_t, QuestNpcHold::Cause>& a_waited, Clock::time_point a_now)
		{
			const auto it = a_waited.find(a_id);
			if (it == a_waited.end() || a_id == talkingTo || std::ranges::contains(holding, a_id)) {
				return false;
			}
			const auto& cause = it->second;
			const auto  answer = questHold.Ask(a_id, cause, a_now);
			if (answer.say == QuestNpcHold::Say::kHeld) {
				REX::INFO("NpcSync: not offering to run {:08X} yet: stage {} of its quest {:08X} came from a friend and still waits here{}", a_id, cause.stage, cause.quest,
					cause.talk ? " for our player's conversation or scene to end" : "");
			} else if (answer.say == QuestNpcHold::Say::kGaveUp) {
				REX::INFO("NpcSync: offering to run {:08X} after all: nobody ran it for {} s, and stage {} of its quest {:08X} still waits here{}", a_id,
					std::chrono::duration_cast<std::chrono::seconds>(QuestNpcHold::LIMIT).count(), cause.stage, cause.quest,
					cause.talk ? " (our player's conversation or scene goes on)" : " (no conversation or scene of our player's holds it)");
			}
			return answer.hold;
		}

		// How far the nearest of our player (a_player, none to leave it out) and the friends is, in the same space.
		float NearestPlayer(RE::Actor* a_actor, const RE::PlayerCharacter* a_player, const std::vector<RemotePlayers::Info>& a_friends)
		{
			const auto& pos = a_actor->data.location;
			float       nearest = a_player ? WaveOrder::Sane(pos.GetDistance(a_player->data.location)) : WaveOrder::NOBODY;
			const auto  space = SpaceOf(a_actor);
			for (const auto& info : a_friends) {
				if (info.state && std::pair{ info.state->cell, info.state->worldspace } == space) {
					nearest = (std::min)(nearest, WaveOrder::Sane(pos.GetDistance(RE::NiPoint3{ info.state->x, info.state->y, info.state->z })));
				}
			}
			return nearest;
		}

		// The loaded actors with the runtime NPCs our game does not share yet nearest first (to our player or a friend), while
		// there are more of those than free places (WaveOrder::Sorts): the enemy beside a friend is never one of the unseen
		// because the engine listed it late. Empty otherwise: the engine's own order will do.
		std::vector<RE::ActorHandle> WaveNearestFirst(const RE::ProcessLists& a_lists)
		{
			std::size_t unshared = 0;
			for (const auto& handle : a_lists.highActorHandles) {
				const auto ptr = handle.get();
				unshared += ptr && Spawns::Unshared(ptr->GetFormID()) && !ptr->IsDead(false);
			}
			if (!WaveOrder::Sorts(unshared, Spawns::FreePlaces())) {
				return {};
			}
			const auto                                              player = RE::PlayerCharacter::GetSingleton();
			const auto                                              friends = RemotePlayers::List();
			std::vector<RE::ActorHandle>                            out;
			std::vector<std::pair<WaveOrder::Item, RE::ActorHandle>> wave;
			for (const auto& handle : a_lists.highActorHandles) {
				const auto ptr = handle.get();
				if (ptr && Spawns::Unshared(ptr->GetFormID())) {
					wave.push_back({ { NearestPlayer(ptr.get(), player, friends), ptr->GetFormID() }, handle });
				} else {
					out.push_back(handle);
				}
			}
			std::ranges::sort(wave, WaveOrder::Nearer, &std::pair<WaveOrder::Item, RE::ActorHandle>::first);
			for (const auto& [item, handle] : wave) {
				out.push_back(handle);
			}
			return out;
		}

		void Scan(Clock::time_point a_now)
		{
			using HandedTo = std::pair<std::uint32_t, std::uint32_t>;  // the NPC, and the player it is let go for
			std::vector<HandedTo>      handOff;
			std::vector<HandedTo>      friendlyOff;  // ours, handed to a friend standing next to them (FriendlyHandOff)
			std::vector<std::uint32_t> pausedOff;  // ours, handed to friends while our game is stopped (PauseHandOff)
			fightingStandIns = 0;
			const bool                 offers = PauseHandOff::Offers(stoppedFor);
			std::vector<PauseHandOff::Friend> friends;
			std::vector<FriendNear>           friendsNear;
			for (const auto& info : RemotePlayers::List()) {
				if (!info.state) {
					continue;
				}
				if (!offers) {
					friends.push_back({ RemoteEdits::SpotOf(*info.state), info.menu, info.loading });
				}
				friendsNear.push_back({ { .at = RemoteEdits::SpotOf(*info.state), .menu = info.menu, .loading = info.loading, .id = info.id }, info.actor });
			}
			std::unordered_set<std::uint32_t> loaded;
			std::vector<Protocol::ActorClaim> claims;
			holding.clear();
			commanding.clear();
			// The workbench our player is in workshop mode at, found as the mode opens (the nearest, as the game picks it).
			if (!OpenMenus::Open(OpenMenus::Menu::kWorkshop)) {
				commandBench = 0;
			} else if (commandBench == 0) {
				const auto player = RE::PlayerCharacter::GetSingleton();
				const auto bench = player ? RE::Workshop::FindNearestValidWorkshop(*player) : nullptr;
				commandBench = bench ? bench->GetFormID() : 0;
			}
			// A settlement the host's game runs for us (the shared workshop): its settlers stay the host's, a job is a request.
			const bool commandHostRuns = commandBench != 0 && WorkshopSync::HostRunsSettlement(commandBench);

			// The scene our player is in, if it is of a quest the session shares: its NPCs stay claimed for it whoever talks to
			// them (TalkOwner::KeepsHold).
			const auto ourPlayer = RE::PlayerCharacter::GetSingleton();
			const auto ourScene = ourPlayer ? ourPlayer->GetCurrentScene() : nullptr;
			const auto sharedScene = ourScene && ourScene->parentQuest && QuestSync::SharesHere(ourScene->parentQuest) ? ourScene : nullptr;

			const auto lists = RE::ProcessLists::GetSingleton();
			// Our companions no other game runs (one made here at runtime too, in no list of the session's): what they throw
			// and fire is ours to report (WeaponFire: their throws and shots arm its watches).
			std::vector<std::uint32_t> companions;
			if (lists) {
				for (const auto& handle : lists->highActorHandles) {
					const auto ptr = handle.get();
					const auto actor = ptr.get();
					if (!actor || actor->IsDead(false) || Puppets::IsPuppet(actor) || !IsOurCompanion(actor)) {
						continue;
					}
					const auto session = NpcSync::SessionId(actor->GetFormID());
					const auto owner = session ? NpcSync::Owner(session) : 0;
					if (owner == 0 || owner == NpcSync::LocalPlayer()) {
						WeaponFire::InstallForNpcs(actor);  // no-op once hooked
						companions.push_back(actor->GetFormID());
					}
				}
			}
			WeaponFire::SetOurCompanions(std::move(companions));
			const auto waited = QuestSync::WaitedNpcs();
			const auto placed = PlacedNpcs();
			std::vector<std::uint32_t> raidOff;  // ours, settlers of another player's raid (RaidWard::Spares)
			std::vector<std::uint32_t> placedOff;  // ours, moved to their marker by our own script (QuestPutBack::LetsGo)
			questHold.Keep([&](std::uint32_t a_id) { return waited.contains(a_id); });
			if (lists) {
				const auto                         nearestFirst = WaveNearestFirst(*lists);
				const std::span<const RE::ActorHandle> scanned = nearestFirst.empty() ? std::span<const RE::ActorHandle>{ lists->highActorHandles.data(), lists->highActorHandles.size() } : std::span<const RE::ActorHandle>{ nearestFirst };
				for (const auto& handle : scanned) {
					const auto ptr = handle.get();
					const auto actor = ptr.get();
					// One our game made at runtime is shared under a spawn id (Spawns) and run by our game for good: never
					// claimed, nor handed off. Loaded while dead too, so it isn't let go before the server has its death.
					if (actor && Protocol::IsSpawnRef(actor->GetFormID())) {
						if (const auto spawn = Spawns::Share(actor)) {
							WeaponFire::InstallForNpcs(actor);
							loaded.insert(spawn);
						}
						continue;
					}
					if (!IsCandidate(actor)) {
						continue;
					}
					WeaponFire::InstallForNpcs(actor);  // no-op once hooked
					const auto id = actor->GetFormID();
					loaded.insert(id);
					// Down (a candidate the engine calls dead: RunnerKeeps): kept by whoever runs it, never handed off or claimed
					// while it lies there, or a friend's copy would take over standing. Counted, and logged now and then.
					if (actor->IsDead(false)) {
						if (downNow.size() >= 256) {
							downNow.clear();
						}
						if (downNow.insert(id).second && ++downKept <= 20) {
							REX::INFO("NpcSync: {:08X} is down here (life state {}), not dead: {} till it is up", id,
								static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState), OwnerOf(id) == localId ? "ours to run, handed to nobody" : "claimed by nobody");
						}
						continue;
					}
					downNow.erase(id);
					// ... and the NPCs of a town's scene our game runs for the session (PlacedScenes): claimed as a
					// conversation's speaker is, taken over if a friend's game ran them till now. A scene's NPC only while it keeps its claim (SceneClaim.h).
					// Not one a friend is in a conversation with while it only holds us in a scene: their conversation needs it
					// run in their game (TalkOwner::KeepsHold).
					if ((Dialogue::HoldsForClaim(actor) && id != refusedTalk) || PlacedScenes::Holds(id)) {
						const bool sharedQuest = sharedScene && actor->GetCurrentScene() == sharedScene;
						if (TalkOwner::KeepsHold(peerTalks, localId, id, id == talkingTo && talkFirm, sharedQuest, a_now)) {
							holding.push_back(id);
							yieldedHolds.erase(id);
						} else if (yieldedHolds.size() < 256 && yieldedHolds.insert(id).second) {
							REX::INFO("NpcSync: {:08X} holds our player in a scene, but player {} is in a conversation with it: no longer claimed for our scene, so their game can take it over and it can talk there",
								id, peerTalks.Holder(id, localId, a_now).value_or(0));
						}
					}

					const auto owner = OwnerOf(id);
					if (commandBench != 0) {
						// One taken over lately, or refused, waits out its cooldown so the others get their turn.
						const auto step = SettlerCommand::Decide(BenchIdOf(*actor), commandBench, owner, localId, commandHostRuns);
						if (step == SettlerCommand::Step::kKeep || (step == SettlerCommand::Step::kTakeOver && !claimBook.TakeoverPending(id))) {
							commanding.push_back({ id, step });
						}
					}
					if (owner == localId) {
						NoteOwnedAi(actor, id, fightingStandIns);
						// A settler of another player's raid, which our game ran as the raid began: let go, for the raider's game to run.
						// Shielded here, it would never fall, and the raid would not end. Not one our player talks to or commands.
						const bool kept = id == talkingTo || IsOurCompanion(actor) || std::ranges::contains(holding, id) ||
						                  std::ranges::any_of(commanding, [&](const SettlerCommand::Judged& a_settler) { return a_settler.id == id; });
						if (!kept && RaidWard::Spares(id)) {
							raidOff.push_back(id);
						} else if (LeftAtMarker(placed, id)) {
							placedOff.push_back(id);
						} else if (const auto nearer = ShouldHandOff(actor, id, a_now)) {
							friendly.Forget(id);
							handOff.push_back({ id, nearer });
						} else if (const auto beside = ShouldHandToFriend(actor, id, friendsNear, a_now)) {
							friendlyOff.push_back({ id, beside });
						} else if (!offers && !RaidWard::Ours(id) && PauseHandOff::Decide(stoppedFor, PauseFactsOf(actor, id, a_now), friends) == PauseHandOff::Why::kRelease) {
							pausedOff.push_back(id);
						} else if (offers) {
							// Our companion now, run here already for another reason (talked to before the recruit): claimed again
							// as a companion, once, so no friend's talk or hit takes it over (NpcClaims::Book::Offer).
							const bool essential = WorldSync::IsEssential(actor);
							if (const auto reason = claimBook.Offer(id, owner, localId, IsOurCompanion(actor), WorldSync::MayClaim(id, essential), a_now)) {
								claims.push_back({ id, *reason, essential });
								REX::INFO("NpcSync: {:08X}, which our game runs, is our companion now: claimed as one, so a friend's talk or hit can't take it over ({} such so far)", id,
									claimBook.CompanionUpgrades());
							}
						}
						continue;
					}
					// Just handed to a friend: give their game time to claim it (HandOffClaim::CLAIM_WAIT), then it is ours again.
					if (owner == 0 && handOffBook.Waits(id, a_now)) {
						continue;
					}
					// Our game stopped a while: nothing new to run, it would only stand still (PauseHandOff::Offers).
					if (!offers) {
						continue;
					}
					// Companions follow their own player, so that player's game must run them. Nothing the session has dead,
					// and nothing at all until its dead list is in after a load: the server would take a copy alive only in
					// an older save for one that came back (WorldSync::MayClaim). Not again while a claim awaits its answer, nor for a
					// while after another player who has it as a companion too kept it (NpcClaims::Book::Offer). One our game
					// keeps essential is offered marked so, even with the session having it dead: its death waits here, and from
					// the host's game the claim undoes one an older build saved by mistake (Dogmeat, taken for dead as he went down).
					const bool essential = WorldSync::IsEssential(actor);
					const bool companion = IsOurCompanion(actor);
					// A settler of another player's raid is theirs to run, or nobody's; one that died in it is nobody's (RaidWard).
					if (!companion && RaidWard::Spares(id)) {
						continue;
					}
					// Our companion another game runs is not taken from it while a friend talks to it (their status names it,
					// TalkOwner): the conversation is theirs, and the server refuses that takeover too (Server.cpp's handleClaims).
					// Our claim goes once it is over.
					if (companion && owner != 0) {
						if (const auto talker = peerTalks.Holder(id, localId, a_now)) {
							NoteCompanionWait(id, owner, *talker, a_now);
							continue;
						}
					}
					// Nobody's, and a friend's stage of its quest still waits here: that stage may move it, so it is not ours to
					// place yet (QuestNpcHold). One our player talks to, or that holds them, is claimed above all the same.
					if (owner == 0 && !companion && (LeftAtMarker(placed, id) || HeldForQuest(id, waited, a_now))) {
						continue;
					}
					if (const auto reason = claimBook.Offer(id, owner, localId, companion, WorldSync::MayClaim(id, essential), a_now)) {
						claims.push_back({ id, *reason, essential });
					}
				}
			}
			ScanFrames(a_now, loaded, claims);
			claimBook.Expire(a_now);
			hold.Expire(a_now);
			hands.Expire(a_now);
			friendly.Expire(a_now);
			handOffBook.Expire(a_now);
			std::erase_if(letGoAt, [&](const auto& a_entry) { return a_now - a_entry.second >= LET_GO_KEPT; });

			// NPCs we run that are no longer loaded go back to the pool, and so do the ones a friend is
			// much nearer to (their game claims them). One that died here is kept until our report of its
			// death ends it (NpcHold): released as it fell, a friend's game where it still lived took it
			// over, and our kill was not believed. What we said they wear is forgotten with them, as the
			// server forgets it: when we run one again we report it afresh.
			// Ours that a friend's game takes on while ours is stopped go the same way (PauseHandOff).
			std::vector<std::uint32_t> released;
			const auto                 handOver = [&](std::uint32_t a_id, HandOffClaim::Kind a_kind, std::uint32_t a_for) {
				SayHeldBuild(a_id);
				owners.erase(a_id);
				owned.erase(a_id);
				sentGear.erase(a_id);
				seatTeller.Forget(a_id);
				runBuilds.erase(a_id);
				nameLooks.erase(a_id);
				sentRolls.Forget(a_id);
				hold.Forget(a_id);
				handOffBook.HandedOff(a_id, a_kind, a_for, a_now);
				letGoAt[a_id] = a_now;
				released.push_back(a_id);
			};
			const auto saidPlaced = [&](std::uint32_t a_id) {
				if (const auto left = LeftAtMarker(placed, a_id)) {
					REX::INFO("NpcSync: letting {:08X} go: stage {} of {:08X} moved it to {:08X} in cell {:08X}, and our player is not there", a_id, left->row->stage, left->quest,
						left->marker, left->markerCell);
				}
			};
			for (const auto id : raidOff) {
				handOver(id, HandOffClaim::Kind::kNearer, 0);
				REX::INFO("NpcSync: letting {:08X} go: it is a settler of another player's raid, whose game runs it", id);
			}
			for (const auto id : placedOff) {
				saidPlaced(id);
				handOver(id, HandOffClaim::Kind::kNearer, 0);
			}
			for (const auto [id, to] : handOff) {
				handOver(id, HandOffClaim::Kind::kNearer, to);
				++handOffs;
				REX::INFO("NpcSync: handing {:08X} to a nearer player (player {})", id, to);
			}
			for (const auto [id, to] : friendlyOff) {
				handOver(id, HandOffClaim::Kind::kFriendly, to);
				++friendlyHandOffs;
				REX::INFO("NpcSync: handing {:08X} to a player standing next to it (player {}; friendly, we are over {:.0f} units off; {} such so far)", id, to,
					FriendlyHandOff::RUNNER_FROM, friendlyHandOffs);
			}
			for (const auto id : pausedOff) {
				handOver(id, HandOffClaim::Kind::kPaused, 0);
				++pauseHandOffs;
			}
			if (!pausedOff.empty()) {
				REX::INFO("NpcSync: our game stopped for {} s; handing {} NPCs to friends near them (the first {:08X})",
					std::chrono::duration_cast<std::chrono::seconds>(stoppedFor).count(), pausedOff.size(), pausedOff.front());
			}
			for (auto it = owned.begin(); it != owned.end();) {
				if (!loaded.contains(it->first)) {
					const auto actor = LoadedActor(it->first);
					if (hold.Keep(it->first, actor && actor->IsDead(false), a_now)) {
						++it;
						continue;
					}
					if (KeepWaiting(it->first, it->second)) {
						++it;
						continue;
					}
					saidPlaced(it->first);
					SayHeldBuild(it->first);
					hold.Forget(it->first);
					released.push_back(it->first);
					letGoAt[it->first] = a_now;
					owners.erase(it->first);
					sentGear.erase(it->first);
					seatTeller.Forget(it->first);
					runBuilds.erase(it->first);
					nameLooks.erase(it->first);
					sentRolls.Forget(it->first);
					it = owned.erase(it);
				} else {
					++it;
				}
			}

			SendList(claims, [](const std::vector<Protocol::ActorClaim>& a) { return Protocol::Encode(a); }, true);
			// What each one lost here since our last report of it goes ahead of the release, while the server still has us
			// running it and passes it on: after it, our game shares it no more (a friend's grenade dealt as our player went
			// through a door was lost so: specs/tla/NpcBlow.tla, NpcBlow_ReleaseWear).
			for (auto& packet : WorldSync::LastWords(released)) {
				outgoing.push_back({ std::move(packet), true });
			}
			SendList(released, [](const std::vector<std::uint32_t>& a) { return Protocol::EncodeRelease(a); }, true);
		}

		// A menu stops our game (pause menu, Pip-Boy): our NPCs stand still, so their states stop
		// too, and the others' copies run their own AI rather than freezing with ours.
		bool GamePaused()
		{
			return GameStop::Now();
		}

		// Fighting, or near enough to a player to be watched closely.
		bool IsFast(RE::Actor* a_actor, const RE::NiPoint3& a_pos, RE::PlayerCharacter* a_player, const std::vector<RemotePlayers::Info>& a_friends)
		{
			if (a_actor->IsInCombat()) {
				return true;
			}
			if (a_player && a_pos.GetDistance(a_player->data.location) < FAST_RANGE) {
				return true;
			}
			const auto space = SpaceOf(a_actor);
			return std::ranges::any_of(a_friends, [&](const RemotePlayers::Info& a_info) {
				return a_info.state && std::pair{ a_info.state->cell, a_info.state->worldspace } == space &&
				       a_pos.GetDistance(RE::NiPoint3{ a_info.state->x, a_info.state->y, a_info.state->z }) < FAST_RANGE;
			});
		}

		// Gives back every NPC we run and lets go of the ones we copy.
		void LeaveAll()
		{
			std::vector<std::uint32_t> released;
			for (const auto& [id, track] : owned) {
				SayHeldBuild(id);
				owners.erase(id);
				released.push_back(id);
			}
			owned.clear();
			seatTeller.Clear();
			claimBook.Clear();
			hold.Clear();
			switchOns.Clear();
			bringIns.Clear();
			for (auto& [id, mirror] : mirrors) {
				StopMirroring(id, mirror);
			}
			mirrors.clear();
			talkingTo = 0;
			talkFirm = false;
			refusedTalk = 0;
			holding.clear();
			yieldedHolds.clear();
			commanding.clear();
			commandBench = 0;
			sentFrames.clear();
			SendList(released, [](const std::vector<std::uint32_t>& a) { return Protocol::EncodeRelease(a); }, true);
		}

		// Whether the NPC's graph stands (MirrorGait::Reported).
		bool GraphStands(const RE::Actor* a_actor)
		{
			static const RE::BSFixedString& idleVar = *new RE::BSFixedString{ MirrorGait::IDLE_VARIABLE };
			std::int32_t                   locomotion = 0;
			return static_cast<const RE::IAnimationGraphManagerHolder*>(a_actor)->GetGraphVariableImplInt(idleVar, locomotion) && locomotion == 0;
		}

		// The gait the NPC's own graph plays and the rate its clip plays at, for its copies (MirrorGait.h; a dog's,
		// CreatureGait.h). Left out when its graph does not say.
		void ReadGait(const RE::Actor* a_actor, const Puppets::GaitGraph& a_kind, Protocol::ActorState& a_state)
		{
			const auto   graph = static_cast<const RE::IAnimationGraphManagerHolder*>(a_actor);
			std::int32_t state = 0;
			float        rate = 0.0f;
			switch (a_kind.family) {
			case MirrorGait::Family::kPerson:
				{
					static const RE::BSFixedString& gaitVar = *new RE::BSFixedString{ MirrorGait::GAIT_VARIABLE };
					static const RE::BSFixedString& weaponGaitVar = *new RE::BSFixedString{ MirrorGait::WEAPON_GAIT_VARIABLE };
					const bool drawn = WeaponOut(*a_actor);
					const auto gait = graph->GetGraphVariableImplInt(drawn ? weaponGaitVar : gaitVar, state) ? MirrorGait::PersonGait(drawn, state) : std::nullopt;
					if (!gait) {
						return;
					}
					a_state.gait = static_cast<std::uint8_t>(*gait);
					if (const auto rateVar = MirrorGait::PersonRate(drawn, *gait); rateVar && graph->GetGraphVariableImplFloat(Puppets::VariableName(rateVar), rate)) {
						a_state.gaitRate = CreatureGait::PackRate(rate);
					}
					break;
				}
			case MirrorGait::Family::kDog:
				{
					static const RE::BSFixedString& rangeVar = *new RE::BSFixedString{ CreatureGait::RANGE_VARIABLE };
					const auto                     gait = graph->GetGraphVariableImplInt(rangeVar, state) ? CreatureGait::Find(state) : nullptr;
					if (!gait || !graph->GetGraphVariableImplFloat(Puppets::VariableName(gait->rateVariable), rate)) {
						return;
					}
					a_state.gait = gait->id;
					a_state.gaitRate = CreatureGait::PackRate(rate);
					break;
				}
			case MirrorGait::Family::kCreature:
				{
					const auto own = graph->GetGraphVariableImplInt(Puppets::VariableName(a_kind.stateVariable), state) ? MirrorGait::CreatureState(state) : std::nullopt;
					if (!own) {
						return;
					}
					a_state.gait = *own;
					break;
				}
			default:
				return;
			}
			a_state.flags |= Protocol::kOwnGait;
		}

		void SendOwnedStates(Clock::time_point a_now)
		{
			if (GamePaused()) {
				return;
			}
			const bool slowTick = ++stateTick % 2 == 0;
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto friends = RemotePlayers::List();
			std::uint32_t fast = 0;
			// In a big wave of enemies our game made, only those nearest a friend go at every tick (WaveOrder::FULL_RATE).
			std::unordered_set<std::uint32_t> slowed;
			if (!slowTick) {
				std::vector<WaveOrder::Item> fighting;
				for (const auto& [id, track] : owned) {
					const auto actor = Protocol::IsSpawnRef(id) ? LoadedActor(id) : nullptr;
					if (actor && actor->IsInCombat()) {
						fighting.push_back({ NearestPlayer(actor, nullptr, friends), id });
					}
				}
				slowed = WaveOrder::Beyond(fighting);
			}
			std::vector<Protocol::ActorState> states;
			for (auto& [id, track] : owned) {
				const auto actor = LoadedActor(id);
				if (!actor) {
					// A power armor frame we run: its state goes among the NPCs' when it is due (FrameShare::Due).
					if (auto state = FrameState(id, a_now)) {
						states.push_back(*state);
					} else if ((track.leftWaiting || KeepWaiting(id, track)) && track.lastState && a_now - track.standingSentAt >= CompanionRules::STANDING_EVERY) {
						// Asked here too, the moment its 3D goes: the claim pass asks only once it leaves the high process list (`loaded`),
						// which can be seconds later, and a friend's copy left NpcPlace::LOST_AFTER (3 s) without a state runs its own AI
						// (rig 2026-12-19: 7.7 s from the last state to the first standing one).
						// Our companion waiting where our player left it (KeepWaiting): standing there, said often enough that
						// the friends' copies never go a NpcPlace::LOST_AFTER without a state.
						track.standingSentAt = a_now;
						states.push_back(CompanionRules::Standing(*track.lastState, Protocol::SentMs(FrameClock::StampAt(a_now))));
					}
					continue;
				}
				// Down and getting up again (essential-down, bleeding out: the engine's IsDead answers true) is sent, saying so:
				// the friends' copies lie down with it (CopyDown). Up to 0.28 none was, and they stood on, fighting.
				const auto lifeState = static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState);
				const bool isDead = actor->IsDead(false);
				if (!CopyDown::Sends(isDead, lifeState)) {
					continue;
				}
				const auto& pos = actor->data.location;
				if (!IsFast(actor, pos, player, friends)) {
					if (!slowTick) {
						continue;
					}
				} else {
					// Going down or getting up is said at once all the same.
					const auto life = CopyDown::SaysDown(isDead, lifeState) ? Protocol::ActorLife::kDown : Protocol::ActorLife::kUp;
					if (slowed.contains(id) && track.lastState && track.lastState->life == life) {
						continue;
					}
					++fast;
				}
				float       speed = 0.0f;
				if (track.lastTime != Clock::time_point{}) {
					const float dt = std::chrono::duration<float>(a_now - track.lastTime).count();
					if (dt > 0.0f) {
						const float dx = pos.x - track.lastPosition.x;
						const float dy = pos.y - track.lastPosition.y;
						speed = std::sqrt(dx * dx + dy * dy) / dt;
					}
				}
				track.lastPosition = pos;
				track.lastTime = a_now;

				Protocol::ActorState state;
				state.refId = id;
				// When it was sampled, on our clock: the place read is the one the frame before left it in, as a player's
				// (FrameClock::StampAt), and the copies draw the states as far apart as these say (MirrorClock.h).
				state.sentMs = Protocol::SentMs(FrameClock::StampAt(a_now));
				std::tie(state.cell, state.worldspace) = SpaceOf(actor);
				state.x = pos.x;
				state.y = pos.y;
				state.z = pos.z;
				state.heading = actor->data.angle.z;
				const auto process = actor->currentProcess;
				const auto middle = process ? process->middleHigh : nullptr;
				// Which graph it has, told once and kept with the track; asked again while it had none (a graph loads late).
				if (track.graph.family == MirrorGait::Family::kNone) {
					track.graph = Puppets::GaitGraphOf(actor);
				}
				const auto& kind = track.graph;
				state.speed = MirrorGait::Reported(middle ? middle->animationSpeed : 0.0f, speed, kind.family, middle && !(middle->animationSpeed > 0.0f) && GraphStands(actor));
				state.moveMode = static_cast<std::uint16_t>(static_cast<const RE::ActorState&>(*actor).moveMode);
				// The way its own graph has it go, rather than guessed from its path by the copies.
				{
					static const RE::BSFixedString& directionVar = *new RE::BSFixedString{ "Direction" };
					float                          direction = 0.0f;
					if (static_cast<const RE::IAnimationGraphManagerHolder*>(actor)->GetGraphVariableImplFloat(directionVar, direction)) {
						state.direction = Protocol::PackDirection(direction);
						state.flags |= Protocol::kOwnDirection;
					}
				}
				ReadGait(actor, kind, state);
				// The pitch it aims its gun at and how far that aim is turned from its body, from the point its combat AI gave
				// its weapon aim; the copies have no AI to give them one (AimPoint::ForMirror).
				if (const auto point = Puppets::AimPointOf(actor)) {
					const AimPoint::Point feet{ pos.x, pos.y, pos.z };
					const AimPoint::Point at{ point->x, point->y, point->z };
					state.aimPitch = Protocol::PackAimPitch(AimPoint::OwnerPitch(feet, at));
					state.aimTurn = Protocol::PackAimTurn(AimPoint::OwnerTurn(feet, state.heading, at));
				}
				if (WeaponOut(*actor)) {
					state.flags |= Protocol::kWeaponDrawn;
				}
				if (actor->IsSneaking()) {
					state.flags |= Protocol::kSneaking;
				}
				state.life = CopyDown::SaysDown(isDead, lifeState) ? Protocol::ActorLife::kDown : Protocol::ActorLife::kUp;
				// One whose position, heading or speed the engine hands us as no finite number (or far outside any world) is
				// left out of this send: friends' games refuse a whole list for one such state, every NPC's in it with it.
				if (state.IsFinite()) {
					states.push_back(state);
					track.lastState = state;
					track.leftWaiting = false;  // loaded here again: its own states go
				}
			}
			fastNpcs = fast;
			SendList(states, [](const std::vector<Protocol::ActorState>& a) { return Protocol::Encode(a, Protocol::MessageType::kActorStates); }, false);
		}

		// The furniture an NPC of ours is in, told on a change (WatchSeats). a_here: loaded, and run by its own AI here.
		void TellSeat(std::uint32_t a_id, RE::Actor* a_actor, bool a_here, bool a_ambush)
		{
			const bool isDead = a_here && a_actor->IsDead(false);
			const bool down = isDead && CopyDown::SaysDown(isDead, static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState));
			switch (NpcSeatCopy::LookAt(a_here, isDead, down)) {
			case NpcSeatCopy::Look::kLeave:
				return;
			case NpcSeatCopy::Look::kForget:
				seatTeller.Forget(a_id);
				return;
			case NpcSeatCopy::Look::kTell:
				break;
			}
			const auto used = Seats::Read(a_actor, Equipment::InPowerArmor(a_actor));
			const auto seat = NpcSeatRules::Tell({ .own = used.own, .rests = used.rests, .ambush = a_ambush, .dead = isDead });
			if (const auto say = seatTeller.Look(a_id, seat)) {
				outgoing.push_back({ Protocol::Encode(*say, Protocol::MessageType::kReportNpcSeat), true });
				if (MoveSync::Loggable(++seatsTold)) {
					REX::INFO("NpcSync: {:08X} (ours) {} ({} told so far)", a_actor->GetFormID(),
						seat ? std::format("sits in furniture {:08X} (base {:08X}, sit state {})", used.own.ref, seat->base, used.own.sitState) : std::string{ "got up" }, seatsTold);
				}
			}
		}

		// The ways into its seat start over for a copy that is mirrored anew: a new body, or one its own AI had meanwhile.
		void RenewSeat(std::uint32_t a_id, std::uint32_t a_owner)
		{
			if (const auto seat = seatCopies.SeatOf(a_id)) {
				seatCopies.Forget(a_id);
				seatCopies.On({ a_owner, a_id, seat });
			}
		}

		// A copy we seated is taken out of its furniture: its cell may go under it, or it is to lie down.
		void LeaveSeat(std::uint32_t a_id, std::uint32_t a_owner, RE::Actor* a_actor, Mirror& a_mirror)
		{
			Puppets::StandUp(a_actor);
			a_mirror.seat = {};
			RenewSeat(a_id, a_owner);
		}

		// A copy of an NPC another game runs, in furniture here though its owner told of no seat, and nothing else of this game's
		// has it: it lay down by its own AI (after a load, before its owner's states came).
		bool LiesAgainstWord(RE::Actor* a_user)
		{
			const auto it = std::ranges::find_if(mirrors, [&](const auto& a_entry) { return a_entry.second.registered == a_user; });
			return it != mirrors.end() && Puppets::IsRegistered(a_user) && !seatCopies.SeatOf(it->first) && !seatOwnerSince.contains(it->first) &&
			       it->first != talkingTo && !a_user->GetCurrentScene() && !Puppets::IsHeld(a_user) && !a_user->IsDead(false) && !Puppets::IsNpcDown(a_user);
		}

		// Puts our copy in the furniture its owner's game told of, holds it there, and stands it up as theirs gets up
		// (NpcSeatRules::Copies). a_latest: their last state of it.
		void StepSeat(std::uint32_t a_id, std::uint32_t a_owner, RE::Actor* a_actor, Mirror& a_mirror, const Protocol::ActorState& a_latest, Clock::time_point a_now, ArmorFrames::PlayTime a_played)
		{
			auto& work = a_mirror.seat;
			if (seatCopies.Size() == 0 && !work.held) {
				return;
			}
			const auto told = seatCopies.SeatOf(a_id);
			if (work.told != told) {
				work.told = told;
				work.search = {};
				work.tries = work.triesLogged = 0;
				work.logged = false;
			}
			const auto in = Puppets::FurnitureOf(a_actor);
			const auto sit = static_cast<std::int32_t>(a_actor->DoGetSitSleepState());
			const auto target = told && !StandInSeat::NeverSeats(told->base) ? Seats::Find(work.search, *told, a_actor, a_now) : RE::NiPointer<RE::TESObjectREFR>{};
			const auto spot = target ? target->data.location : told ? RE::NiPoint3{ told->x, told->y, told->z } : in ? in->data.location : a_actor->data.location;
			const auto where = NpcSeatCopy::InFurniture(static_cast<bool>(in), in && target && in.get() == target.get(), in && in->As<RE::Actor>(), sit);

			struct Point
			{
				Clock::time_point at;
				float             x, y;
			};
			std::vector<Point> points;
			points.reserve(a_mirror.snapshots.size());
			for (const auto& snapshot : a_mirror.snapshots) {
				points.push_back({ snapshot.received, snapshot.state.x, snapshot.state.y });
			}
			const bool walks = NpcSeatCopy::Walks(points, spot.x, spot.y, where.target || where.other);
			if (const auto since = seatOwnerSince.find(a_id); since != seatOwnerSince.end()) {
				if (NpcSeatCopy::WaitsForWord(told.has_value(), a_now - since->second, walks)) {
					return;
				}
				seatOwnerSince.erase(since);
			}

			const NpcSeatRules::Copy copy{
				.found = static_cast<bool>(target),
				.near = told && RE::NiPoint3{ a_latest.x, a_latest.y, a_latest.z }.GetDistance(spot) <= StandInSeat::NEAR,
				.ready = Seats::Ready(work.readySince, a_actor, a_played),
				.inArmor = Equipment::InPowerArmor(a_actor),
				.inTarget = where.target,
				.inOther = where.other,
				.inAmbush = in && WorldSync::IsAmbushFurniture(in.get()),
				.moves = walks,
				// Held by a kill move, a grab or its frame copy: theirs till they let go.
				.busy = a_actor->GetCurrentScene() || a_id == talkingTo || (!work.held && Puppets::IsHeld(a_actor)),
				.down = a_actor->IsDead(false) || Puppets::IsNpcDown(a_actor) || a_latest.life == Protocol::ActorLife::kDown,
			};
			// Each try that did not get it in, ENTRY_WAIT on: where the engine's entry stopped, as for a stand-in.
			const StandInSeat::Facts progress{ .found = copy.found, .inTarget = copy.inTarget, .tries = work.tries, .sinceTried = a_played - work.triedAt };
			if (StandInSeat::ProgressDue(progress, work.triesLogged)) {
				work.triesLogged = work.tries;
				REX::INFO("NpcSync: our copy {:08X} is not in furniture {:08X} ({}) after try {} of {}: sit state {}, {}; {}", a_actor->GetFormID(), target->GetFormID(),
					Seats::Classes(target->GetObjectReference()), work.tries, StandInSeat::MAX_TRIES, sit, StandInSeat::EntryStopped(sit), Seats::UsersOf(target.get()));
			}

			const auto act = seatCopies.Step(a_id, copy, Clock::time_point{ a_played.time_since_epoch() });
			switch (NpcSeatCopy::GripFor(act, work.held)) {
			case NpcSeatCopy::Grip::kTake:
				Puppets::Hold(a_actor, true);
				work.held = true;
				break;
			case NpcSeatCopy::Grip::kLetGo:
				Puppets::Hold(a_actor, false);
				work.held = false;
				break;
			case NpcSeatCopy::Grip::kKeep:
				break;
			}
			switch (act) {
			case NpcSeatRules::Act::kFollow:
				break;
			case NpcSeatRules::Act::kStand:
				Puppets::StandUp(a_actor);
				work.held = false;
				work.logged = false;
				if (MoveSync::Loggable(++seatsLeft)) {
					REX::INFO("NpcSync: our copy {:08X} stood up out of furniture {:08X}: in player {}'s game it {} ({} so far)", a_actor->GetFormID(), in ? in->GetFormID() : 0, a_owner,
						told ? (walks ? "walks off" : "uses other furniture") : "is up", seatsLeft);
				}
				break;
			case NpcSeatRules::Act::kEnter:
				{
					if (const auto room = Seats::MakeRoom(target.get(), LiesAgainstWord); !room.empty()) {
						REX::INFO("NpcSync: furniture {:08X} had no room for our copy {:08X}: {}", target->GetFormID(), a_actor->GetFormID(), room);
					}
					const auto way = seatCopies.Snap(a_id) ? Puppets::Entry::kSnap : Puppets::Entry::kActivate;
					++work.tries;
					work.triedAt = a_played;
					const bool asked = Puppets::Enter(a_actor, target.get(), way);
					Puppets::Hold(a_actor, true);
					work.held = true;
					if (MoveSync::Loggable(seatsEntered + seatsMissed + 1) || work.tries > 1) {
						REX::INFO("NpcSync: {:08X} sits in player {}'s game; our copy {:08X} sent into furniture {:08X} (theirs {:08X}) by {} (try {} of {}{})", a_id, a_owner, a_actor->GetFormID(),
							target->GetFormID(), told->ref, way == Puppets::Entry::kSnap ? "SnapIntoInteraction" : "activation", work.tries, StandInSeat::MAX_TRIES,
							asked ? "" : ", refused at once");
					}
					break;
				}
			case NpcSeatRules::Act::kHold:
				if (work.logged) {
					break;
				}
				if (copy.inTarget) {
					work.logged = true;
					if (MoveSync::Loggable(++seatsEntered)) {
						REX::INFO("NpcSync: our copy {:08X} is in furniture {:08X} (sit state {}) after {} way(s) in ({} so far)", a_actor->GetFormID(), in->GetFormID(), sit, work.tries, seatsEntered);
					}
				} else if ((copy.found && StandInSeat::Spent(progress)) || (!copy.found && work.search.looks >= Seats::LOOKS_SAID)) {
					work.logged = true;
					if (MoveSync::Loggable(++seatsMissed)) {
						REX::WARN("NpcSync: {:08X} sits in furniture {:08X} (base {:08X}) in player {}'s game; {}: our copy {:08X} is left standing where it was ({} so far)", a_id, told->ref,
							told->base, a_owner, copy.found ? "it never got in" : "no such furniture here", a_actor->GetFormID(), seatsMissed);
					}
				}
				break;
			}
		}

		// What the NPCs we run sit in: told of (TellSeat), and looked at for ambush furniture (AmbushShare::Watch). A creature of
		// ours that comes out
		// of the hole it lay in opens it in every game, as its own exit opened ours. One that lies in a hole the session has
		// open again closes it. A copy of a friend's has no AI and plays no exit, so only the game that runs it says it.
		void WatchSeats(Clock::time_point a_now)
		{
			if (GamePaused()) {
				return;
			}
			for (auto& [id, track] : owned) {
				const auto actor = LoadedActor(id);
				if (!actor || Puppets::IsRegistered(actor)) {
					TellSeat(id, actor, false, false);
					track.seat = {};  // not here to look at, so what it sat in before is not known to be left
					continue;
				}
				const auto          furniture = Puppets::FurnitureOf(actor);
				AmbushShare::Look   look;
				look.furniture = furniture ? furniture->GetFormID() : 0;
				look.ambush = furniture && WorldSync::IsAmbushFurniture(furniture.get());
				look.alive = !actor->IsDead(false);
				look.sessionOpen = look.ambush ? WorldSync::AmbushSaid(look.furniture) : std::nullopt;
				TellSeat(id, actor, true, look.ambush);
				const auto said = AmbushShare::Watch(track.seat, look, a_now);
				if (said.say != AmbushShare::Say::kNothing) {
					REX::INFO("NpcSync: {:08X} (ours) {} ambush furniture {:08X}", LocalId(id), said.say == AmbushShare::Say::kOpened ? "came out of" : "lies again in", said.furniture);
					WorldSync::ReportAmbush(said.furniture, said.say == AmbushShare::Say::kOpened);
				}
			}
		}

		// What an NPC of ours wears, and what its game rolled besides (0.25.0, RolledGear.h): the armor and weapons it carries and
		// the mods on what it wears, so a friend's copy is made to match. Not for a dead one (its corpse is the shared loot's) or
		// one with nothing at all yet (an inventory the engine hasn't filled would strip every copy of its roll).
		Protocol::NpcEquipment ReadOwnGear(std::uint32_t a_id, RE::Actor* a_actor)
		{
			Protocol::NpcEquipment report{ 0, a_id, Equipment::Read(a_actor) };
			if (!a_actor->IsDead(false)) {
				if (auto carried = Equipment::ReadCarried(a_actor); carried && report.items.size() < Protocol::MAX_EQUIPMENT && (!report.items.empty() || !carried->empty())) {
					report.rolledRead = true;
					report.carried = std::move(*carried);
					report.mods = Equipment::ReadMods(a_actor);
					report.counts = Equipment::ReadCounts(a_actor);  // a friend's copy holds no more of a throwable than ours
				}
			}
			return report;
		}

		// We let a robot go whose build was held back for the robot workbench: its parts as they are now go ahead of the release,
		// while the server still has us running it. Read off its reference, which keeps them when it is unloaded, with the
		// gear it has now: a new arm goes with its weapon. The last report's where its gear can't be read.
		void SayHeldBuild(std::uint32_t a_id)
		{
			const auto last = sentGear.find(a_id);
			if (!benchHold.Holds(a_id) || last == sentGear.end()) {
				return;
			}
			const auto local = LocalId(a_id);
			const auto actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
			auto       mods = Equipment::ReadActorMods(actor).value_or(std::vector<Protocol::ItemMod>{});
			if (!benchHold.LastWord(a_id, mods)) {
				return;
			}
			REX::INFO("NpcSync: {:08X}, which we let go, has another build of {} mods than we said: said to the others first", a_id, mods.size());
			auto report = last->second;
			if (auto now = ReadOwnGear(a_id, actor); now.rolledRead) {
				now.frame = report.frame;
				report = std::move(now);
			}
			report.modsRead = report.modsChanged = true;
			report.actorMods = std::move(mods);
			outgoing.push_back({ Protocol::Encode(report, Protocol::MessageType::kReportNpcEquipment), true });
			++gearSent;
		}

		// Reports the gear of the NPCs we run whenever it changes (and once when we start running one).
		void SendOwnedGear()
		{
			if (GamePaused()) {
				return;
			}
			const auto bench = OpenMenus::TimesOf(OpenMenus::Menu::kRobotMod);
			const bool browsing = ActorMods::Browsing(bench.open, bench.openedAt, bench.closedAt, worldLoadedAt, Clock::now());
			for (const auto& [id, track] : owned) {
				const auto actor = LoadedActor(id);
				// A dead one is reported once (it may have died before its first report), then left alone.
				if (!actor || (actor->IsDead(false) && sentGear.contains(id))) {
					continue;
				}
				auto             report = ReadOwnGear(id, actor);
				ActorMods::Said said;
				// The mods on the NPC itself (a robot's parts from the robot workbench), and the frame it is in: a change to
				// either is reported as a change of its gear is. Not while our own work to give our copy the session's build
				// is open (taken over before it was given): those parts are nobody's build, and the session's stands
				// (ActorMods::Say, SessionBuilds). The build read at the take-over is kept all the same, so a later one that
				// differs is our player's change at the robot workbench: said as one, and made our work's, so a later mirror
				// never undoes it in our world. A part shot off is no change: it is read as on. Our companion's are
				// ours: its build is the one our player made.
				if (auto mods = Equipment::ReadActorMods(actor)) {
					const auto work = modWork.find(id);
					const bool open = !IsOurCompanion(actor) && work != modWork.end() && !work->second.Check(*mods);
					said = benchHold.Say(browsing, id, open, runBuilds[id], *mods);
					if (said.changed) {
						REX::INFO("NpcSync: {:08X}, which we run, has another build of {} mods now: said to the others", id, mods->size());
						if (work != modWork.end()) {
							work->second.Mine(*mods);
						}
					}
					report.modsRead = said.read;
					report.modsChanged = said.changed;
					if (said.read) {
						report.actorMods = std::move(*mods);
					}
				}
				if (benchHold.Quiet(id, sentGear.contains(id), said)) {
					continue;  // our player is looking through its parts: its build and the weapons of it go together, afterwards
				}
				if (Equipment::InPowerArmor(actor)) {
					const auto frame = Equipment::PowerArmorFrameOf(actor);
					const auto base = frame ? frame->GetObjectReference() : nullptr;
					report.frame = base && Protocol::IsShareableRef(base->GetFormID()) ? base->GetFormID() : 0;
					if (hosting && frame && FrameRef(frame->GetFormID())) {
						ParkedSuits::OnNpcIn(frame->GetFormID());
					}
				}
				if (const auto last = sentGear.find(id); last != sentGear.end() && last->second == report) {
					continue;
				}
				outgoing.push_back({ Protocol::Encode(report, Protocol::MessageType::kReportNpcEquipment), true });
				sentGear[id] = std::move(report);
				++gearSent;
			}
		}

		// Puts the session's name (or none) on our reference. Said with its length: the text is one a player typed.
		void PutName(std::uint32_t a_id, RE::Actor* a_actor, const std::string& a_name)
		{
			if (!NpcNaming::Put(a_actor, a_name)) {
				return;
			}
			++namesPut;
			if (a_name.empty()) {
				REX::INFO("NpcSync: {:08X} has no name of a player's in the session: ours is taken off", a_id);
			} else {
				REX::INFO("NpcSync: {:08X} has a name of {} characters in the session: shown here", a_id, Name::Characters(a_name));
			}
		}

		// The names players gave the NPCs we run, and our companion's whoever runs it: said when new or changed, one a second
		// at most (the server's budget is made for that), and the session's put on one that lost or never had it. The copies
		// we mirror show the session's, looked at each time: a workbench of ours can rename a friend's copy too. Only on an
		// NPC of the companions' kind, so nobody can rename a settler or a story's NPC in a friend's game.
		void SyncNames(Clock::time_point a_now)
		{
			if (GamePaused()) {
				return;
			}
			const auto sessions = [](std::uint32_t a_id) {
				const auto it = knownNames.find(a_id);
				return it != knownNames.end() ? it->second : std::string{};
			};
			bool       said = false;
			const auto look = [&](std::uint32_t a_id, RE::Actor* a_actor, bool a_ourCompanion) {
				const auto name = NpcNaming::Read(a_actor);
				const auto session = sessions(a_id);
				if (!name || (name->empty() && session.empty() && !nameLooks.contains(a_id)) || !Spawns::IsCompanionKind(a_actor)) {
					return;
				}
				switch (const auto verdict = NpcNameRules::Decide(nameLooks[a_id], *name, session, a_ourCompanion, a_now); verdict) {
				case NpcNameRules::Do::kNothing:
					break;
				case NpcNameRules::Do::kSay:
				case NpcNameRules::Do::kSayChanged:
					outgoing.push_back({ Protocol::Encode(Protocol::NpcName{ 0, a_id, verdict == NpcNameRules::Do::kSayChanged, *name }, Protocol::MessageType::kReportNpcName), true });
					knownNames[a_id] = *name;  // the session's, unless the server answers with another
					++namesSaid;
					said = true;
					REX::INFO("NpcSync: {:08X} (ours) has a name of {} characters from our player{}: told", a_id, Name::Characters(*name),
						verdict == NpcNameRules::Do::kSayChanged ? ", changed" : "");
					break;
				case NpcNameRules::Do::kPut:
					PutName(a_id, a_actor, session);
					nameLooks[a_id].last = NpcNaming::Read(a_actor);  // as it took it: what our own doing left is no change of our player's
					break;
				}
			};
			for (const auto& [id, track] : owned) {
				if (said) {
					break;  // the rest at the next look
				}
				if (const auto actor = LoadedActor(id); actor && !actor->IsDead(false)) {
					look(id, actor, IsOurCompanion(actor));
				}
			}
			for (const auto& [id, mirror] : mirrors) {
				const auto actor = LoadedActor(id);
				if (!actor || mirror.registered != actor) {
					continue;
				}
				if (IsOurCompanion(actor)) {
					if (!said && !actor->IsDead(false)) {
						look(id, actor, true);
					}
					continue;
				}
				const auto known = knownNames.find(id);
				if (known == knownNames.end()) {
					continue;  // nothing said of it: it keeps what it has
				}
				if (const auto name = NpcNaming::Read(actor); name && *name != known->second && Spawns::IsCompanionKind(actor)) {
					PutName(id, actor, known->second);
				}
			}
		}

		// Whether our copy of a mirrored NPC may be dressed to its owner's roll (RolledGear): not our companion or a friend's,
		// nor a settler. What they wear is what a player gave them in that game, never a roll to put right. A settler is one
		// linked to a workbench here, a copy of the host's settler spawn (SpawnKind::kSettler: a beacon's recruit placed by
		// Spawns has no workbench link here), or any NPC in the workshop NPCs' faction (a plugin's settler at a settlement
		// this game hasn't linked, a recruit on its way).
		bool RolledDressable(RE::Actor* a_actor, std::uint32_t a_id)
		{
			constexpr std::uint32_t WORKSHOP_NPC_FACTION = 0x000337F3;  // WorkshopNPCFaction
			static const auto       workshopNpcs = RE::TESForm::GetFormByID<RE::TESFaction>(WORKSHOP_NPC_FACTION);
			return RolledGear::Dressable({ .ourCompanion = IsOurCompanion(a_actor),
				.friendsCompanion = Companions::FollowsFriend(a_id),
				.benchLinked = BenchIdOf(*a_actor) != 0,
				.settlerSpawn = Spawns::IsSettlerCopy(a_id),
				.workshopNpc = workshopNpcs && a_actor->IsInFaction(workshopNpcs) });
		}

		// Our copy dressed to the gear its owner's game rolled (Equipment::WearRolled), when its owner's last report says it and
		// the copy may be (RolledDressable, rolledBook); the equip commands it issued. nullopt: not so (GearPlan's Wear then).
		std::optional<std::uint32_t> DressRolled(RE::Actor* a_actor, std::uint32_t a_id)
		{
			const auto report = knownRolled.find(a_id);
			if (report == knownRolled.end() || !rolledBook.May(a_id)) {
				return std::nullopt;
			}
			if (!RolledDressable(a_actor, a_id)) {
				if (rolledOwnSaid.insert(a_id).second) {
					++rolledOwn;
					REX::INFO("NpcSync: {:08X} is not dressed to its owner's roll here (a companion's or a settler's: what a player gave it); a friend's companion and the host's settler are lent its gear, any other wears what it carries of its owner's", a_id);
				}
				return std::nullopt;
			}
			auto       given = givenBook.Of(a_id, GivenTo(a_actor));
			const auto done = Equipment::WearRolled(a_actor, report->second, given);
			if (!given.empty()) {
				givenBook.Set(a_id, GivenTo(a_actor), std::move(given));
			}
			if (!done.ready) {
				return std::nullopt;
			}
			rolledTaken += done.taken;
			rolledGiven += done.given;
			if (done.changed) {
				++rolledDressings;
			}
			if (rolledBook.Dressed(a_id, done.changed)) {
				REX::WARN("NpcSync: {:08X} was dressed to its owner's roll {} times in a row and still differs; it keeps what it has until its owner's gear changes", a_id,
					RolledGear::MAX_DRESSINGS);
			}
			if (done.later) {
				dressAgainAt[a_id] = Clock::now() + StandInGear::REGIVE_GAP;
			}
			auto& watch = rolledWatch[a_id];
			watch.dressedAt = Clock::now();
			watch.checkAt = watch.dressedAt + ROLLED_CHECK;
			return done.equipped;
		}

		// Whether a loan should be given back now: its copy is a friend's companion no longer (dismissed, or ours now) or dead
		// (a corpse here holds no more than theirs).
		bool LoanEnds(RE::Actor* a_actor, std::uint32_t a_id)
		{
			return !CompanionGear::Lends({ .friendsCompanion = Companions::FollowsFriend(a_id),
				.hostsSettler = Spawns::IsSettlerCopy(a_id),
				.ourCompanion = IsOurCompanion(a_actor),
				.dead = a_actor->IsDead(false) });
		}

		// The loan given back (its own put on again, the friend's taken out), and the copy dressed again from what it carries
		// a frame later (dressAgainAt, then RetryWears through the wait for item work). The give-back was item work, so a Wear
		// now would wait ItemWork::QUIET and be lost.
		void GiveLoanBack(RE::Actor* a_actor, std::uint32_t a_id, std::unordered_map<std::uint32_t, CompanionGear::Loan>::iterator a_loan)
		{
			const bool had = !a_loan->second.Empty();
			loanGivenBack += Equipment::GiveBackCompanionGear(a_actor, a_loan->second);
			KeepTakenOnly(a_loan);
			if (had) {
				dressAgainAt[a_id] = Clock::now();
			}
		}

		// A mirrored NPC ready for item work dressed: to its owner's roll (DressRolled), else from what it carries (Wear). Our copy
		// of a friend's companion is lent what their companion wears and ours lacks and dressed in the same item work
		// (Equipment::LendCompanionGear, CompanionGear.h: their Piper wore her own coat here whatever they gave her), and its
		// loan is given back once it ends (LoanEnds). Only a whole report (one RolledGear keeps, knownRolled:
		// NpcEquipment::rolledRead) gives back or strips, since one that is not whole may lack what it wears (an inventory its
		// game hasn't filled, an item with no ID here). How many equip commands it issued.
		std::uint32_t Dress(RE::Actor* a_actor, std::uint32_t a_id, const std::vector<std::uint32_t>& a_items)
		{
			if (const auto rolled = DressRolled(a_actor, a_id)) {
				return *rolled;
			}
			const auto loan = loans.find(a_id);
			if (!LoanEnds(a_actor, a_id)) {
				static const std::vector<Protocol::ItemMods> noMods;
				const auto known = knownRolled.find(a_id);
				const bool whole = known != knownRolled.end();
				const auto lent = Equipment::LendCompanionGear(a_actor, loans[a_id], a_items, whole, whole ? known->second.mods : noMods);
				loanLends += lent.lent;
				loanGivenBack += lent.givenBack;
				loanPutAway += lent.putAway;
				return lent.equipped;
			}
			if (loan != loans.end() && !loan->second.Empty()) {
				GiveLoanBack(a_actor, a_id, loan);
				return 0;
			}
			if (loan != loans.end()) {
				KeepTakenOnly(loan);
			}
			return Equipment::Wear(a_actor, a_items);
		}

		// A mirrored NPC dressed like its owner's copy, once the engine has it ready for item work (Equipment::ReadyForItems): not
		// at once when its 3D is new or its process not made, a moment later (RetryWears). How many equip commands it issued.
		std::uint32_t WearOrLater(RE::Actor* a_actor, std::uint32_t a_id, const std::vector<std::uint32_t>& a_items)
		{
			if (!Equipment::ReadyForItems(a_actor, "Wear")) {
				wearLater.insert(a_id);
				return 0;
			}
			wearLater.erase(a_id);
			return Dress(a_actor, a_id, a_items);
		}

		// The loans looked at once a second (CheckLoans). One whose copy is a friend's companion no longer or dead is given back
		// then, though no gear report comes (a dismissal changes none of what it wears). One whose copy no longer wears what
		// the friend's does is dressed again (the engine can undo a dressing on its own, as a load after one did with a lent
		// gun), at most LOAN_REDRESSES times for each report, as CheckRolled does for a rolled copy.
		constexpr auto    LOAN_CHECK = 1s;
		constexpr int     LOAN_REDRESSES = 3;
		Clock::time_point loansCheckedAt{};

		void CheckLoans(Clock::time_point a_now)
		{
			if (loans.empty() || a_now < loansCheckedAt + LOAN_CHECK) {
				return;
			}
			loansCheckedAt = a_now;
			for (auto it = loans.begin(); it != loans.end();) {
				const auto next = std::next(it);
				const auto id = it->first;
				const auto actor = it->second.Empty() ? nullptr : LoadedActor(id);
				const auto mirror = mirrors.find(id);
				// Only our mirror's. One we mirror no more was given back as we stopped (StopMirroring). One with a dressing on
				// its way waits for it.
				if (!actor || mirror == mirrors.end() || mirror->second.registered != actor || wearLater.contains(id) || dressAgainAt.contains(id) ||
					!actor->Get3D() || !Equipment::ReadyForItems(actor, "CheckLoans")) {
					it = next;
					continue;
				}
				if (LoanEnds(actor, id)) {
					REX::INFO("NpcSync: {:08X} is a friend's companion or the host's settler no longer, or dead, so what it was lent goes back", id);
					GiveLoanBack(actor, id, it);
				} else if (const auto gear = knownGear.find(id); gear != knownGear.end() && loanRedresses[id] < LOAN_REDRESSES) {
					if (const auto differs = Equipment::CompanionMatch(actor, &it->second, gear->second, knownRolled.contains(id))) {
						const auto tries = ++loanRedresses[id];
						++loansRedressed;
						REX::INFO("NpcSync: {:08X}, a friend's companion or the host's settler, no longer wears what theirs does ({}), so it is dressed again ({} of {})", id, *differs, tries,
							LOAN_REDRESSES);
						dressAgainAt[id] = a_now;
					}
				}
				it = next;
			}
		}

		// The copies that waited for the engine are dressed as it gets them ready, each frame (usually none are waiting).
		void RetryWears()
		{
			// A copy whose gun was only taken away to be swapped for one built with its owner's mods: dressed again once the
			// engine let go of the old one's 3D (StandInGear::REGIVE_GAP), through the wait for item work.
			const auto now = Clock::now();
			for (auto it = dressAgainAt.begin(); it != dressAgainAt.end();) {
				if (now < it->second) {
					++it;
					continue;
				}
				wearLater.insert(it->first);
				it = dressAgainAt.erase(it);
			}
			for (auto it = wearLater.begin(); it != wearLater.end();) {
				const auto id = *it;
				const auto actor = LoadedActor(id);
				const auto mirror = mirrors.find(id);
				const auto gear = knownGear.find(id);
				if (!actor || mirror == mirrors.end() || mirror->second.registered != actor || gear == knownGear.end()) {
					it = wearLater.erase(it);  // gone, or no longer ours to dress: a new registration dresses it again
					continue;
				}
				if (!Equipment::ReadyForItems(actor, "Wear")) {
					++it;
					continue;
				}
				it = wearLater.erase(it);
				const auto equips = Dress(actor, id, gear->second);
				meter.Count(equips);
				++gearApplied;
				if (equips != 0) {
					REX::INFO("NpcSync: {:08X} dressed now that the engine has it ready ({} put on)", id, equips);
				}
			}
		}

		// The copies dressed to their owner's roll looked at again (rolledWatch): one the engine changed since (its outfit rolled
		// again, an outfit piece put back on) is dressed again through the wait for item work. Each frame, each copy every
		// ROLLED_CHECK; a look reads its inventory and plans (the walk over its lists is kept: Equipment::ReachOf).
		void CheckRolled(Clock::time_point a_now)
		{
			for (auto it = rolledWatch.begin(); it != rolledWatch.end();) {
				const auto id = it->first;
				auto&      watch = it->second;
				if (a_now < watch.checkAt) {
					++it;
					continue;
				}
				watch.checkAt = a_now + ROLLED_CHECK;
				if (wearLater.contains(id) || dressAgainAt.contains(id)) {
					++it;  // a dressing is on its way
					continue;
				}
				const auto actor = LoadedActor(id);
				if (actor && actor->IsDead(false)) {
					// Before the report's: a dead one's report (no rolled gear) has gone. A cell's reset may bring it back
					// with a fresh roll: dressed afresh then.
					givenBook.Died(id);
					it = rolledWatch.erase(it);
					continue;
				}
				const auto mirror = mirrors.find(id);
				const auto report = knownRolled.find(id);
				if (!actor || mirror == mirrors.end() || mirror->second.registered != actor || report == knownRolled.end() || !RolledDressable(actor, id)) {
					it = rolledWatch.erase(it);  // gone, or no longer ours to dress: its next dressing watches it again
					continue;
				}
				const auto given = givenBook.Of(id, GivenTo(actor));
				const auto differs = Equipment::RolledCheck(actor, report->second, given);
				if (!differs) {
					watch.undone = 0;
					++it;
					continue;
				}
				if (!rolledBook.May(id) || watch.undone >= RolledGear::MAX_DRESSINGS) {
					// Given up on: the engine undid each dressing. What it rolled on top last is taken out (its corpse would hold
					// more than the owner's), all but the copy's last marked item, and the copy is left so until its owner's
					// gear changes.
					const auto taken = Equipment::TakeRolledLeftovers(actor, report->second, given);
					if (!taken) {
						++it;  // its items not ready: the next look
						continue;
					}
					if (leftoversSaid < ROLLED_UNDONE_SAID_MAX) {
						++leftoversSaid;
						REX::INFO("NpcSync: our copy {:08X} of {:08X} is given up on; {} items its owner's lacks taken out, the rest left as it is", actor->GetFormID(), id, *taken);
					}
					it = rolledWatch.erase(it);
					continue;
				}
				++rolledUndone;
				++watch.undone;
				if (rolledUndoneSaid < ROLLED_UNDONE_SAID_MAX) {
					++rolledUndoneSaid;
					REX::INFO("NpcSync: our copy {:08X} of {:08X} no longer matches its owner's roll {:.1f} s after its dressing ({}); dressed again{}", actor->GetFormID(), id,
						std::chrono::duration<float>(a_now - watch.dressedAt).count(), *differs,
						watch.undone >= RolledGear::MAX_DRESSINGS ? ", the last time until its owner's gear changes" : "");
				}
				wearLater.insert(id);
				++it;
			}
		}

		// The game's side of ActorMods::Work::Give for one copy.
		struct ModdedCopy
		{
			RE::Actor* actor = nullptr;

			// Found, never made: making one inside the VM on a mirrored NPC has crashed the game (Papyrus.h).
			[[nodiscard]] bool Scripted() const { return Papyrus::BoundObject(actor, "Actor", false, false) != nullptr; }
			[[nodiscard]] bool MayChange() const { return Equipment::MayChange(actor, OwnGear::Change::kDressCopy); }
			void               Attach(const Protocol::ItemMod& a_mod) const { Equipment::AttachActorMod(actor, a_mod); }
			void               Remove(const Protocol::ItemMod& a_mod) const { Equipment::RemoveActorMod(actor, a_mod); }
			[[nodiscard]] std::optional<std::vector<Protocol::ItemMod>> Read() const { return Equipment::ReadActorMods(actor); }
		};

		// Gives the copies we mirror the session's build (ActorMods), all of a copy's changes in one go, so its 3D is rebuilt
		// once. One copy each GEAR_INTERVAL, so a settlement's robots aren't all rebuilt in one frame. Never our own companion:
		// its build is the one our player made, and the session's once we run it (SessionBuilds: a companion owner's report
		// replaces it).
		void ApplyActorMods(Clock::time_point a_now)
		{
			if (GamePaused() || !Equipment::ActorModsKnown()) {
				return;
			}
			for (auto& [id, work] : modWork) {
				if ((work.done && !work.gearDue) || work.gaveUp || work.Resting(a_now)) {
					continue;
				}
				const auto actor = LoadedActor(id);
				const auto mirror = mirrors.find(id);
				const bool mirrored = actor && mirror != mirrors.end() && mirror->second.registered == actor;
				if (!mirrored || IsOurCompanion(actor)) {
					continue;
				}
				if (work.done) {
					// A part brings its own weapon (a robot's arm): the owner's gear is put on again now that our copy has the
					// parts, a look after they went on, where the Wear that came with the report kept the old arm's weapon.
					if (actor->Get3D()) {
						work.gearDue = false;
						REX::INFO("NpcSync: {:08X} has its owner's {} mods now ({} calls)", id, work.want.size(), work.calls);
						if (const auto gear = knownGear.find(id); gear != knownGear.end()) {
							meter.Count(WearOrLater(actor, id, gear->second));
							++gearApplied;
						}
					}
					continue;
				}
				// A copy's fight is its owner's game's: the engine never runs a puppet's combat update (Puppets), so IsInCombat set by a hit
				// stays set for good (a robot shot at by a friend took no part for two minutes on the rig, 2026-12-17). A hit lately
				// here or its weapon out (mirrored from its owner's) is the fight.
				const bool fighting = hold.FoughtLately(id, a_now) || WeaponOut(*actor);
				if (!ActorMods::Ready(true, actor->Get3D() != nullptr, actor->IsDead(false), fighting, false)) {
					continue;
				}
				const auto have = Equipment::ReadActorMods(actor);
				if (!have) {
					continue;  // our copy has a mod made at runtime: left as it is
				}
				const bool lookedAgain = work.noScript;
				const auto gave = work.Give(*have, a_now, ModdedCopy{ actor });
				if (lookedAgain && !work.noScript && gave != ActorMods::Gave::kMatched && modScriptLateSaid.insert(id).second) {
					REX::INFO("NpcSync: {:08X} has an Actor script object bound now (none at an earlier look); its owner's mods are given to our copy", id);
				}
				switch (gave) {
				case ActorMods::Gave::kNothing:
				case ActorMods::Gave::kMatched:
					break;
				case ActorMods::Gave::kNoScript:
					// Nothing is done for it now: counted, and the first of each race (a few a session) said, not warned of.
					if (modNoScript.insert(id).second) {
						const auto base = actor->GetNPC();
						const auto race = actor->race ? actor->race->GetFormID() : 0;
						if (modNoScriptRaces.insert(race).second && modNoScriptRaces.size() <= MOD_NO_SCRIPT_SAID) {
							REX::INFO("NpcSync: {:08X} (base {:08X}, race {:08X}) has no Actor script object bound, so its own {} mods aren't given to our copy: it keeps "
							          "its own, looked at again every {} s (a base with no script, a brahmin's, never has one); others of its race are only counted (modsNoScript=)",
								id, base ? base->GetFormID() : 0, race, work.want.size(), ActorMods::Work::LOOK_AGAIN.count());
						}
					}
					break;
				case ActorMods::Gave::kRefused:
					++modsRefused;
					break;
				case ActorMods::Gave::kGiven:
				case ActorMods::Gave::kGaveUp:
					if (work.calls > 0) {
						modChanges += static_cast<std::uint32_t>(work.calls);
						OurActs::Note(LocalId(id), OurActs::By::kNpcSync, OurActs::Act::kParts, OwnerOf(id));
					}
					if (gave == ActorMods::Gave::kGiven) {
						++modsGiven;
						REX::INFO("NpcSync: our copy of {:08X} is given its owner's parts in one go ({} changes, from {} mods to {})", id, work.calls,
							have->size(), work.want.size());
					} else {
						++modsGaveUp;
						REX::WARN("NpcSync: {:08X} still differs from its owner's mods after {} calls; left as it is until they change", id, work.calls);
					}
					return;
				}
			}
		}

		// Reports what the NPCs we run were rolled as whenever it changes (and once when we start running one): a leveled
		// one's templates and level, and a spawn of ours's factions. A dead one is reported once, then left alone. A body
		// a quest's globals roll (Curie's) is nobody's to report: every game's own globals decide it (NpcRoll::Rolled).
		void SendOwnedRolls()
		{
			if (GamePaused()) {
				return;
			}
			for (const auto& [id, track] : owned) {
				if (!NpcRoll::Rolled(id)) {
					continue;
				}
				const auto actor = LoadedActor(id);
				if (!actor || (actor->IsDead(false) && sentRolls.Has(id))) {
					continue;
				}
				const auto identity = Rolls::Read(actor, id, Protocol::IsSpawnRef(id));
				if (!identity || !sentRolls.Changed(*identity)) {
					continue;
				}
				outgoing.push_back({ Protocol::Encode(*identity, Protocol::MessageType::kReportNpcIdentity), true });
				RollHook::Learn(*identity, false);  // ours, until the session's says otherwise: a load of an older save builds it so again
				++rollsSent;
			}
		}

		// Our copies of NPCs a friend's game runs, made what their report says they are (NpcRoll::Decide): only while we
		// mirror them (never our companion, our conversation's partner or one holding us), alive, and a few tries each.
		void CheckRolls(Clock::time_point a_now)
		{
			for (const auto id : rolls.Due()) {
				const auto theirs = rolls.Find(id);
				const auto actor = LoadedActor(id);
				const auto mirror = mirrors.find(id);
				if (!theirs) {
					rolls.Settled(id);
					continue;
				}
				if (!actor || actor->IsDead(false) || mirror == mirrors.end() || mirror->second.registered != actor) {
					continue;  // checked once it is mirrored (Check)
				}
				const bool copy = Spawns::CopyIdOf(actor->GetFormID()) != 0;
				const auto ours = Rolls::ReadOurs(actor, copy);
				const auto plan = NpcRoll::Decide(ours, *theirs, [&](std::uint32_t a_npc) { return Rolls::ReachOf(ours.originalBase).Has(a_npc); });
				// The check the runner's report became (protocol 57): with one roll per session every game built the same NPC,
				// so a report that differs from ours is counted (net status: rolls ... differ=) and logged, once per NPC.
				if ((plan.templates || plan.level) && rollsDiffered.size() < NpcRoll::Book::MAX && rollsDiffered.insert(id).second) {
					RollHook::NoteDiffer();
					REX::INFO("NpcSync: {:08X} differs from player {}'s roll of it ({}): {}", id, theirs->playerId, Rolls::Name(plan.roll), Rolls::Describe(actor));
				}
				if (!plan.Any()) {
					rolls.Settled(id);
					if (plan.roll != NpcRoll::Roll::kSame) {
						++rollsKept;
						REX::INFO("NpcSync: {:08X} keeps our game's roll, not player {}'s: {}", id, theirs->playerId, Rolls::Name(plan.roll));
					}
					continue;
				}
				switch (rolls.Ask(id, a_now)) {
				case NpcRoll::Book::Go::kWait:
					break;
				case NpcRoll::Book::Go::kGiveUp:
					rolls.Settled(id);
					++rollsKept;
					REX::INFO("NpcSync: {:08X} is still not player {}'s roll after {} tries; left as our game has it ({})", id, theirs->playerId, NpcRoll::Book::TRIES, Rolls::Describe(actor));
					break;
				case NpcRoll::Book::Go::kTry:
					meter.Count(Rolls::Apply(actor, *theirs, plan));
					rollsWritten += plan.templates || plan.level;
					factionsSet += !plan.add.empty() || !plan.remove.empty();
					break;
				}
			}
		}

		// A plugin NPC's vendor factions (protocol 86). The ones our own scripts put an NPC in (a settler given a store's job at our
		// settlement) are told whenever they change, for each NPC we run or mirror: the settlement's owner's game is the one
		// that ran the job, whoever runs the settler now. The server tells the others the union of what the games say.
		void SendVendors(Clock::time_point a_now)
		{
			if (GamePaused() || !Rolls::VendorSync() || a_now < nextVendors) {
				return;
			}
			nextVendors = a_now + VENDOR_INTERVAL;
			const auto tell = [&](std::uint32_t a_id) {
				if (!Protocol::IsShareableRef(a_id) || !NpcRoll::Rolled(a_id)) {
					return;
				}
				const auto actor = LoadedActor(a_id);
				if (!actor || actor->IsDead(false) || Spawns::CopyIdOf(actor->GetFormID()) != 0) {
					return;  // a spawn's copy takes its factions whole (kFactions)
				}
				auto own = Rolls::OwnVendorFactions(actor);
				const auto chests = own.empty() ? 0 : StoreLinks::OwnCount(actor);  // how many level chests its store sells from
				if (!sentVendors.Changed(a_id, own, chests)) {
					return;
				}
				Protocol::NpcIdentity identity;
				identity.refId = a_id;
				NpcRoll::SetVendorFactions(identity, std::move(own), chests);
				outgoing.push_back({ Protocol::Encode(identity, Protocol::MessageType::kReportNpcIdentity), true });
				++vendorsSent;
			};
			for (const auto& [id, track] : owned) {
				tell(id);
			}
			for (const auto& [id, mirror] : mirrors) {
				tell(id);
			}
		}

		// ...and the ones the others' scripts put an NPC in, put on our NPC (loaded, alive; looked at again until it is): a few
		// tries each, as a roll.
		void CheckVendors(Clock::time_point a_now)
		{
			if (!Rolls::VendorSync()) {
				return;  // dev: left pending
			}
			for (const auto id : vendors.Due()) {
				const auto theirs = vendors.Find(id);
				if (!theirs) {
					vendors.Settled(id);
					continue;
				}
				const auto actor = LoadedActor(id);
				if (!actor || actor->IsDead(false) || Spawns::CopyIdOf(actor->GetFormID()) != 0) {
					continue;
				}
				const auto ours = Rolls::ReadOurs(actor, false);
				const auto plan = NpcRoll::Decide(ours, *theirs, [](std::uint32_t) { return false; });
				if (!plan.vendor || !plan.Any()) {
					vendors.Settled(id);
					continue;
				}
				switch (vendors.Ask(id, a_now)) {
				case NpcRoll::Book::Go::kWait:
					break;
				case NpcRoll::Book::Go::kGiveUp:
					vendors.Settled(id);
					REX::INFO("NpcSync: {:08X} is still not in the vendor factions player {}'s game has it in after {} tries; left as it is", id, theirs->playerId, NpcRoll::Book::TRIES);
					break;
				case NpcRoll::Book::Go::kTry:
					meter.Count(Rolls::Apply(actor, *theirs, plan));
					++vendorsSet;
					break;
				}
			}
		}

		float WrapAngle(float a_angle)
		{
			constexpr float twoPi = std::numbers::pi_v<float> * 2.0f;
			a_angle = std::fmod(a_angle, twoPi);
			return a_angle < 0.0f ? a_angle + twoPi : a_angle;
		}

		float LerpAngle(float a_from, float a_to, float a_t)
		{
			float delta = WrapAngle(a_to - a_from);
			if (delta > std::numbers::pi_v<float>) {
				delta -= std::numbers::pi_v<float> * 2.0f;
			}
			return a_from + delta * a_t;
		}

		// Ease the mirror's delay toward what its owner's send rate needs.
		void AdjustDelay(Mirror& a_mirror)
		{
			const auto& snaps = a_mirror.snapshots;
			constexpr std::size_t GAPS = 4;
			if (snaps.size() <= GAPS) {
				return;
			}
			const auto gap = (snaps.back().received - snaps[snaps.size() - 1 - GAPS].received) / GAPS;
			const float usual = std::chrono::duration<float, std::milli>(gap <= FAST_GAP ? FAST_DELAY : SLOW_DELAY).count();
			const float target = std::clamp(std::chrono::duration<float, std::milli>(gap).count() + frameMs + DELAY_SLACK_MS, usual, MAX_DELAY_MS);
			a_mirror.delayMs += std::clamp(target - a_mirror.delayMs, -DELAY_SLEW_MS, DELAY_SLEW_MS);
		}

		std::optional<Puppets::Motion> Sample(const Mirror& a_mirror, Clock::time_point a_now)
		{
			if (a_mirror.snapshots.empty()) {
				return std::nullopt;
			}
			const auto behind = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float, std::milli>(a_mirror.delayMs));
			const auto renderTime = a_now - behind;
			const auto& snaps = a_mirror.snapshots;

			Protocol::ActorState state = snaps.back().state;
			float                motionAngle = state.heading;
			std::size_t          next = snaps.size();  // the first state the path goes on through (MotionPath.h)
			// The pitch its owner's copy aims at: blended between the two states it is drawn between, as its place and
			// heading are, so its gun sweeps up a target rather than stepping (AimPoint::BlendAim).
			auto  ownerAim = Protocol::UnpackAimPitch(state.aimPitch);
			float ownerTurn = Protocol::UnpackAimTurn(state.aimTurn);
			for (std::size_t i = 1; i < snaps.size(); ++i) {
				const auto& a = snaps[i - 1];
				const auto& b = snaps[i];
				if (b.received < renderTime) {
					continue;
				}
				const float span = std::chrono::duration<float>(b.received - a.received).count();
				const float t = span > 0.0f ? std::clamp(std::chrono::duration<float>(renderTime - a.received).count() / span, 0.0f, 1.0f) : 1.0f;
				state = b.state;
				state.x = std::lerp(a.state.x, b.state.x, t);
				state.y = std::lerp(a.state.y, b.state.y, t);
				state.z = std::lerp(a.state.z, b.state.z, t);
				state.heading = LerpAngle(a.state.heading, b.state.heading, t);
				ownerAim = AimPoint::BlendAim(Protocol::UnpackAimPitch(a.state.aimPitch), Protocol::UnpackAimPitch(b.state.aimPitch), t);
				ownerTurn = AimPoint::BlendTurn(Protocol::UnpackAimPitch(a.state.aimPitch).has_value(), Protocol::UnpackAimTurn(a.state.aimTurn), Protocol::UnpackAimTurn(b.state.aimTurn), t);
				const float dx = b.state.x - a.state.x;
				const float dy = b.state.y - a.state.y;
				if (dx * dx + dy * dy > 1.0f) {
					motionAngle = std::atan2(dx, dy);
				}
				next = i - 1;
				break;
			}
			if (a_now - snaps.back().received > STALE_AFTER) {
				state.speed = 0.0f;
			}
			// The path from the state it is on its way from, then where it is now and on through the states after (MotionPath.h):
			// the engine moves it at the time of its frame (FrameClock.h), which can be a little before this moment, and there it
			// is on its way from that state, not standing where this moment has it (as StateBuffer does for a stand-in).
			MotionPath::Path path;
			if (next < snaps.size() && snaps[next].state.cell == state.cell && snaps[next].state.worldspace == state.worldspace) {
				const auto& from = snaps[next];
				path.Add({ from.received + behind, from.state.x, from.state.y, from.state.z, from.state.heading });
			}
			const auto ahead = MotionPath::Ahead({ a_now, state.x, state.y, state.z, state.heading }, state.cell, state.worldspace, snaps, next, behind, &Snapshot::received);
			for (std::uint8_t i = 0; i < ahead.count && path.Add(ahead.points[i]); ++i) {
			}
			// Gliding (Puppets::Drive::kGlide), its velocity is its path's over two of the gaps its states come at.
			constexpr std::size_t GAPS = 4;
			const float           gap = snaps.size() > GAPS ? std::chrono::duration<float>(snaps.back().received - snaps[snaps.size() - 1 - GAPS].received).count() / GAPS : 0.0f;
			return Puppets::Motion{
				.position = { state.x, state.y, state.z },
				.heading = state.heading,
				.speed = state.speed,
				.direction = (state.flags & Protocol::kOwnDirection) ? Protocol::UnpackDirection(state.direction) : WrapAngle(motionAngle - state.heading) / (std::numbers::pi_v<float> * 2.0f),
				.moveMode = state.moveMode,
				.flags = state.flags,
				.gait = state.gait,
				.gaitRate = state.gaitRate,
				.ownerAim = ownerAim,
				.ownerTurn = ownerTurn,
				.path = path,
				.lookAhead = gap > 0.0f ? MotionDrive::LookAheadFor(gap) : 0.0f,
			};
		}

		// Whether the owner's stand-in stands beside where their game has the NPC (RemoteEdits::OwnerNear): what
		// follows its player, as a companion does. Their game saying it is somewhere far from them moves nothing here.
		bool OwnerBeside(std::uint32_t a_owner, const Protocol::ActorState& a_state)
		{
			return RemoteEdits::OwnerBeside(RemotePlayers::LastStateOf, a_owner, a_state);
		}

		// Where a reference is: its space (SpaceOf) and position.
		NpcPlace::Spot SpotOf(const RE::TESObjectREFR* a_ref)
		{
			const auto [cell, worldspace] = SpaceOf(a_ref);
			return { cell, worldspace, a_ref->data.location.x, a_ref->data.location.y, a_ref->data.location.z };
		}

		// Our copy of the NPC as NpcPlace::Decide takes it.
		NpcPlace::Ours OursOf(RE::Actor* a_actor, std::uint32_t a_id)
		{
			if (!a_actor) {
				return {};
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			return {
				.exists = true,
				.off = a_actor->IsDisabled(),
				.unusable = a_actor->IsDeleted() || a_actor->IsDead(false) || a_actor->IsPlayerRef(),
				.loaded = a_actor->Get3D() != nullptr,
				.at = SpotOf(a_actor),
				.companion = IsOurCompanion(a_actor),
				.inScene = a_actor->GetCurrentScene() != nullptr,
				.fightingUs = player && a_actor->currentCombatTarget.get().get() == player,
				.talkingToUs = a_id == talkingTo,
				.holdsUs = Dialogue::Holds(a_actor),
			};
		}

		// Moves an NPC a quest stage placed and restrained back there, when it is in another cell while the quest still needs it
		// (QuestPutBack). The marker's cell comes from the table: a marker in a cell not loaded need not name its own.
		void PutBackQuestNpcs(Clock::time_point a_now)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !WorldSync::InWorld() || GameStop::Now()) {
				return;
			}
			for (const auto& placed : PlacedNpcs()) {
				const auto id = placed.npc;
				const auto actor = SaveGuard::LookUp<RE::Actor>(id);
				if (!actor || !SaveGuard::LookUp<RE::TESObjectREFR>(placed.marker)) {
					continue;
				}
				QuestPutBack::Facts facts;
				facts.running = true;  // and not gone on (PlacedNpcs)
				facts.placed = placed.side == QuestPutBack::Side::kPlaced;
				const auto [cell, worldspace] = SpaceOf(actor);
				facts.usable = !actor->IsDeleted() && !actor->IsDisabled() && !actor->IsDead(false);
				facts.companion = IsOurCompanion(actor);
				facts.run = OwnerOf(id) != 0;
				facts.talking = id == talkingTo || Dialogue::Holds(actor) || peerTalks.Holder(id, localId, a_now).has_value();
				facts.inScene = actor->GetCurrentScene() != nullptr || PlacedScenes::Holds(id);
				facts.fighting = actor->IsInCombat();
				facts.cell = cell;
				facts.whereKnown = cell != 0 || worldspace != 0;
				facts.markerCell = placed.markerCell;
				facts.seen = actor->Get3D() != nullptr || SpaceOf(player) == std::pair{ cell, worldspace };
				for (const auto& info : RemotePlayers::List()) {
					// A friend whose place we don't know, or cannot tell, may be looking at it.
					facts.seen = facts.seen || !info.state || info.unreachable || std::pair{ info.state->cell, info.state->worldspace } == std::pair{ cell, worldspace };
				}
				if (!questPutBack.Look(id, QuestPutBack::Judge(facts), a_now)) {
					continue;
				}
				REX::INFO("NpcSync: putting {:08X} back at {:08X} in cell {:08X}: stage {} of {:08X} left it there and the quest still needs it, but it was in cell {:08X} ws {:08X} (once for each load)",
					id, placed.marker, placed.markerCell, placed.row->stage, placed.quest, cell, worldspace);
				OurActs::Note(id, OurActs::By::kNpcSync, OurActs::Act::kMoved, 0);
				ConsoleQueue::Run(std::format("{:08X}.moveto {:08X}", id, placed.marker));
				meter.Count(1);
			}
		}

		// ---- Power armor frames (FrameShare.h) ------------------------------------------------------------------

		// Our reference of a shared frame: a plugin's power armor frame by that ID, whatever its state (disabled while
		// our player wears it, or in a cell no longer loaded). Never one made here, nor an NPC.
		RE::TESObjectREFR* FrameRef(std::uint32_t a_id)
		{
			if (!Protocol::IsShareableRef(a_id)) {
				return nullptr;
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			return ref && !ref->IsDeleted() && Equipment::IsPowerArmorFrame(ref->GetObjectReference()) ? ref : nullptr;
		}

		// A power armor frame our game made at runtime, by its id here (Spawns::LocalOf turns a spawn id of ours into it),
		// whatever its state.
		RE::TESObjectREFR* MadeFrameRef(std::uint32_t a_local)
		{
			if (!Protocol::IsSpawnRef(a_local)) {
				return nullptr;
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_local);
			return ref && !ref->IsDeleted() && Equipment::IsPowerArmorFrame(ref->GetObjectReference()) ? ref : nullptr;
		}

		// An actor of ours is in this frame (a stand-in gets into a copy of its own, never a reference of our world): getting
		// in (the seat) or all the way in (ExtraPowerArmor's frame; the engine then clears the seat).
		bool FrameInUse(const RE::TESObjectREFR* a_frame)
		{
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return false;
			}
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (!actor) {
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

		// The grid of an outdoor cell of the land (FrameShare::Ours::grid). None indoors, and none for a worldspace's
		// persistent or sky cell: those hold references from all over it, and keep no spot of their own.
		std::optional<std::pair<std::int32_t, std::int32_t>> GridOf(const RE::TESObjectCELL* a_cell)
		{
			const auto world = a_cell && a_cell->IsExterior() ? a_cell->worldSpace : nullptr;
			const auto coords = world && a_cell != world->persistentCell && a_cell != world->skyCell ? a_cell->GetCoordinates() : nullptr;
			if (!coords) {
				return std::nullopt;
			}
			return std::pair{ coords->cellX, coords->cellY };
		}

		// What says a frame here is a copy of a friend's (FrameShare::Copy): the session placed it (SaveGuard's books, or
		// Spawns' copy of a frame a friend's game made), or it is the one lent to us, which the loan knows for a copy after a
		// load of a save made in it, when those books do not (FrameLoans::BorrowedCopy).
		FrameShare::Ours CopyFactsOf(const RE::TESObjectREFR* a_frame)
		{
			FrameShare::Ours ours;
			if (a_frame) {
				ours.copy = SaveGuard::Placed(a_frame) || Spawns::CopyIdOf(a_frame->GetFormID()) != 0;
				ours.borrowed = FrameLoans::BorrowedCopy(a_frame->GetFormID());
			}
			return ours;
		}

		FrameShare::Ours FrameOursOf(RE::TESObjectREFR* a_frame)
		{
			if (!a_frame) {
				return {};
			}
			auto       ours = CopyFactsOf(a_frame);
			const auto player = RE::PlayerCharacter::GetSingleton();
			ours.found = true;
			ours.created = a_frame->IsCreated();
			ours.frame = true;  // FrameRef looked
			ours.off = a_frame->IsDisabled();
			ours.loaded = a_frame->Get3D() != nullptr;
			ours.quest = a_frame->extraList && a_frame->extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
			ours.inUse = FrameInUse(a_frame);
			ours.wornHere = player && Equipment::PowerArmorFrameOf(player).get() == a_frame;
			ours.marked = WorkshopSync::IsCopyMarked(*a_frame);
			ours.holdsItems = WorkshopSync::HoldsAnything(a_frame);
			ours.lastUsed = player && player->lastUsedPowerArmor.get().get() == a_frame;
			ours.owned = a_frame->extraList && a_frame->extraList->HasType(RE::EXTRA_DATA_TYPE::kOwnership);
			ours.at = SpotOf(a_frame);
			ours.grid = GridOf(a_frame->GetParentCell());
			ours.heading = a_frame->data.angle.z;
			return ours;
		}

		// A copy an older version's workshop sync left in the save (FrameShare::Ghost), found standing by the walk: buried as
		// every frame copy of ours is (disabled, then deleted, kept out of every save meanwhile, and handed to a load that
		// comes first), so the save loses it. Tracked first, as a copy placed this run is, so SaveGuard knows it as ours.
		void ClearGhost(RE::TESObjectREFR* a_frame, const FrameShare::Ours& a_ours)
		{
			const auto base = a_frame->GetObjectReference();
			REX::INFO("NpcSync: frame {:08X} (base {:08X}) at ({:.0f},{:.0f},{:.0f}) in {:08X} is a copy an older version's workshop sync made, empty and nobody's; it goes ({} so far)", a_frame->GetFormID(),
				base ? base->GetFormID() : 0, a_ours.at.x, a_ours.at.y, a_ours.at.z, a_ours.at.cell ? a_ours.at.cell : a_ours.at.worldspace, ghostsCleared + 1);
			SaveGuard::Track(a_frame);
			RemotePlayers::Discard(a_frame->GetHandle(), Clock::now());
			++ghostsCleared;
		}

		// The frames standing in the loaded cells, found by a walk of their references now and then: furniture is in no
		// process list. Loaded and enabled only; the one our player wears, and ours in cells since unloaded, are known
		// by other means (ScanFrames). Pre-placed ones by their own ids, and the ones our game made (shared as spawns)
		// apart: the session's copies among those are told from our own by FrameOursOf.
		void WalkFrames(Clock::time_point a_now)
		{
			if (a_now < nextFrameWalk) {
				return;
			}
			nextFrameWalk = a_now + FRAME_WALK_INTERVAL;
			standingFrames.clear();
			standingMade.clear();
			const auto tes = RE::TES::GetSingleton();
			if (!tes) {
				return;
			}
			tes->ForEachReference([](RE::TESObjectREFR* a_ref) {
				const auto id = a_ref ? a_ref->GetFormID() : 0;
				const bool placed = Protocol::IsShareableRef(id);
				if ((placed || Protocol::IsSpawnRef(id)) && Equipment::IsPowerArmorFrame(a_ref->GetObjectReference()) && !a_ref->IsDeleted() && !a_ref->IsDisabled() && a_ref->Get3D()) {
					if (placed) {
						standingFrames.insert(id);
					} else if (standingMade.size() < MAX_MADE_SEEN) {
						standingMade.insert(id);
					}
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}

		// Scan's part for frames our game made: each one ours to share (FrameShare::SharesMade) goes to the server under a
		// spawn id, and counts as loaded once granted (kept); one that no longer is (worn, gone, or a stranger's left in a
		// cell since unloaded) is not, and is let go of, which ends the copies in the other games. Those shared already
		// first, then our player's own, then the ones standing about (FrameShare::Places). One that is a copy an older
		// version's workshop sync left in the save (FrameShare::Ghost) is cleared instead of shared.
		void ShareMade(std::unordered_set<std::uint32_t>& a_loaded)
		{
			std::erase_if(usedMade, [](std::uint32_t a_local) { return !MadeFrameRef(a_local); });
			std::vector<std::uint32_t> order;
			for (const auto& [id, track] : owned) {
				if (const auto local = Protocol::IsSpawnRef(id) ? Spawns::LocalOf(id) : 0; MadeFrameRef(local)) {
					order.push_back(local);
				}
			}
			order.insert(order.end(), usedMade.begin(), usedMade.end());
			order.insert(order.end(), standingMade.begin(), standingMade.end());
			std::unordered_set<std::uint32_t> seen;
			FrameShare::Places                places;
			for (const auto local : order) {
				if (!seen.insert(local).second) {
					continue;
				}
				const auto frame = MadeFrameRef(local);
				const auto ours = frame ? FrameOursOf(frame) : FrameShare::Ours{};
				const bool lent = FrameLoans::LentOut(local);
				if (frame && FrameShare::Ghost(ours, lent) && !RemotePlayers::OnItsWayOut(frame)) {
					ClearGhost(frame, ours);
					continue;
				}
				const bool share = frame && FrameShare::SharesMade(ours, hosting, usedMade.contains(local), lent) && places.Take();
				if (const auto spawn = Spawns::ShareFrame(frame, share)) {
					a_loaded.insert(spawn);
				}
			}
			madeWaiting = places.Waiting();
			if (madeWaiting > 0 && !std::exchange(madeWaitingSaid, true)) {
				REX::INFO("NpcSync: {} frames made during play are shared, as many as a game shares at once; {} more wait, and friends' games do not see them", FrameShare::MAX_MADE, madeWaiting);
			}
		}

		// Scan's part for frames: which count as loaded (kept while we run them), and which to offer to run. Our player
		// getting into or out of one takes it over from whoever runs it (FrameShare::Used), as a hit or a press takes
		// over an NPC.
		void ScanFrames(Clock::time_point a_now, std::unordered_set<std::uint32_t>& a_loaded, std::vector<Protocol::ActorClaim>& a_claims)
		{
			WalkFrames(a_now);
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto worn = player ? Equipment::PowerArmorFrameOf(player) : RE::NiPointer<RE::TESObjectREFR>{};
			const auto last = player ? player->lastUsedPowerArmor.get() : RE::NiPointer<RE::TESObjectREFR>{};
			const auto wornId = worn && !worn->IsDeleted() ? worn->GetFormID() : 0;
			const auto lastId = last && !last->IsDeleted() ? last->GetFormID() : 0;
			if (const auto used = FrameShare::Used(wornFrame, wornId, lastId); FrameRef(used)) {
				// The server is told by ParkedSuits, and grants it (kFrameUsed). The last one their save knows is no use of it now: the
				// server is told of it with the others, and says whose the frame is.
				if (wornId != wornFrame) {
					usedFrames.insert(used);
					hold.Fought(used, a_now);
					REX::INFO("NpcSync: our player {} frame {:08X} (owner {})", wornId ? "got into" : "got out of", used, OwnerOf(used));
				}
			} else if (const auto made = MadeFrameRef(used); made && !FrameShare::Copy(CopyFactsOf(made)) && usedMade.size() < MAX_MADE_SEEN) {
				// One our game made: ours, shared as a spawn wherever our world keeps it (ShareMade). Never a copy of a friend's
				// frame, the one lent to us among them: after a load of a save made in it, our player is in it, and gets out of
				// it, before the clean-up removes it.
				if (usedMade.insert(used).second || wornId != wornFrame) {
					REX::INFO("NpcSync: our player {} frame {:08X}, made in our game; it is shared as a spawn while it stands", wornId != wornFrame ? (wornId ? "got into" : "got out of") : "last used", used);
				}
			}
			wornFrame = wornId;
			// One our game made is shared as our player begins to get into it, not only once they are out: friends' games need a
			// copy of it standing there for the stand-in to climb into.
			if (const auto entered = Equipment::FrameEntered(player)) {
				const auto made = MadeFrameRef(entered->GetFormID());
				if (made && !FrameShare::Copy(CopyFactsOf(made)) && usedMade.size() < MAX_MADE_SEEN && usedMade.insert(made->GetFormID()).second) {
					REX::INFO("NpcSync: our player gets into frame {:08X}, made in our game; it is shared as a spawn until they are in", made->GetFormID());
				}
			}
			// One our game made that our player put a piece on is theirs as well, so its pieces show in friends' games
			// (FrameKit.h). Only putting on counts. Taking a piece off a stranger's frame met in the world leaves it a stranger's.
			std::vector<std::uint32_t> putIn;
			{
				std::scoped_lock l{ putInMadeLock };
				putIn.swap(putInMade);
			}
			for (const auto local : putIn) {
				const auto made = MadeFrameRef(local);
				if (made && !FrameShare::Copy(CopyFactsOf(made)) && usedMade.size() < MAX_MADE_SEEN && usedMade.insert(local).second) {
					REX::INFO("NpcSync: our player put a piece on frame {:08X}, made in our game; it is shared as a spawn while it stands", local);
				}
				// One a plugin placed: the last to use it has it, and fitting it out is a use.
				if (FrameRef(local)) {
					usedFrames.insert(local);
				}
			}
			// The suits our player used before this session, or parked at home before those were written down.
			for (const auto local : standingMade) {
				const auto made = usedMade.contains(local) || usedMade.size() >= MAX_MADE_SEEN ? nullptr : MadeFrameRef(local);
				if (made && !FrameShare::Copy(CopyFactsOf(made)) && ParkedSuits::Mine(made)) {
					usedMade.insert(local);
					REX::INFO("NpcSync: frame {:08X}, made in our game, is a suit of our player's; it is shared as a spawn while it stands", local);
				}
			}
			ShareMade(a_loaded);

			std::unordered_set<std::uint32_t> candidates = standingFrames;
			candidates.insert(usedFrames.begin(), usedFrames.end());
			for (const auto& [id, track] : owned) {
				if (FrameRef(id)) {
					candidates.insert(id);  // kept while it is still here, loaded or not
				}
			}
			for (const auto id : candidates) {
				const auto share = FrameShare::ChooseShare(FrameOursOf(FrameRef(id)));
				if (!FrameShare::Keeps(share)) {
					continue;
				}
				a_loaded.insert(id);
				const auto owner = OwnerOf(id);
				if (owner == localId || !FrameShare::Offers(share, hosting, usedFrames.contains(id)) || !PauseHandOff::Offers(stoppedFor)) {
					continue;
				}
				if (const auto reason = claimBook.Offer(id, owner, localId, false, WorldSync::MayClaim(id), a_now)) {
					a_claims.push_back({ id, *reason, false });
				}
			}
		}

		// The state of a frame we run, when one is due (FrameShare::Due): where it stands, nothing of movement. A pre-placed
		// one by its own id; one our game made under the spawn id it is shared as.
		std::optional<Protocol::ActorState> FrameState(std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto placed = FrameRef(a_id);
			const auto made = placed ? nullptr : MadeFrameRef(Protocol::IsSpawnRef(a_id) ? Spawns::LocalOf(a_id) : 0);
			const auto frame = placed ? placed : made;
			if (!frame) {
				return std::nullopt;
			}
			const auto ours = FrameOursOf(frame);
			if (made ? !FrameShare::SharesMade(ours, hosting, usedMade.contains(made->GetFormID()), FrameLoans::LentOut(made->GetFormID())) : !FrameShare::Keeps(FrameShare::ChooseShare(ours))) {
				return std::nullopt;
			}
			// One of ours given back, waiting to be moved to where its borrower got out of it (until that spot is in our
			// sight): that spot, where every other game has it already. Where it still stands here would move their copies
			// back there, the stale second suit of the 0.10.0 rc soak.
			const auto waiting = made ? FrameLoans::MoveWaiting(made->GetFormID()) : std::nullopt;
			const auto at = waiting ? waiting->first : ours.at;
			const auto heading = waiting ? waiting->second : ours.heading;
			const auto sent = sentFrames.find(a_id);
			const bool moved = FrameShare::Moved(sent != sentFrames.end(), sent != sentFrames.end() ? sent->second.at : RemoteEdits::Spot{}, sent != sentFrames.end() ? sent->second.heading : 0.0f, at, heading);
			if (!FrameShare::Due(moved, sent != sentFrames.end() ? a_now - sent->second.sentAt : Clock::duration{})) {
				return std::nullopt;
			}
			Protocol::ActorState state;
			state.refId = a_id;
			state.cell = at.cell;
			state.worldspace = at.worldspace;
			state.x = at.x;
			state.y = at.y;
			state.z = at.z;
			state.heading = heading;
			if (!state.IsFinite()) {
				return std::nullopt;  // not sent, as an NPC's state that is no number is not (SendOwnedStates)
			}
			sentFrames[a_id] = { at, heading, a_now };
			++frameStates;
			return state;
		}

		// Whether a spot is in the area our engine draws around our player: our interior, or outside within the cells
		// it attaches around ours (StandInRange::Visible). Not during a loading screen, when nothing is.
		bool InView(const RemoteEdits::Spot& a_spot, const RE::PlayerCharacter* a_player)
		{
			const auto cell = a_player ? a_player->GetParentCell() : nullptr;
			if (!cell || Hud::LoadingScreenUp()) {
				return false;
			}
			if (cell->IsInterior()) {
				return a_spot.cell == cell->GetFormID();
			}
			return a_spot.cell == 0 && cell->worldSpace && a_spot.worldspace == cell->worldSpace->GetFormID() &&
			       StandInRange::Visible(a_spot.x, a_spot.y, a_player->data.location.x, a_player->data.location.y, RemotePlayers::GridsToLoad());
		}

		// A reference of a plugin's standing loaded in the cell outdoors that a_at is in (FrameShare::CellIndex, a_at's
		// worldspace), to move a frame onto first as it is brought there: the console's moveto puts what it moves in the cell
		// of the reference it moves it to, and setpos then moves it within that cell. Moved onto our player as it always was,
		// a frame brought to a spot in another cell than theirs stayed in our player's cell (the 0.10.0 rc soak), drawn
		// there but unloaded, and shared no more, once that cell was. 0: our player is in that cell (or the spot is indoors,
		// in our player's interior: InView); our player is moved onto then. None: no such reference is loaded there.
		// A plugin's reference first; else one our game made that stays put where it stands (a workshop build, a container,
		// a door, a light: by its base's kind), never a dropped item, projectile, explosion, hazard or another frame, which may
		// be gone before the deferred moveto runs.
		std::optional<std::uint32_t> AnchorFor(const RemoteEdits::Spot& a_at, std::uint32_t a_moved)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto tes = RE::TES::GetSingleton();
			if (!player || !tes || a_at.cell != 0) {
				return 0;
			}
			const auto x = FrameShare::CellIndex(a_at.x);
			const auto y = FrameShare::CellIndex(a_at.y);
			const auto spotsCell = [&](const RE::TESObjectCELL* a_cell) {
				const auto grid = GridOf(a_cell);
				return grid && grid->first == x && grid->second == y && a_cell->worldSpace->GetFormID() == a_at.worldspace;
			};
			if (spotsCell(player->GetParentCell())) {
				return 0;
			}
			const auto staysPut = [](const RE::TESObjectREFR* a_ref) {
				const auto base = a_ref->GetObjectReference();
				if (!base || Equipment::IsPowerArmorFrame(base)) {
					return false;
				}
				switch (base->GetFormType()) {
				case RE::ENUM_FORM_ID::kSTAT:
				case RE::ENUM_FORM_ID::kSCOL:
				case RE::ENUM_FORM_ID::kMSTT:
				case RE::ENUM_FORM_ID::kFURN:
				case RE::ENUM_FORM_ID::kCONT:
				case RE::ENUM_FORM_ID::kACTI:
				case RE::ENUM_FORM_ID::kTACT:
				case RE::ENUM_FORM_ID::kDOOR:
				case RE::ENUM_FORM_ID::kLIGH:
				case RE::ENUM_FORM_ID::kTREE:
				case RE::ENUM_FORM_ID::kFLOR:
					return true;
				default:
					return false;
				}
			};
			std::uint32_t anchor = 0;
			std::uint32_t made = 0;  // the first of ours that stays put, if no plugin's is found
			tes->ForEachReferenceInRange(RE::NiPoint3{ a_at.x, a_at.y, a_at.z }, FrameShare::CELL_SIZE, [&](RE::TESObjectREFR* a_ref) {
				const auto id = a_ref ? a_ref->GetFormID() : 0;
				if (anchor != 0) {
					return RE::BSContainer::ForEachResult::kStop;  // the walk goes on through the other cells after a stop
				}
				if (id == 0 || id == a_moved || a_ref->IsDeleted() || a_ref->IsDisabled() || a_ref->As<RE::Actor>() || !spotsCell(a_ref->GetParentCell())) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				if (Protocol::IsShareableRef(id)) {
					anchor = id;
					return RE::BSContainer::ForEachResult::kStop;
				}
				if (made == 0 && staysPut(a_ref)) {
					made = id;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			if (anchor != 0) {
				return anchor;
			}
			return made != 0 ? std::optional<std::uint32_t>{ made } : std::nullopt;
		}

		// A frame (a_id) moved through the console to a_at, facing a_heading, upright: onto a_anchor, a reference in the cell
		// that spot is in (AnchorFor), or onto our player (0), then put on the spot.
		void BringFrame(std::uint32_t a_id, const RemoteEdits::Spot& a_at, float a_heading, std::uint32_t a_anchor)
		{
			ConsoleQueue::Run(a_anchor ? std::format("{:08X}.moveto {:08X}", a_id, a_anchor) : std::format("{:08X}.moveto player", a_id));
			ConsoleQueue::Run(std::format("{:08X}.setpos x {:.0f}", a_id, a_at.x));
			ConsoleQueue::Run(std::format("{:08X}.setpos y {:.0f}", a_id, a_at.y));
			ConsoleQueue::Run(std::format("{:08X}.setpos z {:.0f}", a_id, a_at.z));
			// moveto turns it as what it is moved onto is (our player's look up or down too): stood up again, as the owner's is.
			ConsoleQueue::Run(std::format("{:08X}.setangle x 0", a_id));
			ConsoleQueue::Run(std::format("{:08X}.setangle y 0", a_id));
			ConsoleQueue::Run(std::format("{:08X}.setangle z {:.1f}", a_id, a_heading * 180.0f / std::numbers::pi_v<float>));
			meter.Count(7);
		}

		// The cell a reference is kept in (0: none), for the log.
		std::uint32_t CellIdOf(const RE::TESObjectREFR* a_ref)
		{
			const auto cell = a_ref ? a_ref->GetParentCell() : nullptr;
			return cell ? cell->GetFormID() : 0;
		}

		// Moves a power armor frame in place as the engine moves a reference, not by writing its data.location and data.angle.
		// TESObjectREFR::SetLocationOnReference (+513DB0, ID 2201138) first keeps the reference's starting position (+4FFBF0,
		// which keeps it for power armor furniture among others), then sets the position, marks the reference moved for the save
		// (its vfunc +0x68 with 2: AddChange(kMove)) and moves a persistent reference in its worldspace's location grid (+576360
		// out, +576150 back in). SetAngleOnReference (+513AC0, ID 2201134) does the same for the angle: +4FFBF0, the angle,
		// AddChange(kMove). Then its 3D and physics with it, as MovedObjects::Place and WorkshopSync's moves do. Written
		// directly, nothing marked the move for the save, kept the starting position, or moved a persistent frame in the grid.
		void PlaceFrame(RE::TESObjectREFR* a_frame, const RE::NiPoint3& a_position, float a_heading)
		{
			a_frame->SetLocationOnReference(a_position);
			a_frame->SetAngleOnReference({ 0.0f, 0.0f, a_heading });
			a_frame->Update3DPosition(true);
		}

		// Our copy of the NPC as one of its owner's states finds it: what RetryBudget::Plan decides the fix-ups on.
		// The owner's copy stands near us outdoors, but ours is somewhere else: in a cell we have not loaded (a
		// companion that walked here with its player from across the map, say), or loaded in an interior or another
		// world its own quest left it in (the host finished Concord, so its Preston stands in Sanctuary; ours still
		// waits in the museum). Ours is then moved to where theirs is (BringIn) and mirrored from there; left where it
		// was, UpdateMirrors would only hand it to its own AI, and the friend's Preston would never appear here.
		// NpcPlace::Decide says when (never out of a cell our player is in with it, nor one busy with us).
		RetryBudget::Copy CopyFor(const Protocol::ActorState& a_state, std::uint32_t a_owner)
		{
			const auto actor = Protocol::IsShareableRef(a_state.refId) ? SaveGuard::LookUp<RE::Actor>(a_state.refId) : nullptr;
			if (!actor) {
				return {};
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto ours = OursOf(actor, a_state.refId);
			const auto why = NpcPlace::Decide(RemoteEdits::SpotOf(a_state), ours, player && player->GetParentCell() ? SpotOf(player) : NpcPlace::Spot{}, OwnerBeside(a_owner, a_state));
			auto       copy = NpcPlace::CopyOf(ours, why);
			// A character of our own story stays as our story has it: a companion or quest character a friend's
			// story has brought in, ours has not yet. It is never switched on here.
			if (copy.off && !copy.unusable && !RemoteEdits::MaySwitchOn(Story::Shared(), WorldSync::DescribeStory(actor))) {
				copy.unusable = true;
				if (keptOff.insert(a_state.refId).second) {
					OurActs::Note(a_state.refId, OurActs::By::kNpcSync, OurActs::Act::kKeptOff, a_owner);
					++keptOffStory;
					REX::INFO("NpcSync: leaving {:08X} off: its owner's copy runs, but it is a character of our own story", a_state.refId);
				}
			}
			// One whose owner's stand-in is not beside it is not moved: a companion walks with its player, and their
			// game saying some NPC stands next to us is otherwise only their word for it.
			if (why == NpcPlace::Why::kOwnerAway) {
				if (notBrought.insert(a_state.refId).second) {
					++notBroughtOwnerFar;
					REX::INFO("NpcSync: not bringing {:08X} in: player {}'s stand-in is not beside where their game has it", a_state.refId, a_owner);
				}
			}
			// One kept here while its owner's game has it beside us is one the friend doesn't see here, and nothing else
			// says why: said once while it stays so.
			if (why == NpcPlace::Why::kBusy) {
				if (keptBusy.insert(a_state.refId).second) {
					++notBroughtBusy;
					REX::INFO("NpcSync: not bringing {:08X} in: {} (ours {}loaded, cell {:08X} ws {:08X})", a_state.refId, NpcPlace::BusyWhy(ours), ours.loaded ? "" : "not ",
						ours.at.cell, ours.at.worldspace);
				}
			} else {
				keptBusy.erase(a_state.refId);
			}
			// A stage that puts it elsewhere is done in one game and still to come in the other: the copy at the stage's marker is
			// the right one, so ours is neither pulled from there nor put there ahead of our own script (QuestPutBack::KeepsApart).
			if (copy.movable) {
				const auto placements = PlacedNpcs();
				const auto it = std::ranges::find(placements, a_state.refId, &Placed::npc);
				if (it != placements.end() && QuestPutBack::KeepsApart(it->side, a_state.cell, it->markerCell)) {
					copy.movable = false;
					if (keptApart.insert(a_state.refId).second) {
						REX::INFO("NpcSync: not bringing {:08X} in to where player {}'s game has it (cell {:08X} ws {:08X}): stage {} of {:08X} puts it in cell {:08X}, and that stage {}",
							a_state.refId, a_owner, a_state.cell, a_state.worldspace, it->row->stage, it->quest, it->markerCell,
							it->side == QuestPutBack::Side::kPlaced ? "is done here" : "still waits here");
					}
				} else {
					keptApart.erase(a_state.refId);
				}
			}
			if (copy.movable) {
				notBrought.erase(a_state.refId);
			}
			return copy;
		}

		// Moves our copy to where the owner's stands (RetryBudget::Plan said to).
		void BringIn(const Protocol::ActorState& a_state, RetryBudget::Verdict a_verdict)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_state.refId);
			if (!actor) {
				return;
			}
			const RE::NiPoint3 at{ a_state.x, a_state.y, a_state.z };
			const auto         ours = SpaceOf(actor);
			++broughtIn;
			if (a_verdict == RetryBudget::Verdict::kLast) {
				REX::INFO("NpcSync: bringing {:08X} in for the last time; after {} tries it stays where it is here", a_state.refId, RetryBudget::TRIES);
			} else if (a_verdict == RetryBudget::Verdict::kFirst) {
				REX::INFO("NpcSync: bringing {:08X} in to ({:.0f},{:.0f},{:.0f}) where its owner's copy is; ours was {} (cell {:08X} ws {:08X})", a_state.refId, at.x, at.y, at.z,
					actor->Get3D() ? "loaded elsewhere" : "in an unloaded cell", ours.first, ours.second);
			}
			OurActs::Note(a_state.refId, OurActs::By::kNpcSync, OurActs::Act::kMoved, OwnerOf(a_state.refId));
			ConsoleQueue::Run(std::format("{:08X}.moveto player", a_state.refId));
			ConsoleQueue::Run(std::format("{:08X}.setpos x {:.0f}", a_state.refId, at.x));
			ConsoleQueue::Run(std::format("{:08X}.setpos y {:.0f}", a_state.refId, at.y));
			ConsoleQueue::Run(std::format("{:08X}.setpos z {:.0f}", a_state.refId, at.z));
			meter.Count(4);
		}

		// The owner's game switched the NPC on (a script enabled it: the mole rats that burrow up at Red
		// Rocket, an ambush), ours is still off: it is switched on here too, through the console's enable
		// like the kills, else the friend fights something we never see. It is mirrored once it loads.
		// One an enable parent switches (Salem's mirelurks, which Gun Run's stage 30 turns on) is switched on through
		// the parent at the top of its chain: the engine ignores an enable of the NPC itself (EnableChain.h).
		// RetryBudget::Plan said to (never the player, the dead or a deleted one).
		void SwitchOn(const Protocol::ActorState& a_state, RetryBudget::Verdict a_verdict)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_state.refId);
			if (!actor) {
				return;
			}
			++switchedOn;
			const auto plan = EnableParents::SwitchOn(actor, Story::Shared());
			if (plan.verdict == EnableChain::Verdict::kParent) {
				++switchedOnParents;
			}
			if (a_verdict == RetryBudget::Verdict::kFirst) {
				REX::INFO("NpcSync: {:08X} is off here but its owner's copy is running; result: {}", a_state.refId, EnableParents::Describe(plan));
			} else if (a_verdict == RetryBudget::Verdict::kLast) {
				REX::INFO("NpcSync: {:08X} is off here, last try of {} to switch it on (result: {}); tried again every {} s while its owner's copy runs", a_state.refId,
					RetryBudget::TRIES, EnableParents::Describe(plan), std::chrono::duration_cast<std::chrono::seconds>(RetryBudget::ROUND_GAP).count());
			} else if (a_verdict == RetryBudget::Verdict::kRound && EnableChain::SwitchesOn(plan)) {
				// A later round said only when it does something: what refused it before (a child not loaded yet) changed.
				REX::INFO("NpcSync: {:08X} is still off here while its owner's copy runs; tried again: {}", a_state.refId, EnableParents::Describe(plan));
			}
			if (EnableChain::SwitchesOn(plan)) {
				OurActs::Note(actor->GetFormID(), OurActs::By::kNpcSync, OurActs::Act::kEnabled, OwnerOf(a_state.refId));
				meter.Count(1);
			}
		}

		// Whether a hand-off that came back from a player unclaimed is no strike against them (HandOffClaim::Book::Ours):
		// their status names a menu that stops their game now, or their game is loading (their notice): it claims nothing
		// meanwhile. Or they are gone. A load a game from before 0.33.0 makes is not told apart from a game that runs: the
		// two strikes are for that.
		bool ClaimExcused(std::uint32_t a_player)
		{
			for (const auto& info : RemotePlayers::List()) {
				if (info.id == a_player) {
					return PauseHandOff::Stopped(info.menu, info.loading);
				}
			}
			return true;
		}

		// Whether the owner's game is stopped (PauseHandOff::Stopped): their status names a menu that stops it, or it is
		// loading (their notice, LoadingNotice.h). Their world stands still.
		bool OwnerStopped(std::uint32_t a_owner)
		{
			for (const auto& info : RemotePlayers::List()) {
				if (info.id == a_owner) {
					return PauseHandOff::Stopped(info.menu, info.loading);
				}
			}
			return false;
		}

		// What stops the owner's game, for the logs: "loading (a load door)", "stopped by a menu", or "running".
		std::string HowStopped(std::uint32_t a_owner)
		{
			for (const auto& info : RemotePlayers::List()) {
				if (info.id == a_owner) {
					return info.loading                    ? std::format("loading ({})", LoadingNotice::KindName(info.loadingKind))
					       : PauseHandOff::Stopped(info.menu) ? std::string{ "stopped by a menu" }
														   : std::string{ "running" };
				}
			}
			return "gone";
		}

		// Each friend's menu as their status names it, whether their game is loading (their notice), and when their latest
		// status came, read once a frame for every copy gone silent (RemotePlayers::List copies the list).
		struct OwnerMenu
		{
			std::uint32_t     id = 0;
			bool              stopped = false;  // the menu or a load stops their game (PauseHandOff::Stopped)
			bool              loading = false;  // their game is loading: no status comes meanwhile, and the notice runs out at LoadingNotice::LIMIT
			Clock::time_point statusAt{};
		};

		std::vector<OwnerMenu> OwnerMenus()
		{
			std::vector<OwnerMenu> menus;
			for (const auto& info : RemotePlayers::List()) {
				menus.push_back({ info.id, PauseHandOff::Stopped(info.menu, info.loading), info.loading, info.statusAt });
			}
			return menus;
		}

		// Whether a copy is in a fight here (NpcPlace::WhileSilent's a_inFight): our player hit it lately (NpcHold), it
		// fights our player, or the engine has it in combat (a puppet's AI is off, but the combat it was in stands).
		bool InFight(RE::Actor* a_actor, std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return hold.FoughtLately(a_id, a_now) || (player && a_actor->currentCombatTarget.get().get() == player) || a_actor->IsInCombat();
		}

		// The copy is held still (NpcPlace::Silent::kHold) this frame: since when, counted and logged the first few times.
		void NoteHold(std::uint32_t a_id, std::uint32_t a_owner, Mirror& a_mirror, Clock::time_point a_now)
		{
			if (a_mirror.heldAt) {
				return;
			}
			a_mirror.heldAt = a_now;
			a_mirror.heldFor = HowStopped(a_owner);
			++holds;
			// A load's holds are counted and logged on their own too: a few doors would otherwise go unlogged after the menus.
			const bool forLoad = a_mirror.heldFor.starts_with("loading");
			holdsForLoad += forLoad;
			if (MoveSync::Loggable(holds) || (forLoad && MoveSync::Loggable(holdsForLoad))) {
				REX::INFO("NpcSync: {:08X} is held still: player {}'s copy is silent and their game {} ({} holds so far, {} for a load)", a_id, a_owner, a_mirror.heldFor, holds,
					holdsForLoad);
			}
		}

		// The hold ended: their states came back (a_ranOut false), or it ran out, their statuses stopped or a fight began here,
		// and the copy is let go to its own AI after all.
		void EndHold(std::uint32_t a_id, std::uint32_t a_owner, Mirror& a_mirror, Clock::time_point a_now, bool a_ranOut)
		{
			const float held = std::chrono::duration<float>(a_now - *a_mirror.heldAt).count();
			a_mirror.heldAt.reset();
			a_mirror.stoppedSeenAt.reset();
			holdMax = (std::max)(holdMax, held);
			holdsRanOut += a_ranOut;
			const bool forLoad = a_mirror.heldFor.starts_with("loading");
			if (MoveSync::Loggable(holds) || (forLoad && MoveSync::Loggable(holdsForLoad))) {
				REX::INFO("NpcSync: {:08X} was held still {:.1f} s while player {}'s game was {}; {} (the longest hold {:.1f} s, {} ran out)",
					a_id, held, a_owner, a_mirror.heldFor, a_ranOut ? "let go to its own AI after all" : "mirrored again", holdMax, holdsRanOut);
			}
			a_mirror.heldFor.clear();
		}

		// A mirrored copy let go to its own AI (UpdateMirrors): why, counted and logged the first few times and every 50th.
		// Which reason keeps coming back, and whether the owner's game was stopped by a menu or loading meanwhile, says what the
		// copies' own walks and the jumps after them (NoteSnapBack) are from: `net status`, fallbackWhy=, fallbacksPaused=.
		void NoteFallback(std::uint32_t a_id, std::uint32_t a_owner, const RE::Actor* a_actor, const Snapshot* a_latest, NpcPlace::Lost a_lost, Clock::time_point a_now)
		{
			++localFallbacks;
			++fallbackWhy[std::to_underlying(a_lost)];
			const bool stopped = OwnerStopped(a_owner);
			fallbacksPaused += stopped;
			if (!MoveSync::Loggable(localFallbacks)) {
				return;
			}
			const float age = a_latest ? std::chrono::duration<float>(a_now - a_latest->received).count() : 0.0f;
			const float distance = a_latest ? a_actor->data.location.GetDistance({ a_latest->state.x, a_latest->state.y, a_latest->state.z }) : 0.0f;
			REX::INFO("NpcSync: {:08X} runs its own AI here for now: player {}'s copy is {} (last state {:.1f} s ago, {:.0f} units from ours{}; {} fallbacks so far)", a_id, a_owner,
				NpcPlace::LostName(a_lost), age, distance, stopped ? std::format(", their game {}", HowStopped(a_owner)) : std::string{}, localFallbacks);
		}

		// The copy is mirrored again after a spell on its own AI: how far its owner's state now puts it from where its own
		// walk left it (the jump a player sees), counted when a body's length or more, and the longest kept.
		void NoteSnapBack(std::uint32_t a_id, std::uint32_t a_owner, const RE::Actor* a_actor, const Protocol::ActorState& a_state, Clock::duration a_fallenBackFor)
		{
			const float distance = a_actor->data.location.GetDistance({ a_state.x, a_state.y, a_state.z });
			if (!(distance >= SNAP_BACK)) {
				return;
			}
			++snapBacks;
			snapBackMax = (std::max)(snapBackMax, distance);
			if (MoveSync::Loggable(snapBacks)) {
				REX::INFO("NpcSync: {:08X} is mirrored again after {:.1f} s on its own AI; player {}'s state puts it {:.0f} units from where its own walk left it ({} jumps so far, the longest {:.0f})",
					a_id, std::chrono::duration<float>(a_fallenBackFor).count(), a_owner, distance, snapBacks, snapBackMax);
			}
		}

		void UpdateMirrors(Clock::time_point a_now)
		{
			std::optional<std::vector<OwnerMenu>> ownerMenus;  // read once, for the first copy gone silent
			const bool loading = Hud::LoadingScreenUp();
			const auto played = seatPlayed.Advance(a_now, loading || GamePaused());
			for (auto it = mirrors.begin(); it != mirrors.end();) {
				const auto id = it->first;
				auto&      mirror = it->second;
				const auto owner = OwnerOf(id);
				const auto actor = LoadedActor(id);
				// A loading screen (a door, a fast travel): one we seated gets up while its cell is still there, as a stand-in does
				// (RemotePlayers). Its owner's still sitting, it sits down again once it is loaded.
				if (loading && actor && mirror.seat.held && mirror.registered == actor) {
					LeaveSeat(id, owner, actor, mirror);
				}
				// Let go by the server (owner 0) while in its frame copy: held there as a silent one is (below), since the server
				// lets go of one that died in its runner's game just before its death comes (ApplyOwners). Its death then leaves the
				// body in the suit; else the hold runs out (its owner left, or it unloaded there) and it is taken out.
				if (owner == 0 && actor && !actor->IsDead(false) && mirror.registered == actor && !mirror.snapshots.empty() &&
					MirrorFrames::HoldWhileSilent(MirrorFrames::InCopy(actor), a_now - mirror.snapshots.back().received)) {
					MirrorFrames::Held(actor, a_now - mirror.snapshots.back().received);
					if (auto motion = Sample(mirror, a_now)) {
						Puppets::SetTarget(actor, *motion);
					}
					++it;
					continue;
				}
				// One lying down for its runner's (CopyDown) is dead to the engine and mirrored all the same.
				if (owner == 0 || owner == localId || !actor || !CopyDown::KeepsMirror(actor->IsDead(false), Puppets::IsNpcDown(actor))) {
					// Its runner changed (ours now, or nobody's): one lying down for its runner's stays down (CopyDown::AtLetGo).
					const bool runnerChanged = owner == 0 || owner == localId;
					StopMirroring(id, mirror,
						!actor                                                   ? "unloaded here"
						: actor->IsDead(false) && !Puppets::IsNpcDown(actor)     ? "dead here"
						: owner == 0                                             ? "its owner is gone"
						: owner == localId                                       ? "ours to run now"
																				 : "dead here",
						runnerChanged);
					if (actor && actor->IsDead(false) && !Puppets::IsNpcDown(actor) && !seatCopies.SeatOf(id)) {
						seatCopies.Forget(id);  // it was to get up yet
					}
					it = mirrors.erase(it);
					continue;
				}
				// We're talking to it, or it is in the scene we're in: our own copy talks to us (dialogue and scenes are
				// each game's own), so it runs its own AI here until they end. Our own companion follows us here (two
				// players can have the same companion). Whoever runs it elsewhere (NpcPlace::StaysWithUs).
				if (NpcPlace::StaysWithUs({ .companion = IsOurCompanion(actor), .talkingToUs = id == talkingTo, .holdsUs = Dialogue::Holds(actor) })) {
					StopMirroring(id, mirror);
					++it;
					continue;
				}
				// The owner's copy is somewhere else (e.g. a companion that followed its player through
				// a door), far away, or hasn't been heard from: ours runs its own AI meanwhile. (Theirs
				// outdoors next to us while ours is elsewhere is BringIn's case, from ApplyStates.)
				const auto* latest = mirror.snapshots.empty() ? nullptr : &mirror.snapshots.back();
				// Outdoors in the same world, the owner's copy went far (a companion ran after its player, or
				// was moved): ours is brought over and mirrored from there, instead of being left behind; as
				// long as that is beside its owner's stand-in (OwnerBeside), else ours runs its own AI here. That
				// goes for any NPC their game runs, not only companions: a settler their game moved far from them
				// stays here until they are beside it.
				if (latest && a_now - latest->received <= LOST_AFTER && latest->state.cell == 0 && SpaceOf(actor) == std::pair{ 0u, latest->state.worldspace } &&
					actor->data.location.GetDistance({ latest->state.x, latest->state.y, latest->state.z }) > MAX_FOLLOW_DISTANCE) {
					if (OwnerBeside(owner, latest->state)) {
						actor->SetPosition({ latest->state.x, latest->state.y, latest->state.z }, true);
						++broughtOver;
						notBroughtOver.erase(id);
					} else if (notBroughtOver.insert(id).second) {
						++notBroughtOverOwnerFar;
						REX::INFO("NpcSync: not bringing {:08X} over: player {}'s stand-in is not beside where their game has it", id, owner);
					}
				}
				const auto lost = !latest ? NpcPlace::Lost::kSilent : NpcPlace::LostWhy(SpotOf(actor), RemoteEdits::SpotOf(latest->state), a_now - latest->received);
				if (lost != NpcPlace::Lost::kNo) {
					// Silent because their game is stopped by a menu or loading (their notice): a mirrored copy is held still at their
					// last state (Sample gives it with no speed past STALE_AFTER) rather than let go, out of a fight, for as long as
					// the menu stays open or until the load ends or its notice runs out (NpcPlace::WhileSilent). Those a friend's game
					// can take on are handed over by theirs meanwhile
					// (PauseHandOff), which ends the mirror (ApplyOwners).
					if (lost == NpcPlace::Lost::kSilent && latest && mirror.registered == actor) {
						if (!ownerMenus) {
							ownerMenus = OwnerMenus();
						}
						// Held and their game no longer stopped (the menu closed, or they are back from the load): its states are on
						// their way (the status, or the player state that ends the load, can land first), so it stays held for
						// NpcPlace::RESUME_GRACE after their game was last seen stopped.
						const auto menu = std::ranges::find(*ownerMenus, owner, &OwnerMenu::id);
						const bool ownerStopped = menu != ownerMenus->end() && menu->stopped;
						// Held while their statuses keep coming, however long the menu stays open (NpcPlace::STATUS_STALE). A loading
						// game sends none: its hold is bounded by its notice instead (LoadingNotice::LIMIT, RemotePlayers' loading).
						const auto statusAge = menu == ownerMenus->end() ? Clock::duration::max() : menu->loading ? Clock::duration::zero() : a_now - menu->statusAt;
						std::optional<Clock::duration> sinceStopped;
						if (mirror.heldAt && mirror.stoppedSeenAt) {
							sinceStopped = a_now - *mirror.stoppedSeenAt;
						}
						if (NpcPlace::WhileSilent(ownerStopped, sinceStopped, InFight(actor, id, a_now), statusAge) == NpcPlace::Silent::kHold) {
							NoteHold(id, owner, mirror, a_now);
							if (ownerStopped) {
								mirror.stoppedSeenAt = a_now;
							}
							// The pace its owner's game runs it at (their Jet, their console's multiplier): its legs are stepped by it.
							if (auto motion = Sample(mirror, a_now)) {
								motion->rate = RealTime::WorldRate(owner);
								Puppets::SetTarget(actor, *motion);
							}
							++it;
							continue;
						}
						// In a frame copy here (MirrorFrames): held there, still mirrored, for a while of silence whatever else goes
						// on: its death in its owner's game, said a moment after its states stop, leaves the body in its suit here
						// as there. Let go now, it would be taken out (or, once its own AI ran it, never: the exit is a mirror's).
						if (const auto silentFor = a_now - latest->received; MirrorFrames::HoldWhileSilent(MirrorFrames::InCopy(actor), silentFor)) {
							if (mirror.heldAt) {
								EndHold(id, owner, mirror, a_now, true);  // a menu's hold over (a fight began): this one goes on
							}
							MirrorFrames::Held(actor, silentFor);
							if (auto motion = Sample(mirror, a_now)) {
								motion->rate = RealTime::WorldRate(owner);
								Puppets::SetTarget(actor, *motion);
							}
							++it;
							continue;
						}
					}
					if (mirror.heldAt) {
						EndHold(id, owner, mirror, a_now, true);
					}
					// Mirrored until now, or never yet (lostNoted): counted and logged once a spell, and the jump when it is
					// mirrored is measured from here (NoteSnapBack).
					if (mirror.registered || !mirror.lostNoted) {
						NoteFallback(id, owner, actor, latest, lost, a_now);
						mirror.fellBackAt = a_now;
					}
					mirror.lostNoted = true;
					StopMirroring(id, mirror,
						lost == NpcPlace::Lost::kSilent      ? "its owner's copy is silent"
						: lost == NpcPlace::Lost::kElsewhere ? "its owner's copy is elsewhere"
															 : "its owner's copy is far");
					++it;
					continue;
				}
				if (mirror.heldAt) {
					EndHold(id, owner, mirror, a_now, false);  // their states are back: it walks on from where it stood
				}
				if (mirror.registered != actor) {
					// A few a frame (after a pause menu, every copy at a busy settlement is taken over at once): the rest
					// keep their snapshots and are taken over in the next frames.
					if (!meter.TryRegister()) {
						++it;
						continue;
					}
					// Let go of for a save only, it never acted: a puppet since before it, so no grace starts (PlayerHits::SavedPuppets).
					const auto puppetSince = savedPuppets.Again(id, owner, a_now);
					StopMirroring(id, mirror);
					if (mirror.fellBackAt) {
						NoteSnapBack(id, owner, actor, latest->state, a_now - *mirror.fellBackAt);
						mirror.fellBackAt.reset();
					}
					Puppets::Register(actor, Puppets::Kind::kNpc);
					mirror.registered = actor;
					mirror.registeredId = actor->GetFormID();
					mirror.registeredAt = puppetSince.value_or(a_now);
					mirror.lostNoted = false;
					RenewSeat(id, owner);
					if (const auto work = modWork.find(id); work != modWork.end()) {
						work->second.Again();  // its mods are looked at afresh (ApplyActorMods): loaded anew, it may be as a save had it
					}
					if (const auto gear = knownGear.find(id); gear != knownGear.end()) {
						meter.Count(WearOrLater(actor, id, gear->second));
						++gearApplied;
						if (const auto frame = knownFrame.find(id); frame != knownFrame.end() && frame->second != 0) {
							MirrorFrames::Want(actor, frame->second, gear->second);
						}
					}
					rolls.Check(id);  // is it their roll? (CheckRolls, within the second)
				}
				AdjustDelay(mirror);
				// Down in its runner's game: ours lies down with it, and gets up with it.
				if (mirror.seat.held && latest->state.life == Protocol::ActorLife::kDown) {
					LeaveSeat(id, owner, actor, mirror);  // out of its chair first
				}
				MirrorDown(id, actor, owner, latest);
				if (!loading) {
					StepSeat(id, owner, actor, mirror, latest->state, a_now, played);
				}
				// The pace its owner's game runs it at (their Jet, their console's multiplier): its legs are stepped by it.
				if (auto motion = Sample(mirror, a_now)) {
					motion->rate = RealTime::WorldRate(owner);
					Puppets::SetTarget(actor, *motion);
				}
				++it;
			}
		}

		// A copy taken over mid-fight (TakeoverFight.h): its fight started at once, and its health regen held every frame until
		// the engine has it in combat. By the NPC's session id, since when.
		std::unordered_map<std::uint32_t, Clock::time_point> regenHolds;
		std::uint32_t takeoverFights = 0;  // copies taken over mid-fight whose fight we started (+C46B90)
		std::uint32_t regenHeld = 0, regenJoined = 0, regenRanOut = 0;  // regen holds begun / ended as its AI joined the fight / ran out

		// What the mirror says of its fight, read before the takeover lets it go (StopMirroring).
		TakeoverFight::Facts FightAtTakeover(std::uint32_t a_id, Clock::time_point a_now)
		{
			TakeoverFight::Facts facts;
			const auto it = mirrors.find(a_id);
			if (it == mirrors.end() || !it->second.registered || LoadedActor(a_id) != it->second.registered) {
				return facts;
			}
			const auto actor = it->second.registered;
			facts.mirrored = true;
			facts.dead = actor->IsDead(false);
			facts.weaponDrawn = !it->second.snapshots.empty() && (it->second.snapshots.back().state.flags & Protocol::kWeaponDrawn) != 0;
			facts.foughtByUs = hold.FoughtLately(a_id, a_now);
			return facts;
		}

		// The takeover of a copy in a fight (TakeoverFight.h), once its own AI runs (after StopMirroring): its fight started the way
		// Papyrus's Actor.StartCombat does (CombatReactions::StartCombat, which leaves one in a dialogue alone), against the foe
		// picked; its regen held from now (HoldRegen).
		void StartTakeoverFight(std::uint32_t a_id, const TakeoverFight::Facts& a_fight, std::uint32_t a_oldRunner, Clock::time_point a_now)
		{
			if (!TakeoverFight::MidFight(a_fight)) {
				return;
			}
			const auto actor = LoadedActor(a_id);
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!actor || !player || actor->IsDead(false)) {
				return;
			}
			regenHolds[a_id] = a_now;
			++regenHeld;
			const auto standInId = a_oldRunner != 0 ? RemotePlayers::ActorIdOf(a_oldRunner) : 0;
			const auto standIn = standInId != 0 ? SaveGuard::LookUp<RE::Actor>(standInId) : nullptr;
			// Near: up (a friend down waits for help, no foe to start a fight on), its 3D loaded, in the same interior cell or the
			// same worldspace (a raw distance across an interior and the exterior means nothing), and within OLD_RUNNER_NEAR.
			const auto sameSpace = [](RE::TESObjectCELL* a_a, RE::TESObjectCELL* a_b) {
				if (!a_a || !a_b) {
					return false;
				}
				if (a_a->IsInterior() || a_b->IsInterior()) {
					return a_a == a_b;
				}
				return a_a->worldSpace != nullptr && a_a->worldSpace == a_b->worldSpace;
			};
			const bool standInNear = standIn && !standIn->IsDisabled() && standIn->Get3D() &&
			                         !DownRules::IsDownState(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*standIn).lifeState)) &&
			                         sameSpace(actor->GetParentCell(), standIn->GetParentCell()) &&
			                         actor->data.location.GetDistance(standIn->data.location) <= TakeoverFight::OLD_RUNNER_NEAR;
			const auto foe = TakeoverFight::PickFoe(a_fight.foughtByUs, actor->GetHostileToActor(player), standIn && actor->GetHostileToActor(standIn), standInNear);
			RE::Actor* target = foe == TakeoverFight::Foe::kOurPlayer ? player : foe == TakeoverFight::Foe::kOldRunner ? standIn : nullptr;
			// Not one a scene holds (a boss's intro, a scripted standoff): its scene plays out, and its AI fights when that says so.
			const bool started = target && !actor->IsInCombat() && !actor->GetCurrentScene() && CombatReactions::StartCombat(actor, target);
			takeoverFights += started ? 1u : 0u;
			REX::INFO("NpcSync: {:08X} came to us mid-fight from player {} (weapon out there {}, our hit {}): {}; its health regen held until its AI joins the fight", a_id, a_oldRunner,
				a_fight.weaponDrawn, a_fight.foughtByUs,
				started ? std::format("its fight started against {} {:08X}", foe == TakeoverFight::Foe::kOurPlayer ? "our player" : "player's stand-in", target->GetFormID()) :
						  std::string("no fight started (only against our player if we fought it, or its old runner up and near, and none in a scene)"));
		}

		// Every frame: each copy taken over mid-fight has its health regen paused again (+D0D2B0, ID 2232004: raised only, capped
		// at fHealthRegenDelayMax) until the engine has it in combat, where CombatHealthRegenMult holds it (+CC8E40), or for
		// TakeoverFight::HOLD_MAX.
		void HoldRegen(Clock::time_point a_now)
		{
			if (regenHolds.empty()) {
				return;
			}
			using PauseRegen = void (*)(RE::AIProcess*, RE::ActorValueInfo*, float);
			static REL::Relocation<PauseRegen> pauseRegen{ REL::ID(2232004) };  // AIProcess's regen pause for an actor value +D0D2B0
			const auto values = RE::ActorValue::GetSingleton();
			const auto health = values ? values->health : nullptr;
			for (auto it = regenHolds.begin(); it != regenHolds.end();) {
				const auto actor = owned.contains(it->first) ? LoadedActor(it->first) : nullptr;
				if (!actor || !health || actor->IsDead(false)) {
					it = regenHolds.erase(it);  // not ours any more, gone, or dead: nothing to hold
					continue;
				}
				const auto since = a_now - it->second;
				switch (TakeoverFight::Judge(actor->IsInCombat(), since)) {
				case TakeoverFight::Hold::kJoined:
					++regenJoined;
					REX::INFO("NpcSync: {:08X} held its regen until its AI joined the fight ({:.1f} s)", it->first, std::chrono::duration<float>(since).count());
					it = regenHolds.erase(it);
					continue;
				case TakeoverFight::Hold::kRanOut:
					++regenRanOut;
					REX::INFO("NpcSync: {:08X} held its regen for {} s and its AI joined no fight: let go", it->first,
						std::chrono::duration_cast<std::chrono::seconds>(TakeoverFight::HOLD_MAX).count());
					it = regenHolds.erase(it);
					continue;
				case TakeoverFight::Hold::kKeep:
					if (actor->currentProcess) {
						pauseRegen(actor->currentProcess, health, TakeoverFight::PAUSE);
					}
					++it;
					continue;
				}
			}
		}

		// Our E on a copy of an NPC another game runs (TalkReplay.h): its start died on the copy's held AI, so the E is played
		// again once the takeover it claimed is granted. One at a time: the last such press.
		struct PendingTalk
		{
			std::uint32_t                    npc = 0;
			Clock::time_point                pressedAt{};
			std::optional<Clock::time_point> grantedAt;
		};
		std::optional<PendingTalk> pendingTalk;
		std::uint32_t              talkReplays = 0, talkReplaysDropped = 0;  // Es played again / pending ones let go (too late, or the moment gone)

		// Whether a menu is up, or one opened at or after a_since, however short: the press's own menu (a pickpocket's
		// container, a barter, the dialogue itself) means the E did something, never to be played again. The fader (a fade, a
		// loading screen) is no menu of the player's.
		bool MenuOpenedSince(Clock::time_point a_since)
		{
			for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(OpenMenus::Menu::kCount); ++i) {
				const auto menu = static_cast<OpenMenus::Menu>(i);
				if (menu == OpenMenus::Menu::kFader) {
					continue;
				}
				if (const auto times = OpenMenus::TimesOf(menu); times.open || times.openedAt >= a_since) {
					return true;
				}
			}
			return false;
		}

		// Every frame while one is pending: judged (TalkReplay::Judge), and played again as our player's own E (ActivateRef by
		// our player, as Puppets' PressPastStandIn does for a door), never inside an ActivateRef.
		void ReplayTalk(Clock::time_point a_now)
		{
			if (!pendingTalk) {
				return;
			}
			const auto  pending = *pendingTalk;
			const auto  player = RE::PlayerCharacter::GetSingleton();
			const auto  actor = LoadedActor(pending.npc);
			const bool  ours = OwnerOf(pending.npc) == localId && owned.contains(pending.npc);
			const auto  topics = Dialogue::TopicManager();
			TalkReplay::Facts facts{
				.sincePress = a_now - pending.pressedAt,
				.sinceGrant = ours && pending.grantedAt ? std::optional{ a_now - *pending.grantedAt } : std::nullopt,
				.menuOpen = GameStop::Now() || MenuOpenedSince(pending.pressedAt),  // a pickpocket's container, a barter, the dialogue itself
				.talking = talkingTo != 0 || (topics && topics->menuOpen),
				.npcDead = !actor || actor->IsDead(false),
				.npcInCombat = actor && actor->IsInCombat(),
				.playerInScene = !player || player->GetCurrentScene() != nullptr,
			};
			if (actor && player) {
				const auto& at = player->data.location;
				const auto& to = actor->data.location;
				facts.distance = at.GetDistance(to);
				facts.facing = TalkReplay::Facing(at.x, at.y, player->data.angle.z, to.x, to.y);
			}
			switch (TalkReplay::Judge(facts)) {
			case TalkReplay::Verdict::kWait:
				return;
			case TalkReplay::Verdict::kDrop:
				pendingTalk.reset();
				if (pending.grantedAt) {  // one never granted (a spawn stays its owner's, a refusal) is no replay missed
					++talkReplaysDropped;
					REX::INFO("NpcSync: our E on {:08X} is not played again: {:.1f} s after it, menu {}, talking {}, dead {}, in combat {}, in a scene {}, {:.0f} units off, facing {:.2f}",
						pending.npc, std::chrono::duration<float>(facts.sincePress).count(), facts.menuOpen, facts.talking, facts.npcDead, facts.npcInCombat, facts.playerInScene,
						facts.distance, facts.facing);
				}
				return;
			case TalkReplay::Verdict::kReplay:
				pendingTalk.reset();
				break;
			}
			const bool done = actor->ActivateRef(player, nullptr, 1, false, false, false);
			++talkReplays;
			REX::INFO("NpcSync: our E on {:08X} came while another player's game ran it (its talk starts on its own AI, held on our copy): played again now it is ours, {:.1f} s after "
					  "the press (activated={}; {} so far)",
				pending.npc, std::chrono::duration<float>(facts.sincePress).count(), done, talkReplays);
		}
	}

	void SetLocalPlayer(std::uint32_t a_id)
	{
		localId = a_id;
	}

	void OnWelcome(std::uint64_t a_sessionId)
	{
		ClearSeats();  // ours are told anew, and the welcome tells the others'
		benchHold.Welcome(a_sessionId);
	}

	std::uint32_t LocalPlayer()
	{
		return localId;
	}

	void ApplyOwners(const std::vector<Protocol::ActorOwner>& a_owners)
	{
		const auto now = Clock::now();
		for (const auto& entry : a_owners) {
			claimBook.Answered(entry.refId, entry.playerId, localId, now);
			switch (NpcSeatCopy::OwnerWord(OwnerOf(entry.refId), entry.playerId, localId)) {
			case NpcSeatCopy::Change::kOurs:
				seatCopies.OursNow(entry.refId);  // seated, it stays so: its own AI gets it up as it wants
				seatOwnerSince.erase(entry.refId);
				break;
			case NpcSeatCopy::Change::kAnothers:
				seatTeller.Forget(entry.refId);  // the server dropped what we told with the change, without a word
				if (seatCopies.SeatOf(entry.refId)) {
					seatOwnerSince[entry.refId] = now;
				}
				seatCopies.AnothersNow(entry.refId);
				break;
			case NpcSeatCopy::Change::kNone:
				break;
			}
			if (entry.playerId != localId) {
				hold.Forget(entry.refId);  // no longer ours to keep while it dies
			}
			// A change of hands (NpcHands.h): its states are on the new runner's clock now, and one that keeps changing
			// hands stops and sets off again each time, in both games.
			const auto turn = hands.Note(entry.refId, entry.playerId, now);
			if (turn.change == NpcHands::Change::kChanged || turn.change == NpcHands::Change::kQuick) {
				if (const auto it = mirrors.find(entry.refId); it != mirrors.end()) {
					it->second.stamps.NewOwner();
				}
				if (turn.change == NpcHands::Change::kQuick && MoveSync::Loggable(hands.Quick())) {
					REX::INFO("NpcSync: {:08X} changed hands again {:.1f} s after the last time (player {} -> {}); its AI starts over in player {}'s game ({} quick changes so far)",
						entry.refId, std::chrono::duration<float>(turn.since).count(), turn.from, entry.playerId, entry.playerId, hands.Quick());
				}
			}
			if (entry.playerId == 0) {
				owners.erase(entry.refId);
				owned.erase(entry.refId);
				ownedBlocked.erase(entry.refId);  // not ours to find blocked any more; logged again if it is when we run it next
				sentGear.erase(entry.refId);  // the server forgot its gear with its runner: report it afresh when we run it
				runBuilds.erase(entry.refId);
				nameLooks.erase(entry.refId);
				sentRolls.Forget(entry.refId);  // and its roll
				if (Protocol::IsSpawnRef(entry.refId)) {
					rolls.Forget(entry.refId);  // a spawn's goes with it; a plugin's NPC's is the session's for good (protocol 57)
				}
				// One in its frame copy stays mirrored, held there (UpdateMirrors, MirrorFrames::HoldWhileSilent): the server lets
				// go of an NPC that died in its runner's game just before its death reaches us (the same batch, rig 2026-11-21: 3 ms
				// apart), and stopped here it was taken out of the suit alive, its body out of it here and in it there.
				if (const auto it = mirrors.find(entry.refId); it != mirrors.end() && it->second.registered && LoadedActor(entry.refId) == it->second.registered &&
					MirrorFrames::InCopy(it->second.registered)) {
					continue;
				}
				StopMirroring(entry.refId, true);  // its runner let it go: one lying down for it stays down (CopyDown::AtLetGo)
				if (Protocol::IsSpawnRef(entry.refId)) {
					mirrorGear.Forget(entry.refId);  // over: its ID may name another creature next (one held in its frame copy above: ForgetSpawn)
				}
				continue;
			}
			owners[entry.refId] = entry.playerId;
			if (entry.playerId == localId) {
				if (const auto [it, fresh] = owned.try_emplace(entry.refId); fresh) {
					it->second.ranSince = now;
					// Handed off and back with no game having run it meanwhile (HandOffClaim): theirs could not take it, or
					// its claim was late. A strike against that player; the second in a row backs it off for them.
					const auto to = handOffBook.PendingFor(entry.refId);
					if (const auto back = handOffBook.Ours(entry.refId, to != 0 && ClaimExcused(to), now)) {
						const bool friendlyOne = back->kind == HandOffClaim::Kind::kFriendly;
						const auto how = friendlyOne ? "standing next to it" : "nearer to it";
						if (back->strikes == 0) {
							++handOffsExcused;
							REX::INFO("NpcSync: {:08X}, handed to player {} {}, came back to us unclaimed while their game was stopped by a menu (or they left): not counted ({} such so far)",
								entry.refId, back->player, how, handOffsExcused);
						} else {
							++(friendlyOne ? friendlyCameBack : handOffsCameBack);
							if (back->backedOff) {
								REX::INFO("NpcSync: {:08X}, handed to player {} {}, came back to us unclaimed {} times in a row: not handed off for them again for {} min ({} unclaimed so far)",
									entry.refId, back->player, how, back->strikes, std::chrono::duration_cast<std::chrono::minutes>(HandOffClaim::BACKOFF).count(),
									friendlyOne ? friendlyCameBack : handOffsCameBack);
							} else {
								REX::INFO("NpcSync: {:08X}, handed to player {} {}, came back to us unclaimed (their claim was late, or their game can't run it): handed off again in {} s at the "
										  "soonest, and not for them for {} min if it comes back so again ({} unclaimed so far)",
									entry.refId, back->player, how, std::chrono::duration_cast<std::chrono::seconds>(HandOffClaim::RETRY).count(),
									std::chrono::duration_cast<std::chrono::minutes>(HandOffClaim::BACKOFF).count(), friendlyOne ? friendlyCameBack : handOffsCameBack);
							}
						}
					}
				}
				rolls.Forget(entry.refId);  // ours runs now: what it is here is what we report (the session's, if it took)
				const auto fight = FightAtTakeover(entry.refId, now);  // read off the mirror before it goes
				StopMirroring(entry.refId, true);  // ours to run: one lying down for its old runner's stays down (CopyDown::AtLetGo)
				StartTakeoverFight(entry.refId, fight, turn.from, now);  // its own AI now: in its fight at once, its regen held till then
				if (pendingTalk && pendingTalk->npc == entry.refId && !pendingTalk->grantedAt) {
					pendingTalk->grantedAt = now;  // our E on it is played again (ReplayTalk) once its own AI has had a moment
				}
			} else {
				handOffBook.Theirs(entry.refId, entry.playerId);  // the friend's game runs it: the hand-off took, and their game can run it
				owned.erase(entry.refId);
				ownedBlocked.erase(entry.refId);
				sentGear.erase(entry.refId);  // when we run it again, report its gear afresh
				runBuilds.erase(entry.refId);
				nameLooks.erase(entry.refId);
				sentRolls.Forget(entry.refId);
			}
		}
	}

	void ApplyStates(const std::vector<Protocol::ActorState>& a_states)
	{
		if (Story::InOpening()) {
			return;
		}
		const auto now = Clock::now();
		for (const auto& state : a_states) {
			const auto owner = OwnerOf(state.refId);
			if (owner == 0 || owner == localId) {
				continue;
			}
			// A friend's spawn: our copy is placed where their game has it (Spawns), never switched on or brought in.
			const bool spawn = Protocol::IsSpawnRef(state.refId);
			if (spawn) {
				Spawns::OnState(state);
			}
			// A power armor frame: ours never moves on another game's word. A friend's own suit is shown as a copy where their
			// game has it, whether ours is loaded or not (ParkedSuits).
			if (!spawn && (ParkedSuits::TakesState(state, owner) || FrameRef(state.refId))) {
				continue;
			}
			// A plugin's NPC our game has no reference of (a temporary one their quest took out of a cell we have not loaded:
			// a random encounter's Mr Gutsy from its holding cell): our copy of it is placed as a friend's spawn is
			// (Spawns::Absent), and mirrored under its id; nothing of ours to switch on or bring in.
			const bool absent = !spawn && Spawns::Absent(state, owner);
			// Off here: switched on. Not loaded (a friend's companion that came from somewhere we have not loaded), or
			// loaded but not where the owner's copy is (ours waits in an interior its own quest left it in): brought
			// over, and mirrored once it is here; the snapshot is kept meanwhile. A few tries each (RetryBudget).
			const auto fixes = spawn || absent ? RetryBudget::Fixes{} : RetryBudget::Plan(switchOns, bringIns, state.refId, CopyFor(state, owner), now);
			if (RetryBudget::Go(fixes.switchOn)) {
				SwitchOn(state, fixes.switchOn);
			}
			if (RetryBudget::Go(fixes.bringIn)) {
				BringIn(state, fixes.bringIn);
			}
			const auto actor = LoadedActor(state.refId);
			if (!actor) {
				// Turned to ash here (IsAshed): no body, so not loaded, yet as dead as any copy, and raised the same way.
				const auto ashed = spawn || absent ? nullptr : SaveGuard::LookUp<RE::Actor>(LocalId(state.refId));
				if (ashed && IsAshed(ashed) && state.life != Protocol::ActorLife::kDown &&
					(heardDead.size() < MAX_HEARD_DEAD || heardDead.contains(state.refId))) {
					heardDead[state.refId] = now;
				}
				continue;
			}
			// Our copy lies dead while its runner's game has the NPC alive: WorldSync raises it (CopyRevive.h).
			// Not while its runner's says down: down is alive there, and ours lies down with it (CopyDown).
			if (!spawn && !absent && CopyDown::HeardDeadHere(actor->IsDead(false), state.life == Protocol::ActorLife::kDown) &&
				(heardDead.size() < MAX_HEARD_DEAD || heardDead.contains(state.refId))) {
				heardDead[state.refId] = now;
			}
			auto& mirror = mirrors[state.refId];
			auto& snaps = mirror.snapshots;
			const auto stamp = mirror.stamps.Next(now, state.sentMs);
			// The owner's first state came late, so the ones kept were stamped too late as well: they move back with it
			// (as StateBuffer does for a friend's).
			if (const auto back = mirror.stamps.SteppedBack(); back > Clock::duration::zero()) {
				for (auto& snapshot : snaps) {
					snapshot.received -= back;
				}
			}
			snaps.push_back({ stamp, state });
			while (snaps.size() > MAX_SNAPSHOTS) {
				snaps.pop_front();
			}
		}
	}

	bool IsOurCompanion(RE::Actor* a_actor)
	{
		static const auto faction = RE::TESForm::GetFormByID<RE::TESFaction>(CURRENT_COMPANION_FACTION);
		return a_actor && faction && a_actor->IsInFaction(faction);
	}

	bool HostsSettlerHere(RE::Actor* a_actor)
	{
		MainThread::Assert("NpcSync::HostsSettlerHere");
		const auto id = a_actor && !a_actor->IsDead(false) ? SessionId(a_actor->GetFormID()) : 0;
		return id != 0 && Spawns::IsSettlerCopy(id) && !IsOurCompanion(a_actor);
	}

	bool RunsLocally(std::uint32_t a_refId)
	{
		return owned.contains(a_refId);
	}

	std::vector<std::pair<std::uint32_t, RE::Actor*>> RunHere()
	{
		std::vector<std::pair<std::uint32_t, RE::Actor*>> out;
		out.reserve(owned.size());
		for (const auto& [id, state] : owned) {
			if (const auto actor = LoadedActor(id)) {
				out.emplace_back(id, actor);
			}
		}
		return out;
	}

	bool IsAshed(RE::Actor* a_actor)
	{
		if (!a_actor || a_actor->IsDeleted() || a_actor->IsPlayerRef() || Puppets::IsPuppet(a_actor) || a_actor->Get3D() || !a_actor->IsDead(false)) {
			return false;
		}
		const auto cell = a_actor->GetParentCell();
		return cell && cell->IsAttached() && a_actor->extraList && a_actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kAshpileRef);
	}

	std::vector<Heard> HeardDead()
	{
		const auto now = Clock::now();
		std::erase_if(heardDead, [&](const auto& a_entry) { return now - a_entry.second > LOST_AFTER; });
		std::vector<Heard> out;
		out.reserve(heardDead.size());
		for (const auto& [id, at] : heardDead) {
			out.push_back({ id, at });
		}
		return out;
	}

	std::uint32_t TalkingTo()
	{
		return talkingTo ? talkingRef : 0;
	}

	std::uint32_t TalkClaimed()
	{
		return talkFirm ? talkingTo : 0;
	}

	void OnPeerTalk(std::uint32_t a_player, std::uint32_t a_talkingTo)
	{
		peerTalks.Heard(a_player, a_talkingTo, Clock::now());
	}

	void OnPeerGone(std::uint32_t a_player)
	{
		peerTalks.Gone(a_player);
	}

	bool FriendTalksTo(std::uint32_t a_sessionId)
	{
		return peerTalks.Holder(a_sessionId, localId, Clock::now()).has_value();
	}

	void ApplyShot(std::uint32_t a_refId, std::uint32_t a_sound)
	{
		const auto it = mirrors.find(a_refId);
		const auto actor = it != mirrors.end() ? LoadedActor(a_refId) : nullptr;
		if (actor && it->second.registered == actor) {
			WeaponFire::PlayShot(actor, a_sound);
		}
	}

	void ApplyAction(std::uint32_t a_refId, std::uint8_t a_action)
	{
		const auto it = mirrors.find(a_refId);
		const auto actor = it != mirrors.end() ? LoadedActor(a_refId) : nullptr;
		if (actor && it->second.registered == actor) {
			// A mirror's replayed throw shows and throws the grenade its owner's copy holds (if the owner reported one).
			if (const auto gear = a_action == Protocol::ShotAction::kThrow ? knownGear.find(a_refId) : knownGear.end(); gear != knownGear.end()) {
				Equipment::HoldThrowable(actor, gear->second);
			}
			WeaponFire::PlayAction(actor, a_action);
		}
	}

	void OnLocalInteraction(std::uint32_t a_refId)
	{
		const auto now = Clock::now();
		hold.Fought(a_refId, now);  // ours or not: one we run is not handed away mid-fight
		if (Story::InOpening()) {
			return;
		}
		// What the hit asks for (NpcClaims::Book::OnHit). Our hit on one we run: claimed again, so the server refuses a
		// friend's hit the takeover for its cooldown after, as it does while we talk to one (TALK_CLAIM_INTERVAL); the
		// friend's hits reach it as damage meanwhile, and it changes hands once we stop hitting it. Our hit on a plugin's
		// NPC a friend's game runs: ours from this hit. On a spawn their game made: theirs for good (what we hit is a copy
		// placed from its template, and the server hands no spawn over); the claim notes us fighting it, so our kill of
		// it is believed, and our hits reach it there as damage (CopyWatch, kReportDamage).
		const auto owner = OwnerOf(a_refId);
		// Our copy of a plugin's NPC our game has no reference of (Spawns::Absent): the server would hand the NPC to us, and
		// we have none to run. It stays its owner's, as a spawn does; our hits reach it there as damage (CopyWatch).
		if (Spawns::IsAbsent(a_refId)) {
			if (absentFought.size() < 1024 && absentFought.insert(a_refId).second) {
				REX::INFO("NpcSync: {:08X} is player {}'s, and our game has no reference of it: it stays theirs to run (what we hit is our copy of it); our hits reach it there as damage", a_refId, owner);
			}
			return;
		}
		// A settler of another player's raid stays the raider's to run: our hits reach it there as damage (RaidWard).
		if (owner != localId && RaidWard::Spares(a_refId)) {
			return;
		}
		const auto claim = claimBook.OnHit(a_refId, owner, localId, now);
		if (claim.hit == NpcClaims::Hit::kNone) {
			return;
		}
		if (claim.hit == NpcClaims::Hit::kFight && claim.first) {
			REX::INFO("NpcSync: {:08X} is a spawn player {}'s game made: it stays theirs to run (our copy of it is placed from its template, no NPC of theirs to hand over, and it is in no save but theirs); our hits reach it there as damage, and our kill of it counts ({} such spawns fought)",
				a_refId, owner, claimBook.SpawnFights());
		}
		outgoing.push_back({ Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_refId, Protocol::ClaimReason::kInteract } }), true });
	}

	bool FoughtLately(std::uint32_t a_refId)
	{
		return hold.FoughtLately(a_refId, Clock::now());
	}

	std::size_t AttackersNear(const RE::TESObjectREFR* a_anchor, float a_radius)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto cell = a_anchor ? a_anchor->GetParentCell() : nullptr;
		if (!player || !cell) {
			return 0;
		}
		std::size_t count = 0;
		const auto  look = [&](std::uint32_t a_id) {
			const auto actor = LoadedActor(a_id);
			const auto at = actor ? actor->GetParentCell() : nullptr;
			if (!at) {
				return;
			}
			const bool sameSpace = at == cell || (!at->IsInterior() && !cell->IsInterior() && at->worldSpace && at->worldSpace == cell->worldSpace);
			count += AttackBook::IsAttacker({
				.alive = !actor->IsDead(false),
				.shown = !actor->IsDisabled() && actor->Get3D() != nullptr,
				.hostile = actor->GetHostileToActor(player),
				.inReach = sameSpace && actor->data.location.GetDistance(a_anchor->data.location) <= a_radius,
			});
		};
		for (const auto& [id, mirror] : mirrors) {
			look(id);
		}
		for (const auto& [id, track] : owned) {
			look(id);
		}
		return count;
	}

	bool LetGoLately(std::uint32_t a_refId)
	{
		const auto it = letGoAt.find(a_refId);
		return it != letGoAt.end() && Clock::now() - it->second < LET_GO_KEPT;
	}

	void OnActivated(std::uint32_t a_refId)
	{
		lastActivated = a_refId;
		lastActivatedAt = Clock::now();
		// Our E on a copy of an NPC another game runs: no conversation starts on it here (TalkReplay.h), so it is played
		// again once the takeover our E claimed is granted (ReplayTalk). Its replay, on one ours by then, arms nothing.
		const auto owner = OwnerOf(a_refId);
		const auto actor = owner != 0 && owner != localId && !Story::InOpening() ? LoadedActor(a_refId) : nullptr;
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (actor && player && TalkReplay::Arms(player->IsSneaking(), IsOurCompanion(actor), actor->IsDead(false), actor->GetHostileToActor(player))) {
			pendingTalk = PendingTalk{ .npc = a_refId, .pressedAt = lastActivatedAt };
		}
	}

	namespace
	{
		// EffectHold's round: what our player touched and the effects begun since the last frame booked, every frame; the
		// held NPCs judged every SCAN_INTERVAL, and each one due a claim claimed as a hit claims it (OnLocalInteraction:
		// taken over from a friend's game, claimed again when ours, and fought, so no hand-off gives it away).
		void HoldEffects(Clock::time_point a_now)
		{
			std::vector<std::uint32_t>      activated;
			std::vector<EffectWatch::Began> began;
			EffectWatch::Take(activated, began);
			for (const auto local : activated) {
				if (const auto id = SessionId(local)) {
					effectHold.Touched(id, a_now);
				}
			}
			for (const auto& effect : began) {
				const auto id = SessionId(effect.target);
				if (id != 0 && effectHold.EffectBegan(id, effect.effect, effect.caster, a_now) && ++effectsBooked <= 20) {
					REX::INFO("NpcSync: effect {:08X} on {:08X} (runner {}) is our player's ({}): the NPC is held while it lasts",
						effect.effect, id, OwnerOf(id), effect.caster == EffectHold::Caster::kOurPlayer ? "their cast" : "its own cast right after their touch");
				}
			}
			// The hack's terminal is on the Pip-Boy: a touch does not run out while a menu stops our game.
			if (GameStop::Now() && !Hud::LoadingScreenUp()) {
				effectHold.Stopped(a_now);
			}
			if (a_now < nextEffectJudge) {
				return;
			}
			nextEffectJudge = a_now + SCAN_INTERVAL;
			for (const auto id : effectHold.Ids()) {
				const auto        local = LocalId(id);
				const auto        actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
				EffectHold::Facts facts;
				if (actor && !actor->IsDeleted() && !actor->IsDisabled() && actor->Get3D()) {
					facts.here = true;
					facts.dead = actor->IsDead(false);
					facts.effectOn = EffectWatch::AnyOn(actor, effectHold.Effects(id));
					facts.unconscious = static_cast<RE::ActorState&>(*actor).lifeState == static_cast<std::uint32_t>(RE::ACTOR_LIFE_STATE::kUnconscious);
					facts.commanded = actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kIsCommandedActor);
					const auto player = RE::PlayerCharacter::GetSingleton();
					facts.hostileToUs = player && actor->GetHostileToActor(player);
				}
				const auto verdict = effectHold.Judge(id, facts, a_now);
				if (verdict.began) {
					++effectHolds;
					REX::INFO("NpcSync: holding {:08X} (runner {}) while our player's touch or effect on it lasts: claimed every {} s, handed to nobody",
						id, OwnerOf(id), std::chrono::duration_cast<std::chrono::seconds>(EffectHold::CLAIM_INTERVAL).count());
				}
				if (verdict.claim) {
					OnLocalInteraction(id);
				}
			}
		}
	}

	void Frame(bool a_hosting)
	{
		hosting = a_hosting;
		// The last frame's console commands, wherever they ran (WorldSync's kills count here too).
		if (meter.EndFrame(Clock::now())) {
			REX::INFO("NpcSync: {} console commands for NPCs in one frame (the most so far {}, busy frames {})", meter.Last(), meter.Most(), meter.BusyFrames());
		}
		if (localId == 0) {
			return;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell()) {
			stop.Reset();
			stoppedFor = {};
			return;
		}
		const auto now = Clock::now();
		// A loading screen is no stop of ours: a load starts afresh.
		if (Hud::LoadingScreenUp()) {
			stop.Reset();
			stoppedFor = {};
		} else {
			stoppedFor = stop.Advance(now, GameStop::Now());
		}
		if (lastFrame != Clock::time_point{} && now - lastFrame < 500ms) {  // a load or a pause is not the frame rate
			frameMs = frameMs * 0.95f + std::chrono::duration<float, std::milli>(now - lastFrame).count() * 0.05f;
		}
		lastFrame = now;
		// In the opening our NPCs are nobody else's business, and nobody else's run ours: its
		// scenes need every NPC on its own AI.
		if (Story::InOpening()) {
			LeaveAll();
			return;
		}
		RetryWears();
		CheckLoans(now);
		CheckRolled(now);
		if (now >= nextScan) {
			nextScan = now + SCAN_INTERVAL;
			Scan(now);
		}
		if (now >= nextPutBack) {
			nextPutBack = now + PUT_BACK_INTERVAL;
			PutBackQuestNpcs(now);
		}
		HoldEffects(now);
		if (now >= nextStates) {
			// On schedule, not an interval after this frame (see Session's SEND_INTERVAL).
			nextStates += STATE_INTERVAL;
			if (nextStates <= now) {
				nextStates = now + STATE_INTERVAL;
			}
			SendOwnedStates(now);
		}
		if (now >= nextSeats) {
			nextSeats = now + SEAT_INTERVAL;
			WatchSeats(now);
		}
		if (now >= nextGear) {
			nextGear = now + GEAR_INTERVAL;
			SendOwnedGear();
			ApplyActorMods(now);
			SyncNames(now);
			SendOwnedRolls();
			CheckRolls(now);
			SendVendors(now);
			CheckVendors(now);
			if (Rolls::VendorSync()) {
				StoreLinks::Update();
			}
			std::vector<std::uint32_t> ids;
			for (const auto& [id, track] : owned) {
				if (const auto local = LocalId(id)) {
					ids.push_back(local);  // WeaponFire's animation events name our game's NPC
				}
			}
			WeaponFire::SetOwnedNpcs(std::move(ids));
		}
		// The partner is found when the conversation starts and kept until it ends. One conversation per NPC (TalkOwner):
		// the engine opens one on any NPC we press E on, a friend's too, and the one who started first owns it.
		// A menu a scene of another game's NPCs opened here is theirs: no partner, nothing claimed (Dialogue::ForeignTalk).
		const bool inConversation = OpenMenus::Open(OpenMenus::Menu::kDialogue) && !Dialogue::ForeignTalk();
		if (!inConversation) {
			talkingTo = 0;
			talkFirm = false;
			if (refusedTalk) {
				REX::INFO("NpcSync: our dialogue menu is closed {:.1f} s after we ended the conversation with {:08X}, which player {} owns", std::chrono::duration<float>(now - refusedAt).count(), refusedTalk, refusedOwner);
				refusedTalk = 0;
			}
		} else if (refusedTalk) {
			EndRefused(now);
		} else if (talkingTo == 0) {
			bool       firm = false;
			const auto partner = FindPartner(now, firm);
			const auto verdict = partner && firm ? TalkOwner::Decide(peerTalks, localId, partner, false, now) : TalkOwner::Verdict{};
			if (!verdict.ours) {
				Refuse(partner, verdict.owner, now);
			} else if (partner) {
				talkingTo = partner;
				talkingRef = LocalId(partner);
				talkFirm = firm;
				nextTalkClaim = {};
				++conversations;
				REX::INFO("NpcSync: talking to {:08X} (owner {}){}", talkingTo, OwnerOf(talkingTo), firm ? "" : " (a guess: not told to friends)");
			}
		} else if (talkFirm) {
			// A friend started this one at the same moment: both pressed E before either status came. The lower player id keeps it.
			if (const auto verdict = TalkOwner::Decide(peerTalks, localId, talkingTo, true, now); !verdict.ours) {
				const auto npc = std::exchange(talkingTo, 0u);
				talkFirm = false;
				Refuse(npc, verdict.owner, now);
			}
		}
		// The NPC we talk to, and those holding us (the conversation's speaker, the others in our scene), are claimed
		// again while that lasts when we run them, so nobody takes them over mid-scene; else they're taken over.
		// So are the settlers of the workbench our player is in workshop mode at: a job is given to one our game runs
		// (SettlerCommand).
		if ((talkingTo || !holding.empty() || !commanding.empty()) && now >= nextTalkClaim) {
			nextTalkClaim = now + TALK_CLAIM_INTERVAL;
			auto keep = holding;
			if (talkingTo && !std::ranges::contains(keep, talkingTo)) {
				keep.push_back(talkingTo);
			}
			const auto round = SettlerCommand::Plan(commanding);
			for (const auto id : round.keep) {
				if (!std::ranges::contains(keep, id)) {
					keep.push_back(id);
				}
			}
			for (const auto id : round.takeOver) {
				if (!std::ranges::contains(keep, id)) {
					keep.push_back(id);
					++settlerTakeovers;
				}
			}
			std::vector<Protocol::ActorClaim> claims;
			for (const auto id : keep) {
				if (OwnerOf(id) == localId) {
					claims.push_back({ id, Protocol::ClaimReason::kInteract });
				} else {
					OnLocalInteraction(id);
				}
			}
			SendList(claims, [](const std::vector<Protocol::ActorClaim>& a) { return Protocol::Encode(a); }, true);
		}
		UpdateMirrors(now);
		HoldRegen(now);  // copies taken over mid-fight, this frame's takeovers included (TakeoverFight.h)
		ReplayTalk(now);  // our E on a copy, played again once the takeover it claimed is ours (TalkReplay.h)
		MirrorFrames::Update();
	}

	void CountCommands(std::uint32_t a_commands)
	{
		meter.Count(a_commands);
	}

	std::vector<Outgoing> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void DropMirror(std::uint32_t a_refId)
	{
		StopMirroring(a_refId);
	}

	void ReleaseMirrors(bool a_save)
	{
		// Before a save, a copy of a friend's NPC kept in the world through it (Spawns::DiscardCopies,
		// RemotePlayers::KeepNpcCopyThroughSave: never one in a frame, seated or talking) stays mirrored: it is ours, never
		// saved, and let go of to its own AI for the save it would act on its own until mirrored again. Our game's own NPCs are
		// given back to their AI as always, so the save holds each as our game has it.
		// One let go of for the save alone stays a puppet to PlayerHits (SavedPuppets): the game stands still for the save, so
		// it never acts, and its runner's blows on our stand-in meanwhile come after it.
		const auto now = Clock::now();
		std::erase_if(mirrors, [&](auto& a_entry) {
			auto& [id, mirror] = a_entry;
			if (a_save && mirror.registered && SaveGuard::KeptThroughSave(mirror.registered)) {
				return false;
			}
			const auto puppetSince = a_save && mirror.registered ? mirror.registeredAt : std::nullopt;
			StopMirroring(id, mirror);
			if (puppetSince) {
				savedPuppets.Released(id, OwnerOf(id), *puppetSince, now);
			}
			return true;
		});
		if (!a_save) {
			savedPuppets.Clear();  // a load, or the session's end: no copy stays a puppet
		}
	}

	void ForgetSpawn(std::uint32_t a_spawnId)
	{
		ForgetSeats(a_spawnId);
		mirrorGear.Forget(a_spawnId);
		rolledWatch.erase(a_spawnId);
	}

	void OnRemoteDeath(std::uint32_t a_refId)
	{
		givenBook.Died(a_refId);
		ForgetSeats(a_refId);
	}

	void ApplyEquipment(const Protocol::NpcEquipment& a_equipment)
	{
		if (a_equipment.playerId == localId) {
			return;
		}
		knownGear[a_equipment.refId] = a_equipment.items;
		loanRedresses.erase(a_equipment.refId);  // a new report, so a lent copy may be dressed again afresh (CheckLoans)
		knownFrame[a_equipment.refId] = a_equipment.frame;
		// Its rolled gear (RolledGear.h): a new report dresses our copy afresh, a copy given up on included. One that doesn't say
		// it (an item our game lacks) leaves our copy dressed from its own inventory.
		if (a_equipment.rolledRead) {
			const auto known = knownRolled.find(a_equipment.refId);
			if (known == knownRolled.end() || known->second.items != a_equipment.items || known->second.carried != a_equipment.carried || known->second.mods != a_equipment.mods ||
				known->second.counts != a_equipment.counts) {
				rolledBook.Renew(a_equipment.refId);
				if (const auto watch = rolledWatch.find(a_equipment.refId); watch != rolledWatch.end()) {
					watch->second.undone = 0;
				}
			}
			knownRolled[a_equipment.refId] = a_equipment;
		} else {
			// No rolled gear said: a dead NPC's report (its corpse is the shared loot's), or a living one's for a moment (over the
			// wire's bounds, an item with no ID here). Our copy is dressed from its own inventory meanwhile. Only a dead one's
			// forgets what our copy was given (RolledGear::Given::Report), so the copy a cell's reset brings back to life, with a
			// fresh roll on the same reference, is dressed afresh.
			// Its watch stays: CheckRolled sees our copy die (or lets it go with the report gone).
			knownRolled.erase(a_equipment.refId);
			const auto local = LocalId(a_equipment.refId);
			const auto copy = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
			givenBook.Report(a_equipment.refId, false, !copy || copy->IsDead(false));
		}
		// Its own mods (a robot's parts): ApplyActorMods gives them to our copy while we mirror it. A report that doesn't
		// say them (one of them missing here, or made at runtime there) leaves our copy's as they are. An NPC with none of its
		// own (anyone but a robot) is not looked at, unless it had some before.
		if (a_equipment.modsRead && (!a_equipment.actorMods.empty() || modWork.contains(a_equipment.refId))) {
			if (modWork[a_equipment.refId].Want(a_equipment.actorMods) && !a_equipment.actorMods.empty()) {
				REX::INFO("NpcSync: {:08X} has {} mods of its own in its owner's game (player {}): given to our copy while we mirror it", a_equipment.refId,
					a_equipment.actorMods.size(), a_equipment.playerId);
			}
		}
		// The mirror's actor is resolved afresh: its cell may have unloaded since the last frame, and the
		// stored pointer is only compared, never followed.
		const auto actor = LoadedActor(a_equipment.refId);
		if (const auto it = mirrors.find(a_equipment.refId); actor && it != mirrors.end() && it->second.registered == actor) {
			meter.Count(WearOrLater(actor, a_equipment.refId, a_equipment.items));
			++gearApplied;
			// In a frame there, in a copy of it here (MirrorFrames): put in and taken out as the owner's copy gets in and out. A
			// frame our game lacks is not shown: our copy wears what it can of the owner's gear out of one (GearPlan), said once.
			const bool known = a_equipment.frame == 0 || Equipment::IsPowerArmorFrame(RE::TESForm::GetFormByID(a_equipment.frame));
			MirrorFrames::Want(actor, known ? a_equipment.frame : 0, a_equipment.items);
			if (!known) {
				++framesNotShown;
				if (frameSaid.insert(a_equipment.refId).second) {
					REX::INFO("NpcSync: {:08X} is in power armor in its owner's game (player {}, frame {:08X}), a frame our game lacks: shown out of one here", a_equipment.refId,
						a_equipment.playerId, a_equipment.frame);
				}
			}
		}
	}

	void ApplyName(const Protocol::NpcName& a_name)
	{
		// Cleaned again: the server did, and a name that isn't clean would never match the one read back (NpcNaming::Read).
		// An empty one is kept too: it takes the name off our copy.
		knownNames[a_name.refId] = NpcNames::Clean(a_name.name);
	}

	void ApplySeat(const Protocol::NpcSeat& a_seat)
	{
		if (a_seat.playerId == localId || OwnerOf(a_seat.refId) == localId) {
			return;  // ours: its own AI seats it
		}
		++seatsHeard;
		seatOwnerSince.erase(a_seat.refId);  // the word a change of owner waits for
		seatCopies.On(a_seat);
	}

	void ApplyIdentity(const Protocol::NpcIdentity& a_identity)
	{
		// A body a quest's globals roll (Curie's): a report of it, from an older server's store or an older build's game,
		// is nothing to us. Our globals decide her body; the robot written onto a synth Curie was this (NpcRoll::Rolled).
		if (!NpcRoll::Rolled(a_identity.refId)) {
			return;
		}
		// A plugin NPC's vendor factions (protocol 86): what the others' scripts put it in, whoever runs it here: put on ours
		// (CheckVendors) once it is loaded, never a roll.
		if (a_identity.mask == 0 && (a_identity.flags & Protocol::NpcIdentity::kVendorFactions) != 0) {
			auto vendor = a_identity;
			if (NpcRoll::KeepVendorFactions(vendor, Rolls::IsVendorFaction) != 0 && vendorRefusedFrom.insert(a_identity.playerId).second) {
				REX::WARN("NpcSync: player {}'s vendor list for {:08X} names factions that are no store's, or a store's that fights; those are left out (said once per player)", a_identity.playerId,
					a_identity.refId);
			}
			vendors.Learn(vendor, localId);
			if (vendor.playerId != localId) {
				StoreLinks::Learn(vendor);
			}
			return;
		}
		if (a_identity.playerId != localId) {
			StoreLinks::Learn(a_identity);  // a recruited settler's store
		}
		// The session's roll: any game that builds the NPC from here on builds it so (RollHook), whoever runs it.
		RollHook::Learn(a_identity, true);
		// Not for one we run: what our game has is what we report.
		if (OwnerOf(a_identity.refId) == localId && localId != 0) {
			return;
		}
		// A welcome tells every NPC the session rolled: one we don't mirror now is checked once we do (rolls.Check).
		if (rolls.Learn(a_identity, localId) && !mirrors.contains(a_identity.refId)) {
			rolls.Settled(a_identity.refId);
		}
	}

	const Protocol::NpcIdentity* RollOf(std::uint32_t a_refId)
	{
		return rolls.Find(a_refId);
	}

	void ForgetRoll(std::uint32_t a_refId)
	{
		rolls.Forget(a_refId);
		sentRolls.Forget(a_refId);
		vendors.Forget(a_refId);
		StoreLinks::Forget(a_refId);
		sentVendors.Forget(a_refId);
	}

	void OnGameLoaded()
	{
		benchHold.Loaded();
		worldLoadedAt = Clock::now();
		keptApart.clear();
		questHold.Clear();
		questPutBack.Loaded();
		MirrorFrames::Forget();  // every mirror left its copy before the load (Session's LeaveAll step); what is noted names the old game
		vendors.Clear();  // the world is another: the welcome tells what the others' scripts have in it
		sentVendors.Clear();
		StoreLinks::OnGameLoaded();
		Rolls::RemoveSavedVendorFactions();  // a save made in a session may keep a friend's store on a settler
		nameLooks.clear();  // another world's names: none of them is a change our player made
	}

	void Reset()
	{
		// Each mirror out of its frame copy first, while it is still a mirror (the exit takes only a mirror out), one held there
		// included: let go to its own AI with the copy kept out of saves, the next save had it in a frame it had not.
		MirrorFrames::LeaveAll("the session ends");
		ReleaseMirrors();
		keptOff.clear();
		notBrought.clear();
		keptBusy.clear();
		notBroughtOver.clear();
		absentFought.clear();
		regenHolds.clear();
		pendingTalk.reset();
		heardDead.clear();
		effectHold.Clear();
		ClearSeats();
		localId = 0;
		sentGear.clear();
		runBuilds.clear();
		nameLooks.clear();
		knownNames.clear();
		knownGear.clear();
		wearLater.clear();
		knownRolled.clear();
		dressAgainAt.clear();
		rolledBook.Clear();
		givenBook.Clear();
		rolledOwnSaid.clear();
		loans.clear();  // ReleaseMirrors above gave each back
		loanRedresses.clear();
		rolledWatch.clear();
		knownFrame.clear();
		MirrorFrames::Forget();  // LeaveAll above left none in a copy
		modWork.clear();
		modNoScript.clear();
		modNoScriptRaces.clear();
		modScriptLateSaid.clear();
		frameSaid.clear();
		StoreLinks::Reset();
		Rolls::UndoVendorFactions();  // the stores a friend's game put NPCs in leave with the session
		sentRolls.Clear();
		vendors.Clear();
		sentVendors.Clear();
		rolls.Clear();
		rollsDiffered.clear();
		owners.clear();
		claimBook.Clear();
		hold.Clear();
		hands.Clear();
		companionWaitedAt.clear();
		ownedBlocked.clear();
		fightingStandIns = 0;
		handOffBook.Clear();
		friendly.Clear();
		letGoAt.clear();
		stop.Reset();
		stoppedFor = {};
		talkingTo = 0;
		talkFirm = false;
		peerTalks.Clear();
		keptApart.clear();
		questHold.Clear();  // questPutBack stays: one move for each load, not for each session
		refusedTalk = 0;
		holding.clear();
		yieldedHolds.clear();
		commanding.clear();
		commandBench = 0;
		owned.clear();
		switchOns.Clear();
		bringIns.Clear();
		outgoing.clear();
		standingFrames.clear();
		usedFrames.clear();
		standingMade.clear();
		usedMade.clear();
		madeWaiting = 0;
		madeWaitingSaid = false;
		{
			std::scoped_lock l{ putInMadeLock };
			putInMade.clear();
		}
		wornFrame = 0;
		sentFrames.clear();
		nextFrameWalk = {};
	}

	bool InSight(const RemoteEdits::Spot& a_spot)
	{
		return InView(a_spot, RE::PlayerCharacter::GetSingleton());
	}

	bool Hosting()
	{
		return hosting;
	}

	OwnFrameMove MoveOwnFrame(RE::TESObjectREFR* a_frame, const RemoteEdits::Spot& a_at, float a_heading, bool a_ontoPlayer, const char* a_why)
	{
		if (!a_frame || a_frame->IsDeleted()) {
			return OwnFrameMove::kLeft;
		}
		if (!InView(a_at, RE::PlayerCharacter::GetSingleton())) {
			return OwnFrameMove::kNotYet;
		}
		const auto ours = FrameOursOf(a_frame);
		if (!ours.found || !ours.frame || ours.off || ours.inUse) {
			REX::INFO("NpcSync: our frame {:08X}, {}, is left where it stands (found={} frame={} off={} inUse={})", a_frame->GetFormID(), a_why, ours.found, ours.frame, ours.off, ours.inUse);
			return OwnFrameMove::kLeft;
		}
		const auto id = a_frame->GetFormID();
		const float distance = RemoteEdits::Distance(ours.at, a_at);  // NaN in another place
		// Nudged only within the cell it is kept in: one nudged over a cell's edge stays kept in the cell it left (and is
		// unloaded, and shared no more, with it). Brought otherwise, into the cell of the spot (BringFrame).
		const bool nudge = ours.loaded && RemoteEdits::Within(distance, FrameShare::NUDGE_LIMIT) && FrameShare::KeepsCell(ours, a_at);
		if (nudge) {
			PlaceFrame(a_frame, { a_at.x, a_at.y, a_at.z }, a_heading);
			++framesNudged;
			REX::INFO("NpcSync: our frame {:08X}, {}, is moved to ({:.0f},{:.0f},{:.0f}) in {:08X}, {:.0f} units from where it stood; it is kept in cell {:08X}", id, a_why, a_at.x, a_at.y, a_at.z,
				a_at.cell ? a_at.cell : a_at.worldspace, distance, CellIdOf(a_frame));
			return OwnFrameMove::kNudged;
		}
		const auto anchor = AnchorFor(a_at, id);
		if (!anchor && !a_ontoPlayer) {
			return OwnFrameMove::kNoAnchor;  // the spot's cell not loaded yet, say: FrameLoans asks again, up to ANCHOR_WAIT
		}
		if (!anchor) {
			REX::WARN("NpcSync: our frame {:08X}, {}, finds nothing loaded in the cell of ({:.0f},{:.0f},{:.0f}) to be moved onto; moved onto our player, it is kept in our player's cell", id, a_why, a_at.x, a_at.y, a_at.z);
		}
		BringFrame(id, a_at, a_heading, anchor.value_or(0));
		++framesBrought;
		// Where it is kept is read once the console's moves land (FrameLoans, FrameLoan::Landed), not now: it still stands
		// where it stood until they run.
		REX::INFO("NpcSync: our frame {:08X}, {}, is brought to ({:.0f},{:.0f},{:.0f}) in {:08X} (onto {:08X}), {:.0f} units from where it stood", id, a_why, a_at.x, a_at.y, a_at.z, a_at.cell ? a_at.cell : a_at.worldspace,
			anchor.value_or(0), distance);
		return OwnFrameMove::kBrought;
	}

	void OnPlayerPutInMade(std::uint32_t a_container)
	{
		std::scoped_lock l{ putInMadeLock };
		if (putInMade.size() < MAX_MADE_SEEN && std::ranges::find(putInMade, a_container) == putInMade.end()) {
			putInMade.push_back(a_container);
		}
	}

	std::vector<std::uint32_t> OwnParkedFrames()
	{
		std::vector<std::uint32_t> out;
		for (const auto& [id, track] : owned) {
			if (const auto frame = FrameRef(id); frame && (usedFrames.contains(id) || ParkedSuits::Mine(frame))) {
				out.push_back(id);
			}
		}
		return out;
	}

	FrameShare::Ours FrameFacts(RE::TESObjectREFR* a_frame)
	{
		return FrameOursOf(a_frame);
	}

	RemoteEdits::Spot StandsAt(const RE::TESObjectREFR* a_frame)
	{
		return SpotOf(a_frame);
	}

	bool InFrame(const RE::TESObjectREFR* a_frame)
	{
		return FrameInUse(a_frame);
	}

	bool OwnMadeFrameAt(std::uint32_t a_base, const RemoteEdits::Spot& a_spot, float a_radius)
	{
		// The frames the last walk found standing loaded (within FRAME_WALK_INTERVAL): a copy is placed only in view. Asked
		// every frame for each frame copy: the spot first, and the rest (FrameOursOf walks the actors) only of one near it.
		for (const auto local : standingMade) {
			const auto frame = MadeFrameRef(local);
			const auto base = frame ? frame->GetObjectReference() : nullptr;
			if (!base || base->GetFormID() != a_base || !RemoteEdits::Within(RemoteEdits::Distance(SpotOf(frame), a_spot), a_radius) || RemotePlayers::OnItsWayOut(frame)) {
				continue;
			}
			if (FrameShare::StandsFor(FrameOursOf(frame), FrameLoans::LentOut(local))) {
				return true;  // a copy of ours, one on its way out, or one lent to a friend never stands for theirs
			}
		}
		return false;
	}

	std::string DescribeGear(std::uint32_t a_refId)
	{
		auto local = LocalId(a_refId);
		auto actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
		if (!actor) {
			actor = SaveGuard::LookUp<RE::Actor>(a_refId);
		}
		if (!actor) {
			return "error: no such actor";
		}
		const auto sid = SessionId(actor->GetFormID());
		const auto list = [](const std::vector<std::uint32_t>& a_items) {
			std::string out;
			for (const auto item : a_items) {
				out += std::format("{}{:08X}", out.empty() ? "" : ",", item);
			}
			return out.empty() ? std::string("-") : out;
		};
		const auto carried = Equipment::ReadCarried(actor);
		std::string out = std::format("sid={:08X} local={:08X} owner={} dead={} worn={} carried={}", sid, actor->GetFormID(), sid ? OwnerOf(sid) : 0, actor->IsDead(false),
			list(Equipment::Read(actor)), carried ? list(*carried) : std::string("?"));
		// The items that carry its own outfit's mark: with none, the engine rolls its outfit again (RolledGear.h).
		out += std::format(" outfit={:08X} marked={}", Equipment::OutfitId(actor), list(Equipment::ReadOutfitMarked(actor)));
		for (const auto& item : Equipment::ReadMods(actor)) {
			out += std::format(" mods[{:08X}]=", item.item);
			for (const auto& mod : item.mods) {
				out += std::format("{:08X},", mod.mod);
			}
		}
		if (const auto report = knownRolled.find(sid); sid != 0 && report != knownRolled.end()) {
			const auto given = givenBook.Of(sid, GivenTo(actor));
			// match: a dressing would change nothing on it now and it wears what its owner's does but where a rule says otherwise
			// (Equipment::RolledMatch), else what differs; unloaded: it has no 3D, so it is not dressed (the rig's
			// tools/rig/gearcmp.sh says so rather than read it as a match). A friend's companion is matched as it is lent its gear
			// (Equipment::CompanionMatch); any other copy not dressed to its owner's roll keeps its own (a settler, our companion),
			// and RolledMatch would call it a match it never is, so it says "own".
			const bool lent = !LoanEnds(actor, sid);  // a friend's companion, the host's settler
			const auto loan = loans.find(sid);
			const auto differs = lent ? Equipment::CompanionMatch(actor, loan != loans.end() ? &loan->second : nullptr, report->second.items, true) :
			                                        Equipment::RolledMatch(actor, report->second, given);
			const auto match = !actor->Get3D()                                       ? std::string("unloaded") :
			                   !lent && !RolledDressable(actor, sid)                ? std::string("own") :
			                   differs                                               ? std::format("no ({})", *differs) :
			                                                                           std::string("yes");
			// unrolled: the owner's items the copy's lists can't give (picked up or given in play there), never given here.
			std::string counts;
			for (const auto& entry : report->second.counts) {
				counts += std::format("{}{:08X}x{}", counts.empty() ? "" : ",", entry.item, entry.count);
			}
			out += std::format(" | owner's (player {}): worn={} carried={} counts={} unrolled={} dressable={} givenUp={} match={}", report->second.playerId, list(report->second.items),
				list(report->second.carried), counts.empty() ? std::string("-") : counts, list(Equipment::RolledUnrolled(actor, report->second)), RolledDressable(actor, sid),
				!rolledBook.May(sid), match);
		} else if (const auto gear = knownGear.find(sid); sid != 0 && gear != knownGear.end()) {
			out += std::format(" | owner's: worn={} (no rolled gear said)", list(gear->second));
		}
		return out;
	}

	std::string DescribePair(RE::Actor* a_actor, RE::Actor* a_other)
	{
		const auto side = [](RE::Actor* a_one, RE::Actor* a_two) {
			const auto process = a_one->currentProcess;
			const auto target = a_one->currentCombatTarget.get();
			return std::format("{:08X} hostileTo={} detects={} inCombat={} target={:08X} group={} level={} puppet={} niFlags={:08X} boolFlags={:08X} moreFlags={:08X} owner={}", a_one->GetFormID(), a_one->GetHostileToActor(a_two), DetectionLevel(a_one, a_two), a_one->IsInCombat(),
				target ? target->GetFormID() : 0, a_one->GetCombatGroup() != nullptr, process ? static_cast<int>(process->processLevel) : -1, Puppets::IsPuppet(a_one), a_one->niFlags.flags,
				a_one->boolFlags.underlying(), a_one->moreFlags, Owner(SessionId(a_one->GetFormID())));
		};
		return std::format("{} | {}", side(a_actor, a_other), side(a_other, a_actor));
	}

	std::string DescribeMirror(std::uint32_t a_refId)
	{
		if (const auto frame = FrameRef(a_refId)) {
			const auto space = SpaceOf(frame);
			const auto sent = sentFrames.find(a_refId);
			return std::format("frame owner={} owned={} standing={} used={} loaded={} off={} created={} ours=({:.0f},{:.0f},{:.0f}) heading={:.2f} cell={:08X} ws={:08X} sent={} {}", OwnerOf(a_refId), owned.contains(a_refId),
				standingFrames.contains(a_refId), usedFrames.contains(a_refId), frame->Get3D() != nullptr, frame->IsDisabled(), frame->IsCreated(), frame->data.location.x, frame->data.location.y, frame->data.location.z, frame->data.angle.z,
				space.first, space.second, sent != sentFrames.end(), ParkedSuits::DescribeFrame(frame));
		}
		const auto it = mirrors.find(a_refId);
		const auto actor = LoadedActor(a_refId);
		std::string out = std::format("owner={} owned={} mirror={} loaded={}", OwnerOf(a_refId), owned.contains(a_refId), it != mirrors.end(), actor != nullptr);
		// Its roll here, and the one its owner's game reported (NpcRoll.h).
		if (actor) {
			out += " ours: " + Rolls::Describe(actor);
		}
		if (const auto theirs = rolls.Find(a_refId)) {
			out += std::format(" theirs: player={} level={} legendary={} original={:08X} templates=", theirs->playerId, theirs->level, (theirs->flags & Protocol::NpcIdentity::kLegendary) != 0, theirs->originalBase);
			for (std::size_t i = 0; i < theirs->templates.size(); ++i) {
				out += std::format("{}{:08X}", i ? "," : "", theirs->templates[i]);
			}
			out += std::format(" factions={} due={}", theirs->factions.size(), rolls.IsDue(a_refId));
		}
		// The seat its owner's game told of, and our copy's way into it (StepSeat).
		if (const auto seat = seatCopies.SeatOf(a_refId)) {
			const auto ours = it != mirrors.end() ? it->second.seat.search.ref.get() : RE::NiPointer<RE::TESObjectREFR>{};
			out += std::format(" seat={:08X}/{:08X} ourSeat={:08X} seatHeld={} seatTries={}", seat->ref, seat->base, ours ? ours->GetFormID() : 0, it != mirrors.end() && it->second.seat.held,
				it != mirrors.end() ? it->second.seat.tries : 0);
		}
		if (actor) {
			const auto in = Puppets::FurnitureOf(actor);
			out += std::format(" sitsIn={:08X}", in ? in->GetFormID() : 0);
		}
		if (it == mirrors.end()) {
			if (actor) {
				out += " " + DescribeAi(actor) + " " + DescribeFight(actor);
			}
			return out;
		}
		const auto& m = it->second;
		out += std::format(" registered={} snapshots={} delayMs={:.0f} fellBack={} held={}", m.registered != nullptr, m.snapshots.size(), m.delayMs, m.fellBackAt.has_value(), m.heldAt.has_value());
		if (!m.snapshots.empty()) {
			const auto& s = m.snapshots.back();
			const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - s.received).count();
			out += std::format(" lastAgeMs={} state=({:.0f},{:.0f},{:.0f}) cell={:08X} ws={:08X}", age, s.state.x, s.state.y, s.state.z, s.state.cell, s.state.worldspace);
			if (actor) {
				const auto space = SpaceOf(actor);
				out += std::format(" ours=({:.0f},{:.0f},{:.0f}) ourCell={:08X} ourWs={:08X} dist={:.0f} dead={}", actor->data.location.x, actor->data.location.y, actor->data.location.z, space.first, space.second, actor->data.location.GetDistance({ s.state.x, s.state.y, s.state.z }), actor->IsDead(false));
			}
		}
		if (actor && m.registered == actor) {
			out += " " + Puppets::Describe(actor);
		}
		if (actor) {
			out += " " + DescribeAi(actor);
		}
		return out;
	}

	std::uint32_t Owner(std::uint32_t a_refId)
	{
		return OwnerOf(a_refId);
	}

	bool Mirrored(std::uint32_t a_refId)
	{
		return mirrors.contains(a_refId);
	}

	std::uint32_t SessionId(std::uint32_t a_formId)
	{
		if (Protocol::IsSpawnRef(a_formId)) {
			return Spawns::IdOf(a_formId);
		}
		return Protocol::IsShareableRef(a_formId) ? a_formId : 0;
	}

	std::uint32_t LocalRef(std::uint32_t a_sessionId)
	{
		return LocalId(a_sessionId);
	}

	bool ActsHere(std::uint32_t a_sessionId)
	{
		const auto local = LocalId(a_sessionId);
		const auto actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
		if (!actor) {
			return false;
		}
		const auto now = Clock::now();
		// IsRegistered, not IsPuppet: IsPuppet is true only for players' stand-ins, so every mirrored NPC read as acting here
		// and its runner's blows on our stand-in were all ignored (the rig, 2026-12-05: taken=0 ignored=27 from a host's raider)
		bool                           puppet = Puppets::IsRegistered(actor);
		std::optional<Clock::duration> sincePuppet;
		if (const auto it = mirrors.find(a_sessionId); puppet && it != mirrors.end() && it->second.registered == actor && it->second.registeredAt) {
			sincePuppet = now - *it->second.registeredAt;
		} else if (const auto since = !puppet ? savedPuppets.Held(a_sessionId, OwnerOf(a_sessionId), now) : std::nullopt) {
			// Let go of for a save and not mirrored again yet: it never acted (PlayerHits::SavedPuppets).
			puppet = true;
			sincePuppet = now - *since;
		}
		return PlayerHits::ActsHere(puppet, sincePuppet);
	}

	std::string Describe()
	{
		const auto puppeted = std::ranges::count_if(mirrors, [](const auto& a_entry) { return a_entry.second.registered != nullptr; });
		const auto delays = mirrors | std::views::transform([](const auto& a_entry) { return static_cast<int>(a_entry.second.delayMs); });
		const auto minDelay = mirrors.empty() ? 0 : std::ranges::min(delays);
		const auto maxDelay = mirrors.empty() ? 0 : std::ranges::max(delays);
		const auto ownedFrames = std::ranges::count_if(owned, [](const auto& a_entry) { return FrameRef(a_entry.first) != nullptr; });
		const auto sharedMade = std::ranges::count_if(owned, [](const auto& a_entry) { return Protocol::IsSpawnRef(a_entry.first) && MadeFrameRef(Spawns::LocalOf(a_entry.first)) != nullptr; });
		// fallbackWhy: elsewhere/silent/far (NpcPlace::Lost); hands: changes of hands/within 10 s of the last (NpcHands.h);
		// snapBacks: jumps of a body's length or more as a copy is mirrored again, and the longest; holds: copies held
		// still while their owner's game was stopped by a menu/of them let go after all, and the longest hold in seconds.
		return std::format("npcs: owned={} fast={} mirrored={} puppeted={} known={} talkingTo={:08X} conversations={} talksRefused={}/{} fallbacks={} fallbackWhy={}/{}/{} fallbacksPaused={} snapBacks={} snapMax={:.0f} holds={}/{} holdMax={:.1f} holdsForLoad={} hands={}/{} ownedBlocked={} fightStandIns={} brought={}/{} switchedOn={}/{} handOffs={}/{} friendlyHandOffs={}/{} handOffsBackedOff={}/{} pauseHandOffs={} pausedFor={:.1f} delayMs={}-{} gear={}/{} rolls={}/{}/{}/{}/{} refusals={} gaveUp={}/{} cmds={}/{} busy={} rereg={} released={} keptOffStory={} notBroughtOwnerFar={} notBroughtBusy={} notBroughtOverOwnerFar={} frames={}/{} framesMade={}/{}/{} framesWaiting={} frameStates={} framesMoved={}/{} ghostsCleared={} commandBench={:08X} commanding={} settlerTakeovers={} spawnFights={} effectHolds={}/{}/{}/{}/{}/{}/{} actorMods={}/{}/{}/{}/{} modsNoScript={} framesNotShown={}", owned.size(),
			fastNpcs, mirrors.size(), puppeted, owners.size(), talkingTo, conversations, talksRefused, talksForced, localFallbacks, fallbackWhy[std::to_underlying(NpcPlace::Lost::kElsewhere)], fallbackWhy[std::to_underlying(NpcPlace::Lost::kSilent)],
			fallbackWhy[std::to_underlying(NpcPlace::Lost::kFar)], fallbacksPaused, snapBacks, snapBackMax, holds, holdsRanOut, holdMax, holdsForLoad, hands.Changes(), hands.Quick(), ownedBlocked.size(), fightingStandIns,
			broughtOver, broughtIn, switchedOn, switchedOnParents, handOffs, handOffsCameBack, friendlyHandOffs, friendlyCameBack, handOffBook.BackedOffCount(), handOffsExcused, pauseHandOffs, std::chrono::duration<float>(stoppedFor).count(), minDelay, maxDelay, gearSent, gearApplied, rollsSent, rolls.Size(), rollsWritten, rollsKept, factionsSet, claimBook.Refusals(), switchOns.GaveUp(), bringIns.GaveUp(), meter.Last(), meter.Most(), meter.BusyFrames(), meter.Registrations(), meter.Releases(),
			keptOffStory, notBroughtOwnerFar, notBroughtBusy, notBroughtOverOwnerFar, ownedFrames, standingFrames.size(), sharedMade, standingMade.size(), usedMade.size(), madeWaiting, frameStates, framesNudged, framesBrought, ghostsCleared, commandBench, commanding.size(), settlerTakeovers, claimBook.SpawnFights(), effectHolds, effectHold.Size(), effectsBooked, EffectWatch::Activations(), EffectWatch::TerminalActors(), EffectWatch::Hacks(), EffectWatch::Effects(), modWork.size(), modsGiven, modChanges, modsRefused, modsGaveUp, modNoScript.size(), framesNotShown) +
		       // gearRolled: copies dressed to their owner's roll (RolledGear.h): dressings that changed something/items taken/given/copies left to
		       // their own gear (a companion's, a settler's)/given up on/looks that found a dressed copy changed since by the engine (CheckRolled).
		       // dressEquips: the copies' dressings' equips and unequips without the engine's sound/with it (the equip manager refused one).
		       // waitingKept: our companions kept, told to wait, once unloaded here (KeepWaiting); companionClaims: companions we ran
		       // already, claimed again as companions (NpcClaims::Book::Offer).
		       // companionGear: items lent to copies of friends' companions/given back/of their own put away/loans now/loans whose copy was gone/lent items taken
		       // from our copies, never lent again/lent copies dressed again (CompanionGear.h, CheckLoans).
		       // takeoverFights: copies taken over mid-fight whose fight we started; regenHolds: their regen held/till their AI joined the fight/ran out (TakeoverFight.h).
		       std::format(" gearRolled={}/{}/{}/{}/{}/{} dressEquips={}/{} downKept={} waitingKept={} companionClaims={} companionGear={}/{}/{}/{}/{}/{}/{} takeoverFights={} regenHolds={}/{}/{}", rolledDressings, rolledTaken, rolledGiven, rolledOwn,
				   rolledBook.GaveUp(), rolledUndone, Equipment::DressingEquips().first, Equipment::DressingEquips().second, downKept, waitingKept, claimBook.CompanionUpgrades(),
				   loanLends, loanGivenBack, loanPutAway,
				   std::ranges::count_if(loans, [](const auto& a_loan) { return !a_loan.second.Empty(); }), loansLost,
				   std::ranges::fold_left(loans, std::size_t{ 0 }, [](std::size_t a_sum, const auto& a_loan) { return a_sum + a_loan.second.taken.size(); }),
				   loansRedressed, takeoverFights, regenHeld, regenJoined, regenRanOut) +
		       // names: names our game reported/put on our references (SyncNames).
		       std::format(" npcNames={}/{}", namesSaid, namesPut) +
		       // npcSeats: seats of ours told/of friends' heard/copies that got in/left beside theirs/stood up; kept: seats known of friends' now.
		       std::format(" npcSeats={}/{}/{}/{}/{} npcSeatsKept={}", seatsTold, seatsHeard, seatsEntered, seatsMissed, seatsLeft, seatCopies.Size()) +
		       // talkReplays: our Es on copies played again once ours/granted ones not played (TalkReplay.h).
		       // companionWaits: our companion's claims held back while a friend talks to it, each stretch once.
		       std::format(" companionWaits={} talkReplays={}/{}", companionWaits, talkReplays, talkReplaysDropped);
	}
}
