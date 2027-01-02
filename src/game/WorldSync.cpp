#include "game/Trades.h"
#include "game/WorldSync.h"
#include "game/ConsoleQueue.h"
#include "game/OurActs.h"

#include "Config.h"
#include "MainThread.h"
#include "game/CopyDown.h"
#include "game/CopyKill.h"
#include "game/FrameLoans.h"
#include "game/CopyRevive.h"
#include "game/CopyWatch.h"
#include "game/DamageHold.h"
#include "game/Dialogue.h"
#include "game/DeathReports.h"
#include "game/BenchWatch.h"
#include "game/AmbushShare.h"
#include "game/BlockerShare.h"
#include "game/CombatReactions.h"
#include "game/CompanionRules.h"
#include "game/Companions.h"
#include "game/DoorShare.h"
#include "game/EffectWatch.h"
#include "game/EnableParents.h"
#include "game/BaseScripts.h"
#include "game/EventTap.h"
#include "game/Encounters.h"
#include "game/Drops.h"
#include "game/Gifts.h"
#include "game/KillMoveSync.h"
#include "game/LairDoors.h"
#include "game/Equipment.h"
#include "game/FloraShare.h"
#include "game/ForeignScene.h"
#include "game/FoundDead.h"
#include "game/GameStop.h"
#include "game/HandOverWord.h"
#include "game/HealthShare.h"
#include "game/Hud.h"
#include "game/InventoryNow.h"
#include "game/ItemCopies.h"
#include "game/KillBlasts.h"
#include "game/LiftRules.h"
#include "game/Lifts.h"
#include "game/LinkedTargets.h"
#include "game/LogPace.h"
#include "game/LootScope.h"
#include "game/LocTypeAliases.h"
#include "game/LootSync.h"
#include "game/MachineShare.h"
#include "game/Destructibles.h"
#include "game/MovedObjects.h"
#include "game/PlannedQuests.h"
#include "game/StoryShare.h"
#include "game/SessionDeaths.h"
#include "game/WentBack.h"
#include "game/StartHold.h"
#include "game/StartHolds.h"
#include "game/NpcHold.h"
#include "game/NpcSync.h"
#include "game/Official.h"
#include "game/LoadElevators.h"
#include "game/OpenMenus.h"
#include "game/PendingContainers.h"
#include "game/QuestStageLayout.h"
#include "game/QuestStart.h"
#include "game/QuestSync.h"
#include "game/QuestTally.h"
#include "game/PlacedScenes.h"
#include "game/Puppets.h"
#include "game/RackDisplays.h"
#include "game/RaidSettlements.h"
#include "game/RaidWard.h"
#include "game/RemoteEdits.h"
#include "game/RemotePlayers.h"
#include "game/RiderStrikes.h"
#include "game/SaveGuard.h"
#include "game/GearRecord.h"
#include "game/ResyncRecord.h"
#include "game/ShareRecord.h"
#include "game/Papyrus.h"
#include "game/ParkedSuits.h"
#include "game/Party.h"
#include "game/ScriptDoors.h"
#include "game/SharedGates.h"
#include "game/SpawnHealths.h"
#include "game/Spawns.h"
#include "game/Storage.h"
#include "game/StorageGuard.h"
#include "game/Story.h"
#include "game/TellGate.h"
#include "game/Traps.h"
#include "game/WeaponFire.h"
#include "game/UnrunBlows.h"
#include "game/WorkshopSync.h"
#include "net/PlayerHitRules.h"
#include "Text.h"
#include "trace/Mark.h"

namespace WorldSync
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using Protocol::IsShareableRef;

		// What waits for its reference to load is applied when the game says it loaded (refLoadInbox), with
		// a full pass when the player comes out of a loading screen or changes cell. A slow sweep of a few
		// entries at a time catches anything else (a reference that loaded before its change came).
		constexpr auto        SWEEP_INTERVAL = 2s;
		constexpr std::size_t SWEEP_ENTRIES = 256;

		// Every actor known to be dead this session (and whether our game may offer to run an NPC: SessionDeaths),
		// and the deaths we still have to kill locally (they weren't loaded when we heard about them, or the
		// reporter's position is still on its way), judged by where each reporter is as their states reach us.
		SessionDeaths::Ledger dead;
		DeathReports::Book    reports{ [](std::uint32_t a_player) -> std::optional<RemoteEdits::Spot> {
			const auto state = RemotePlayers::LastStateOf(a_player);
			return state ? std::optional{ RemoteEdits::SpotOf(*state) } : std::nullopt;
		} };

		// Game events can arrive on any thread, so sinks only queue IDs; Frame() does the work.
		std::mutex                 inboxLock;
		std::vector<std::uint32_t> deathInbox;
		// Deaths in deathInbox an actor dealt, and that actor (our player's own ID for theirs). Whether the kill is our
		// player's is decided in Frame(), where who runs what can be read (CopyHealth::Credited).
		using Killers = std::unordered_map<std::uint32_t, std::uint32_t>;
		Killers killInbox;
		// NPCs that began to fall (the engine's dying event, which comes as the fall starts and the death event at its end),
		// and who killed them, the same way: ReportFalling.
		std::vector<std::uint32_t> dyingInbox;
		Killers                    dyingKillers;
		constexpr std::size_t      MAX_DYING = 256;
		// NPCs we run whose last health a friend's blow took (ApplyRemoteDamage), by our game's own id (a spawn's too): the
		// kill is that friend's, and our report of the death names them (Protocol::ActorDeath::killerId). The first blow
		// that fells one stands, and counts for nothing after NpcHold::FriendsBlows::KEEP.
		NpcHold::FriendsBlows friendsBlows;
		std::uint32_t         friendsKills = 0;  // deaths our game reported as a friend's kill (`net status`)
		std::uint32_t         friendsDowns = 0;  // protected or essential NPCs a friend's blow knocked down here (TakeDamage)
		// Deaths of protected or essential NPCs here, said with their killer (DeathWatcher): the game lets only the player kill
		// a protected one, and nobody an essential one.
		std::atomic<std::uint32_t> protectedDeaths{ 0 };
		// Our copies of friends' spawns whose last health a report of their owner's game took (TrySetHealth), and when, by
		// our game's own id: one that then dies with nobody named died of its owner's word, and its owner's game reports
		// it (NpcHold::ReportCopyDeath). An entry goes when a later report gives it health again, at its death, and after
		// FRIENDS_BLOW_KEEP.
		std::unordered_map<std::uint32_t, Clock::time_point> ownersLastWord;
		constexpr auto                                       FRIENDS_BLOW_KEEP = std::chrono::seconds(30);
		// Deaths of NPCs our game made at runtime (whether the player caused them, and whether the death event names who
		// did): Frame asks Spawns which are shared.
		struct RuntimeDeath
		{
			std::uint32_t local = 0;
			bool          byPlayer = false;
			bool          killerNamed = false;
		};
		std::vector<RuntimeDeath> runtimeDeathInbox;
		constexpr std::size_t                       MAX_RUNTIME_DEATHS = 256;
		// NPCs our game made at runtime that began to fall (their dying events): our own spawns are reported dead then
		// (ReportRuntimeFalling), as ReportFalling does for the plugins' NPCs we run.
		struct RuntimeDying
		{
			std::uint32_t local = 0;
			bool          byPlayer = false;
			bool          killerNamed = false;  // the dying event names who killed it
		};
		std::vector<RuntimeDying> runtimeDyingInbox;
		// Our spawns reported at their fall: their death events are not reported again.
		NpcHold::SpawnFalls spawnFalls;
		// Actors whose 3D loaded (true) or unloaded (false), in order (the host checks them for deaths no event reported).
		std::vector<std::pair<std::uint32_t, bool>> loadInbox;
		// Every shareable reference whose 3D loaded (any kind: containers, loose items and doors too), for
		// what waits for it to load.
		std::vector<std::uint32_t> refLoadInbox;
		std::atomic<std::uint32_t>        playerKills{ 0 };  // anything the player killed, shared or not
		std::mutex                        killXpLock;
		float                             killXp = 0.0f;  // our player's XP the engine's kills gave since the last take (NoteKillXp)
		// Hits by an actor (our player's, or any other's) on NPCs every game has. Which are ours to report is decided
		// in Frame(), where who runs what can be read (CopyHealth::Judge).
		struct Hit
		{
			std::uint32_t target = 0;
			std::uint32_t cause = 0;
			CopyHealth::Blow blow;                // what it was (CopyHealth::OwnersToDeal, its explosion judged in Frame)
			std::uint32_t    sourceRef = 0;       // the reference the hit names as its source (CopyWatch::SourceOf)
			float            damage = 0.0f;       // its HitData figure (0: none read): what an unrun NPC's hit took (UnrunBlows)
		};
		constexpr std::size_t MAX_HIT_INBOX = 512;  // other actors' hits a frame (a big fight); our player's are always kept
		std::vector<Hit>      hitInbox;
		// Items the player moved between their inventory and a container or an NPC. Whether one is the
		// session's is decided in Frame(), on the main thread, where the references can be read.
		using Move = LootSync::Move;
		std::vector<Move> lootInbox;
		// Others' takes are in it too (Move::taker), while it holds fewer than this: our player's own are always kept.
		constexpr std::size_t MAX_TAKEN_INBOX = 8192;
		std::uint32_t         takenInboxFull = 0;
		// What no player moved in or out of references our game made at runtime (under inboxLock): a machine's scripts at a
		// container our player built, or anything else (a runtime NPC's gear), told apart on the main thread.
		constexpr std::size_t MAX_SCRIPTED_INBOX = 8192;
		std::vector<Move>     scriptedInbox;
		std::uint32_t         scriptedInboxFull = 0;
		// Main thread: those at our own built containers, summed until they go to the session (MachineShare.h).
		MachineShare::ScriptedMoves scriptedMoves;
		constexpr auto              SCRIPTED_EVERY = 100ms;
		constexpr float             SCRIPTED_NEAR = 3000.0f;  // a friend farther off needs seconds to come to a copy, and the next look sees them
		Clock::time_point           nextScripted{};
		// Above 0 while our own code changes a built container's contents in the call (OwnContainerWork).
		thread_local int ownContainerWork = 0;
		// Inside EngineWorld::Apply: the inventory change being made is another player's, put into our world.
		thread_local int applyingRemote = 0;
		void OnBenchChanged(const RE::TESContainerChangedEvent& a_event);
		void NoteScripted(const RE::TESContainerChangedEvent& a_event);
		void NoteTaken(const RE::TESContainerChangedEvent& a_event);
		bool CanApply();

		// The crafting menus: each reads a settlement's workbench through its gather (Storage.h).
		bool IsCraftingMenu(std::string_view a_name)
		{
			return a_name == "ExamineMenu"sv || a_name == "CookingMenu"sv || a_name == "PowerArmorModMenu"sv || a_name == "RobotModMenu"sv;
		}
		// Trading moves everything through ordinary transfers against the vendor's chest or the vendor
		// (BarterMenu::CompleteTrade), so moves while the barter menu is open (and just after) are trades:
		// vendors and caps are each player's. Set from the menu event's thread.
		constexpr auto          BARTER_TAIL = 1s;
		std::atomic<bool>       bartering{ false };
		std::atomic<Clock::rep> barterClosedAt{ 0 };
		std::atomic<std::uint32_t> barterMoves{ 0 };
		std::vector<std::uint32_t>             pickupInbox;  // base forms picked up from the world
		// Plants our player picked (FloraShare), by reference: reported as pickups in Frame().
		constexpr std::size_t      MAX_HARVEST_INBOX = 64;
		std::vector<std::uint32_t> harvestInbox;
		std::uint32_t              harvestsSent = 0;
		std::uint32_t              harvestsApplied = 0;
		struct StandInHit
		{
			std::uint32_t actor;
			float         damage;
			bool          byPlayer;  // we hit them, rather than an NPC in our world
			std::uint32_t attacker;  // the NPC that hit them (0 when byPlayer)
			CopyHealth::Blow blow{};       // what the blow was (judged in Frame: CopyHealth::PassedToStandIn)
			std::uint32_t    sourceRef = 0;  // the reference the hit names as its source (CopyWatch::SourceOf)
			// What the hit was before the stand-in's armor took its share, for the victim's game to make it a real hit
			// (Protocol::PlayerHit, RealHits): an NPC's only.
			std::uint8_t  kind = Protocol::HitKind::kNone;
			std::uint32_t weapon = 0;
			std::uint32_t explosionBase = 0;
			float         rawDamage = 0.0f;
			std::string   attack;
			std::uint32_t flags = 0;
		};
		std::vector<StandInHit> standInHits;
		std::atomic<bool>       friendlyFire{ false };
		// The session's per-player loot rule (Protocol::SessionRules::perPlayerLoot), the host's, as the welcome said: every game
		// in the session plays by the same one, the host's own included, and our player's own ini value is never read. Kept
		// through a load in the session and a moment disconnected (a move made then is judged by the rule of the session it
		// belongs to), let go as our game leaves the session (OnSessionLeft). The host's switch takes effect from the next
		// session hosted, as its other rules do.
		LootSync::SessionRule   lootRule;

		struct Activation
		{
			std::uint32_t     ref;
			std::uint32_t     base;
			Clock::time_point time{};
			// Where our player's activation found the reference (its pickup's place: PickupReport), read as it happened,
			// before a pickup takes it out of the world.
			std::optional<RemoteEdits::Spot> place{};
		};
		std::vector<Activation> activateInbox;
		// What our player used last since the last frame, by this game's own id (0: nothing): a copy of a friend's spawn too, which
		// no other game knows by it and activateInbox leaves out (ForeignScene::Pressed).
		std::uint32_t pressedInbox = 0;
		// Doors an NPC opened (TESActivateEvent: the door, and the NPC as Activation::base), sorted out in Frame()
		// (DoorShare::WatchesNpcOpen).
		std::vector<Activation> npcDoorInbox;
		std::uint32_t           npcDoorsWatched = 0;

		// Recent local activations and world pickups, matched up in Frame() (either can arrive first).
		constexpr auto          MATCH_WINDOW = 2s;
		std::vector<Activation> recentActivations;
		std::vector<Activation> unmatchedPickups;  // ref unused

		// Doors and lockable things the player used recently. Their open/lock state is reported
		// whenever it changes while watched (lockpicking can take a while, hence the long window).
		constexpr auto WATCH_TIME = 5min;
		constexpr std::size_t MAX_PENDING_HEALTH = 512;  // health reports waiting for their actor to load  // hacking a terminal and walking its menus, or a long lockpick, can take minutes
		struct Watched
		{
			Protocol::RefState lastSent;        // what the session last heard of it from us, or took as where it stands
			Clock::time_point  until;
			bool               quiet = false;  // on watch because it is loaded (DoorShare's poll), not used: its first read isn't reported, and it is read by the poll's sweep only
			bool               used = false;   // the player used it since its state was last sent (or taken as the poll's baseline): it is sent once, changed or not
			bool               held = false;   // a change not reported yet (read too far from it for a friend to take, or paced), kept for when it may go
			DoorShare::Pace    pace;           // how often it was reported lately
		};
		std::unordered_map<std::uint32_t, Watched>           watched;
		std::uint32_t                                        linkedWatched = 0;  // linked refs (a terminal's door) put on watch
		// Every loaded door, and when it was found loaded: by the game's load event (TESObjectLoadedEvent), which names
		// few of them, and by the walk of the attached cells (FindDoors), which names the rest. Read by a sweep every
		// DoorShare::POLL_INTERVAL while it stays loaded, DoorShare::POLL_PER_FRAME a frame: a plain one is put on watch,
		// so what a script does to it is shared as a player's use is. Kept across a load or a disconnect (a door the
		// world keeps loaded fires no new event); one gone from the world is dropped when read.
		std::unordered_map<std::uint32_t, Clock::time_point> loadedDoors;
		std::vector<std::uint32_t>                           doorSweep;  // the loaded doors as the sweep began, read in turn
		std::size_t                                          doorSweepAt = 0;
		Clock::time_point                                    nextDoorPoll{};
		DoorShare::Walk                                      doorWalk;        // the walk of the attached cells for the doors the load event didn't name (FindDoors)
		std::uint32_t                                        doorsFound = 0;  // doors the walk put on the list that no load event had
		std::uint32_t                                        doorsPolled = 0;  // doors put on watch by the poll
		std::uint32_t                                        reportsHeld = 0;  // changes read too far from the thing for a friend to take them, kept for when we are near
		std::uint32_t                                        reportsPaced = 0;  // changes held as the thing was reported DoorShare::REPORT_BURST times lately
		long long                                            doorPollUs = 0, doorPollUsMax = 0;  // the sweep's cost in a frame: the last, the most
		std::uint32_t                                        doorBudgetHits = 0;  // frames whose poll went over DoorShare::POLL_BUDGET: the sweep's rest and the walk left for later
		std::uint32_t                                        refStatesApplied = 0;  // lock/open changes taken from other players
		std::uint32_t                                        blockersOpened = 0;    // invisible walls a friend's game took down, taken down here too (BlockerShare)
		std::uint32_t                                        friendsLocksRefused = 0;  // locks no pick opens, not locked by another player's word: we lack the key (DoorShare::TakesFriendsLock)
		std::unordered_set<std::uint32_t>                    locksRefusedLogged;       // ... each said once in the log
		std::uint32_t                                        unlocksKept = 0;          // friends' locked states not taken over an unlock of ours not said yet (DoorShare::KeepsOurUnlock)
		std::unordered_set<std::uint32_t>                    unlocksKeptLogged;        // ... each said once in the log
		std::uint32_t                                        pressesUnsaid = 0;        // presses on a lock that stayed locked, said to nobody (DoorShare::StaysLocked)
		std::unordered_set<std::uint32_t>                    pressesUnsaidLogged;      // ... each said once in the log
		std::uint32_t                                        blockersReported = 0;  // ... and ours that came down, said to them

		// Activators (buttons, switches, levers) pressed in another player's game are pressed here too, by
		// their stand-in (so our own watcher, which takes only the player's presses, never reports it back).
		std::uint32_t                                          activationsSent = 0, activationsApplied = 0, activationsRefused = 0;
		std::uint32_t                                          refStatesRefused = 0, corpsesMoved = 0;
		std::uint32_t                                          restsReported = 0, restsApplied = 0;  // where corpses came to rest after an early report: sent, taken
		std::uint32_t                                          copyDeathsLeft = 0;  // our copies of friends' spawns that died of their owner's health report: left to its game to report
		constexpr float                                        CORPSE_SLACK = 96.0f;  // a corpse this close to where it fell for the reporter stays put
		constexpr float                                        ACTIVATION_REACH = 1500.0f;  // a button is pressed from arm's length; this allows for lag and a stand-in that is a step behind
		std::unordered_map<std::uint32_t, Protocol::RefState> pendingRefStates;
		// Locks the session went back to, not on again here yet (WentBack::Locks).
		WentBack::Locks                                       wentBackLocks;
		Clock::time_point                                     nextWentBackLook{};
		std::uint32_t                                         wentBackLocked = 0;
		DoorShare::Book                                        refBook;      // what the session last said of each door: a world state's repeats aren't applied again
		TellGate::Gate                                         tellGate;     // no door's state is said, nor noted as said, before the welcome and the session's word
		DoorShare::Refused                                     refusedStates;  // friends' live reports refused as they came, offered again (Frame)
		std::uint32_t                                          refStatesRetaken = 0;  // ... taken later, their stand-in near by then
		struct DoorShares
		{
			bool open = false;    // a player's opening it is shared (DoorShare::SharesOpen)
			bool polled = false;  // every loaded copy is read, for its open state if shared and its lock (DoorShare::Polled)
			bool saysOpen = false;  // one found open is said too, not only one that opens (DoorShare::QuietScript::saysOpen)
		};
		std::unordered_map<std::uint32_t, DoorShares>          opensShared;  // per reference with an open state: what of it is shared
		std::unordered_set<std::uint32_t>                      opensUnlogged;  // ... of them, ones worked out by the poll and not logged (logged once the player uses one)
		std::unordered_set<std::uint32_t>                      doorRefsOut;  // DoorShare::NEVER, by this game's IDs
		bool                                                   doorListResolved = false;

		// Security gates and the like, run by the game's two-state script (SharedGates): their open state is shared as a
		// door's is, and applied here through the script.
		std::unordered_map<std::uint32_t, bool>              gates;         // per loaded activator: whether it is a shared gate
		std::unordered_map<std::uint32_t, std::string_view>  gateScripts;   // per shared gate: the script it runs by (SharedGates::RunningScript)
		std::unordered_map<std::uint32_t, Clock::time_point> gateLoads;     // activators the game loaded in the last moments (SharedGates::LOAD_SETTLE)
		std::unordered_map<std::uint32_t, Clock::time_point> ambushLoads;   // ambush furniture the game loaded in the last moments (AmbushShare::LOAD_SETTLE)
		// Ambush furniture (AmbushShare). What our game said when an NPC it runs came out of one (or lay in one again), what
		// it played of a friend's (opened, reset), and how many graphs refused both spellings of the event.
		std::uint32_t                                        ambushOpensSent = 0, ambushClosesSent = 0, ambushOpened = 0, ambushReset = 0, ambushRefused = 0;
		SharedGates::Applied                                 gatesApplied;  // gates we set from another player's state, until they get there
		std::unordered_set<std::uint32_t>                    gateBasesOut, gateRefsOut;  // SharedGates::NOT_A_WAY and NEVER, by this game's IDs
		std::unordered_set<std::uint32_t>                    gateRefsPolled;             // SharedGates::QUEST_OPENED, by this game's IDs
		Clock::time_point                                    applyingSince{};            // since when remote changes could be applied, without a break
		bool                                                 wasApplying = false;
		std::uint32_t                                        gatesSet = 0, gateReportsHeld = 0, gatePressesLeft = 0;

		// The Mechanist's lair door controls (LairDoors): the loaded ones, read every DoorShare::POLL_INTERVAL, and this
		// game's IDs of the control's base and the two quests (0: Automatron isn't in this game).
		std::unordered_set<std::uint32_t> lairControls;
		LairDoors::Book                   lairBook;
		std::uint32_t                     lairControlBase = 0, lairQuest = 0, lairStoryQuest = 0;
		Clock::time_point                 nextLairLook{};
		std::uint32_t                     lairSaid = 0, lairAsked = 0, lairOpened = 0;  // ours said to the others, ours asked to open for them, and open since

		// Doors only a quest stage opens (ScriptDoors: Vault 114's gear door), and the Prydwen moored at Boston Airport,
		// which a stage enables: the stage is shared, and set here once its door is loaded (the Prydwen's at once).
		ScriptDoors::Book          scriptDoors;
		ScriptDoors::Flight        flight;              // the Prydwen's arrival, when a friend used the terminal
		ScriptDoors::Lift          powerLift;           // the elevator outside ArcJet, while its power is on in the session and not here
		std::array<std::uint32_t, 3> powerRefs{};       // ScriptDoors::POWER's lights on, lights off and panel by this game's IDs
		std::array<std::uint32_t, ScriptDoors::STORY_GATES.size()> storyGateQuests{};  // ScriptDoors::STORY_GATES' quests by this game's IDs
		std::uint32_t              arrivalQuest = 0;    // ScriptDoors::ARRIVAL's quest by this game's ID (0: not in this game)
		std::array<ScriptDoors::StoryDoor, ScriptDoors::STORY_LOCKS.size()> storyDoors;  // the doors a quest's start locks until its scene opens them
		std::array<std::uint32_t, ScriptDoors::STORY_LOCKS.size()>          storyLockRefs{};    // ... by this game's ID (0: not in this game)
		std::array<std::uint32_t, ScriptDoors::STORY_LOCKS.size()>          storyLockQuests{};  // ... and their quests
		// The load elevators a terminal switches on (LoadElevators::ELEVATORS), by this game's IDs (a button 0: not in this game).
		struct ElevatorIds
		{
			std::array<std::uint32_t, LoadElevators::MAX_BUTTONS> buttons{};
			std::uint32_t                                         global = 0, enabler = 0;
		};
		std::array<ElevatorIds, LoadElevators::ELEVATORS.size()>          elevatorIds{};
		std::array<LoadElevators::Place, LoadElevators::ELEVATORS.size()> elevators;
		std::vector<std::uint32_t> scriptDoorQuests;  // ScriptDoors::DOORS[i]'s quest by this game's ID (0: not in this game)
		std::vector<std::uint32_t> scriptDoorRefs;    // ... and its door
		std::vector<std::uint32_t> scriptDoorEffects;  // ... and the effect whose own flight sets the stage here (0: none)
		bool                       scriptDoorsReported = false;  // the host's open ones, since its welcome or the last load
		Clock::time_point          nextDoorLook{};
		std::uint32_t              scriptDoorsSent = 0, scriptDoorsSet = 0, scriptDoorsGaveUp = 0;
		constexpr auto             DOOR_LOOK_INTERVAL = 500ms;

		// Container changes are numbered by the server. Everything before the ledger's next number is in
		// our world already or waits in the loot's queue (its container isn't loaded, or an NPC lives here);
		// changes that came early wait in the ledger for those before them. The session and that number
		// belong to the world rather than the connection, so they are kept in the save (see
		// SaveResyncPoint). The ledger also knows our player IDs in the session (our own changes are in our
		// world already): a reconnect normally gets the old one back (the server knows us by
		// Protocol::Hello::identity), but not while the server still holds the old connection. Session moves
		// it through loads, hellos and welcomes with SessionSteps.
		LootSync::Loot    loot;
		bool              lootFullWarned = false;
		Clock::time_point lootAgedAt{};  // when the wait for living NPCs was last counted (see AgeLoot)
		// When our copies of containers others built were last brought to the book (LootSync's ShowCopies), every COPIES_SHOWN.
		Clock::time_point copiesShownAt{};
		constexpr auto    COPIES_SHOWN = std::chrono::milliseconds(500);

		// Vendors' chests (each faction's merchant container): trading stays in each player's game.
		std::unordered_set<std::uint32_t> vendorChests;

		// Pickups a catch-up (a world state) named, not a live report, until each is done with: a weapon or armor among them
		// is left where it lies (LootScope::CatchUpTakes). A live report of the same item makes it live.
		std::unordered_set<std::uint32_t> catchUpPickups;
		std::uint32_t                     catchUpGearKept = 0;  // weapons and armor a catch-up named, left lying here
		LogPace::Pace                     farPickupLog;         // friends' live pickups not judged near their stand-in (ApplyRemotePickup)
		std::unordered_set<std::uint32_t> pendingPickups;
		// Pending pickups whose item was found in no cell, and since when (see TryApplyPickup).
		std::unordered_map<std::uint32_t, Clock::time_point> pickupUnplacedSince;
		// Every pickup we were told of this session (for how full its history is; see NoticeHistory).
		std::unordered_set<std::uint32_t> pickedUpKnown;
		std::uint64_t                     historyNoticedIn = 0;  // the session the player was told of (once a session)
		std::uint32_t                     personalSkipped = 0;  // pickups of personal or quest items left alone (container changes: loot's)

		// Actors we hit last frame; their resulting health is reported this frame, once the
		// damage has been applied.
		std::unordered_set<std::uint32_t> hitLastFrame;
		// Health values from other players for actors that weren't loaded yet.
		std::unordered_map<std::uint32_t, float> pendingHealth;
		// The last health each NPC's runner told for it (ApplyRemoteHealth), kept while our copy lies dead too: a raised copy takes
		// it (RestoreHeardHealth), as no report comes again until the runner's game hurts the NPC once more.
		std::unordered_map<std::uint32_t, float> heardHealth;
		std::uint32_t                            healthRestored = 0;
		void                                     RestoreHeardHealth(std::uint32_t a_id);
		bool                                     CanApply();
		// ... and for our copies of friends' spawns not heard of, placed or loaded yet, by spawn id (SpawnHealths), tried
		// every SPAWN_HEALTH_RETRY.
		SpawnHealths::Book spawnHealths;
		Clock::time_point  nextSpawnHealthTry{};
		constexpr auto     SPAWN_HEALTH_RETRY = std::chrono::milliseconds(250);
		std::uint32_t      spawnHealthsLate = 0;  // set once the copy stood loaded (`net status`)

		// Events to send. A save or a load can flush loot into it from its own thread when the main thread
		// doesn't come (see main.cpp RunBeforeSaveOrLoad), hence the lock.
		std::mutex                             outgoingLock;
		std::vector<std::vector<std::uint8_t>> outgoing;
		// When what waits (WaitingIds) is tried again.
		RetrySchedule                          retrySchedule{ SWEEP_INTERVAL, SWEEP_ENTRIES };
		std::uint32_t                          loadApplied = 0;  // waiting changes applied as their reference loaded
		std::int64_t                           retryUs = 0, retryUsMax = 0;  // the last and longest retry pass, in microseconds
		std::uint32_t                          applied = 0;
		std::uint32_t                          reported = 0;
		// The host's world is the session's: an actor already dead in it (killed before the session, or
		// while nobody was joined, and saved that way) is dead for everyone, though no death event says so.
		// A joiner's fresh world had bloatflies alive and fighting that the host's save had dead.
		// What our game has loaded is known from its load and unload events. When we host, an actor is
		// checked as it loads, and everything loaded is checked again whenever a session starts or a save
		// is loaded: the bloatflies' corpses had loaded during an earlier session, and nothing loaded them
		// again. An NPC another player's game takes over is checked too (OnActorOwners).
		// Limit: only what is in our game's memory can be checked. Persistent actors always are, and so are
		// those of cells loaded lately; an ordinary NPC of a cell our game hasn't loaded isn't, and lives on
		// in a friend's game until ours loads it (then it dies there too: the server takes our found-dead
		// report over its runner's word, see Server.cpp handleDeath). It can only fight our
		// stand-in where we are, and there our game has it loaded.
		// With everyone on their own story, story characters are left out (FoundDead::Shared).
		std::unordered_set<std::uint32_t>      loadedActors;  // their 3D is loaded, by the events (FoundDead::TrackLoad)
		std::unordered_set<std::uint32_t>      toCheck;       // for a death no event reported, once we can
		bool                                   checkAllLoaded = true;
		std::uint32_t                          foundDead = 0;
		std::uint32_t                          ownStoryDead = 0;  // found dead but left alone: a story character, with everyone on their own story
		NpcHold::Book                          falling;           // dead here as we checked, but falling or just hit by us: left to the death event
		std::uint32_t                          leftToEvent = 0;   // such checks put off

		void Queue(std::vector<std::uint8_t> a_packet)
		{
			std::scoped_lock l{ outgoingLock };
			outgoing.push_back(std::move(a_packet));
		}

		// Our player's raids, as the server was last told them in this session. None: we don't know what it was told (a load took what
		// waited), so they are told again, also when there are none.
		std::optional<std::vector<Protocol::SettlementRaid>> raidsTold;
		constexpr auto                                       RAIDS_EVERY = std::chrono::milliseconds(250);
		Clock::time_point                                    nextRaidsLook{};

		std::vector<std::uint8_t> RaidsPacket(const std::vector<Protocol::SettlementRaid>& a_raids)
		{
			return Protocol::Encode(Protocol::OwnSettlements{ .raids = a_raids, .tellsOwned = false, .tellsRaids = true });
		}

		// Every raid of our player's with its settlers, when that changed: ahead of any death, in the same queue, so the server knows
		// whose a death in one is.
		void TellRaids()
		{
			if (NpcSync::LocalPlayer() == 0) {
				return;
			}
			auto now = RaidSettlements::Told();
			if (now == raidsTold) {
				return;
			}
			Queue(RaidsPacket(now));
			raidsTold = std::move(now);
		}

		void ReportDead(Protocol::ActorDeath a_death)
		{
			if (IsShareableRef(a_death.refId) && RaidSettlements::DiedInOurs(a_death.refId)) {
				a_death.ofRaid = true;  // dead in our world alone (common/RaidBook.h)
				TellRaids();
			}
			// Where the corpse lies, when the engine hands us no finite number for it, is told as unknown (all zero): the
			// server refuses a death with such a spot, and the death is what matters.
			if (!Protocol::InWorld(a_death.x) || !Protocol::InWorld(a_death.y) || !Protocol::InWorld(a_death.z)) {
				a_death.x = a_death.y = a_death.z = 0.0f;
			}
			Queue(Protocol::Encode(a_death, Protocol::MessageType::kReportDeath));
			++reported;
		}

		// A loaded, real (not a stand-in) actor, or nullptr.
		RE::Actor* LoadedActor(std::uint32_t a_refId)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_refId);
			if (!actor || actor->IsDeleted() || actor->IsPlayerRef() || Puppets::IsPuppet(actor) || !actor->Get3D() || !actor->GetParentCell()) {
				return nullptr;
			}
			return actor;
		}

		// The id the wire names one of our actors by: a plugin's reference's own, or the spawn id a runtime NPC is shared
		// under (Spawns: ours, or our copy of a friend's). 0: none.
		std::uint32_t WireId(std::uint32_t a_local)
		{
			return IsShareableRef(a_local) ? a_local : Spawns::IdOf(a_local);
		}

		FoundDead::Npc DescribeDead(RE::Actor* a_actor);

		std::uint32_t                     downNotDead = 0;    // a death event or a found-dead check on one that only went down (not reported)
		std::uint32_t                     essentialHolds = 0;  // deaths heard of for one essential here: held, not applied
		std::uint32_t                     damageReported = 0;  // what our hits took off copies, sent (kReportDamage)
		std::uint32_t                     damageApplied = 0;   // friends' damage taken off NPCs we run (kActorDamaged)
		std::uint32_t                     damageIgnored = 0;   // ... that came for one we don't run (its runner takes it off)
		std::uint32_t                     damageDropped = 0;   // ... dropped for good for any other reason (DamageHold::Why)
		std::uint32_t                     damageLate = 0;      // ... taken off after a hold (DamageHold)
		std::uint32_t                     damageAnswered = 0;     // friends' numbered damage answered as applied (AnswerDamage)
		std::uint32_t                     damageAnsweredInPause = 0;  // of those, applied with the pause menu open (the rig's hits check)
		std::uint32_t                     damageRefusedHere = 0;  // ... answered as refused, for any reason
		// Friends' damage on NPCs we run that can't be taken off yet (DamageHold): a loading screen, the server's word
		// that we run it on its way, the NPC not loaded here yet. Tried again every frame in the world, before the
		// NPC's health is shared.
		DamageHold::Book heldDamage;
		bool             heldInWorld = false;  // whether the last frame could apply (the hold restarts as the world comes back)
		LogPace::Pace    heldDamageLog, droppedDamageLog;
		// Health reports (a friend's, or our own hit's) that go nowhere because the session has the NPC dead, and the
		// deaths told again that killed a copy alive here after all (TakeDeath).
		std::uint32_t healthDropped = 0;
		LogPace::Pace droppedHealthLog;
		LogPace::Pace refStateLog;  // the lock lines of a friend's door state applied here
		std::uint32_t killsRetried = 0;
		std::uint32_t protectionsLifted = 0;  // protected NPCs whose protection was lifted for a reported death's kill
		std::uint32_t protectionsKept = 0;    // protected NPCs left standing: the reported death was nobody's kill we know of
		std::unordered_set<std::uint32_t> protectedKept;  // those, logged once each
		// A reported death's kill made here is watched until our copy lies dead (CopyKill::Book): a kill the engine took as a
		// blow that only knocks down (a ghost of ours, a protected NPC whose override the kill came too late for) left the
		// copy to get up alive while the session had it dead, and nothing tried again (the session reminds a game of a death
		// only when it offers to run or hits the NPC). Tried again every CopyKill::RETRY_AFTER while it stands, as Spawns does
		// for runtime NPCs. With the report each was killed for (its killer lifts a protection again).
		CopyKill::Book                                           killsLanding;
		std::unordered_map<std::uint32_t, DeathReports::Report> killsLandingFor;
		std::uint32_t                                            killsAgain = 0;      // kills made again: the last left it standing
		std::uint32_t                                            killsGivenUp = 0;    // ... and given up (CopyKill::GivesUp)
		std::uint32_t                                            killGhostWaits = 0;  // kills that waited for a ghost of ours to come off
		std::unordered_set<std::uint32_t> essentialHeld;       // those, logged once each

		// Down, and gets up again (SessionDeaths::GetsUp: Dogmeat at the end of his health): alive for the session.
		bool GetsUp(RE::Actor* a_actor)
		{
			return SessionDeaths::GetsUp(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState), IsEssential(a_actor));
		}

		// Dead in our game, not just down (the game's IsDead answers true for one that is down).
		bool DeadHere(RE::Actor* a_actor)
		{
			return a_actor->IsDead(false) && !GetsUp(a_actor);
		}

		// Where an actor of our world is, as players' states name places.
		RemoteEdits::Spot SpotOf(const RE::Actor* a_actor)
		{
			const auto cell = a_actor->GetParentCell();
			const auto& at = a_actor->data.location;
			if (cell && cell->IsInterior()) {
				return { cell->GetFormID(), 0, at.x, at.y, at.z };
			}
			return { 0, cell && cell->worldSpace ? cell->worldSpace->GetFormID() : 0, at.x, at.y, at.z };
		}

		// Where a reference of our world lies, as players' states name places; nothing when it is in no cell (or in an
		// exterior one of no worldspace) or at no position the wire can hold.
		std::optional<RemoteEdits::Spot> PlaceOf(const RE::TESObjectREFR* a_ref)
		{
			const auto cell = a_ref ? a_ref->GetParentCell() : nullptr;
			if (!cell || (!cell->IsInterior() && !cell->worldSpace)) {
				return std::nullopt;
			}
			const auto& at = a_ref->data.location;
			if (!Protocol::InWorld(at.x) || !Protocol::InWorld(at.y) || !Protocol::InWorld(at.z)) {
				return std::nullopt;
			}
			if (cell->IsInterior()) {
				return RemoteEdits::Spot{ cell->GetFormID(), 0, at.x, at.y, at.z };
			}
			return RemoteEdits::Spot{ 0, cell->worldSpace->GetFormID(), at.x, at.y, at.z };
		}

		// Our player's pickup of a_ref, with where the item lay when it has a place (a_place): each friend's game judges it by
		// how near our stand-in is (RemoteEdits::PickupNear). The picker is the server's to name.
		std::vector<std::uint8_t> PickupReport(std::uint32_t a_ref, const std::optional<RemoteEdits::Spot>& a_place)
		{
			Protocol::RefPickedUp report{ .refId = a_ref };
			if (a_place) {
				report.placed = true;
				report.cell = a_place->cell;
				report.worldspace = a_place->worldspace;
				report.position = { a_place->x, a_place->y, a_place->z };
			}
			return Protocol::Encode(report, Protocol::MessageType::kReportPickup);
		}

		std::uint32_t                     storyKillsKept = 0;  // story characters a friend killed away from us: alive here (own story)
		std::unordered_set<std::uint32_t> storyKillsLogged;
		std::uint32_t                     switchedOnToKill = 0;  // off here, on and killed in the reporter's game: switched on to die
		std::unordered_set<std::uint32_t> switchOnTried;
		std::uint32_t                     killsWaitingForStart = 0;  // ... left off instead: a quest of ours that never ran here needs it alive to start
		std::unordered_set<std::uint32_t> waitForStartLogged;
		// The ones on and loaded here held still until a quest that starts at their place has them (StartHold.h).
		StartHold::Book   startHolds;
		Clock::time_point startHoldsLooked{};
		std::uint32_t     startHoldsMade = 0;     // `net status`
		std::uint32_t     startHoldsStarted = 0;  // ... and whose quest started

		// The form ID at a_address + 0x14 (TESForm::formID), the read guarded: a word that isn't a form's address costs a 0,
		// not the game (as RadiantSync reads the game's forced aliases).
		std::uint32_t FormIdAtGuarded(std::uint64_t a_address)
		{
			__try {
				return *reinterpret_cast<const std::uint32_t*>(a_address + 0x14);
			} __except (1) {
				return 0;
			}
		}

		// The form an alias's fill word names: a form's address (how the game holds a unique actor's NPC_) or a form ID; 0 for
		// neither.
		std::uint32_t FormOfWord(std::uint64_t a_word)
		{
			if (a_word >= 0x10000 && (a_word >> 48) == 0) {
				if (const auto id = FormIdAtGuarded(a_word); id != 0 && reinterpret_cast<std::uint64_t>(RE::TESForm::GetFormByID(id)) == a_word) {
					return id;
				}
			}
			if ((a_word >> 32) == 0 && a_word != 0 && RE::TESForm::GetFormByID(static_cast<std::uint32_t>(a_word))) {
				return static_cast<std::uint32_t>(a_word);
			}
			return 0;
		}

		// The reference aliases of the game's own quests, and of those in the host's plan, that name an actor: its unique actor
		// (the NPC_ it was placed as, for one built from a leveled list: Automatron's caravan robots), its forced reference, or the references of a type in a
		// location the quest names (LocTypeAliases.h: Swan). Indexed once a plan, by the NPC_ a unique actor names
		// and the reference the others do (the quests' definitions don't change in play), so a marker's
		// children are looked up without a pass over every quest each (EnableParents::WaitingForStartUnder).
		struct NamingAlias
		{
			std::uint32_t quest = 0;
			std::uint32_t flags = 0;
		};
		struct NamingIndex
		{
			PlannedQuests::ReadFor                                      built;          // for the plan as it is now
			std::unordered_map<std::uint32_t, std::vector<NamingAlias>> byUniqueActor;  // by the NPC_
			std::unordered_map<std::uint32_t, std::vector<NamingAlias>> byForced;       // by the reference
			LocTypeAliases::Index                                       byLocType;      // by the reference
		};
		NamingIndex namingIndex;

		// The reference a forced alias's fill word names: a reference's address, its form ID or its handle; 0 for none.
		std::uint32_t ForcedRefOfWord(std::uint64_t a_word)
		{
			if (const auto id = FormOfWord(a_word); id != 0) {
				return id;
			}
			if (a_word != 0 && (a_word >> 32) == 0) {
				const auto          word = static_cast<std::uint32_t>(a_word);
				RE::ObjectRefHandle handle;
				std::memcpy(&handle, &word, sizeof(word));
				if (const auto ref = handle.get()) {
					return ref->GetFormID();
				}
			}
			return 0;
		}

		// The references of a_ref's type in the location it names, when it takes one so and the location is one the plugin names (not
		// one its quest is started with, which only its start knows); none otherwise.
		std::vector<std::uint32_t> RefsOfLocType(const RE::TESQuest& a_quest, const RE::BGSRefAlias& a_ref)
		{
			std::vector<std::uint32_t> refs;
			const auto                 type = FormOfWord(a_ref.fillData.data[1]);
			if (a_ref.fillType != LocTypeAliases::REF_BY_LOC_TYPE || type == 0) {
				return refs;
			}
			const auto locationAlias = static_cast<std::uint32_t>(a_ref.fillData.data[0]);
			for (const auto alias : a_quest.aliases) {
				const char* kind = alias && alias->aliasID == locationAlias ? alias->QType().c_str() : nullptr;
				if (!kind || std::string_view{ kind } != RE::BGSLocAlias::TYPE || alias->fillType != LocTypeAliases::LOC_SPECIFIC) {
					continue;
				}
				const auto place = static_cast<const RE::BGSLocAlias*>(alias)->forcedLoc;
				if (!place) {
					break;
				}
				for (const auto& special : place->specialRefs) {
					if (special.type && special.type->GetFormID() == type && special.refData.refID != 0) {
						refs.push_back(special.refData.refID);
					}
				}
				break;
			}
			return refs;
		}

		const NamingIndex& Naming()
		{
			const auto revision = StoryShare::Revision();
			if (!namingIndex.built.Stale(revision)) {
				return namingIndex;
			}
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return namingIndex;
			}
			namingIndex = {};  // the plan's quests may be others than the last time
			namingIndex.built.Read(revision);
			for (const auto quest : handler->GetFormArray<RE::TESQuest>()) {
				if (!quest || !PlannedQuests::Counts(Official::IsOfficialForm(quest), StoryShare::Shares(quest->GetFormID()))) {
					continue;
				}
				for (const auto alias : quest->aliases) {
					const char* type = alias ? alias->QType().c_str() : nullptr;
					if (!type || std::string_view{ type } != RE::BGSRefAlias::TYPE) {
						continue;
					}
					const auto ref = static_cast<const RE::BGSRefAlias*>(alias);
					const auto word = ref->fillData.data[0];
					const NamingAlias entry{ quest->GetFormID(), alias->flags.underlying() };
					if (ref->fillType == static_cast<std::uint16_t>(RE::BGSRefAlias::FILL_TYPE::kUniqueActor)) {
						if (const auto npc = FormOfWord(word); npc != 0) {
							namingIndex.byUniqueActor[npc].push_back(entry);
						}
					} else if (ref->fillType == static_cast<std::uint16_t>(RE::BGSRefAlias::FILL_TYPE::kForced)) {
						if (const auto id = ForcedRefOfWord(word); id != 0) {
							namingIndex.byForced[id].push_back(entry);
						}
					} else if (auto refs = RefsOfLocType(*quest, *ref); !refs.empty()) {
						namingIndex.byLocType.Add(entry.quest, entry.flags, std::move(refs));
					}
				}
			}
			std::size_t unique = 0;
			std::size_t forced = 0;
			for (const auto& [npc, aliases] : namingIndex.byUniqueActor) {
				unique += aliases.size();
			}
			for (const auto& [id, aliases] : namingIndex.byForced) {
				forced += aliases.size();
			}
			REX::INFO("WorldSync: the game's own quests and the plan's name {} actor(s) by unique actor ({} aliases), {} reference(s) by forced alias ({} aliases) and {} by type in a location ({} aliases)",
				namingIndex.byUniqueActor.size(), unique, namingIndex.byForced.size(), forced, namingIndex.byLocType.Refs(), namingIndex.byLocType.Aliases());
			return namingIndex;
		}

		// A quest of the game's own, or of the host's plan, that has never run here and needs the actor alive to start (RemoteEdits::KillWaitsForStart),
		// or null.
		// a_wanted(quest): only such a quest counts.
		template <class Wanted>
		RE::TESQuest* StartWaitingFor(RE::Actor* a_actor, Wanted&& a_wanted)
		{
			const auto& index = Naming();
			const auto  leveled = a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraLeveledCreature>() : nullptr;
			const auto  base = a_actor->GetObjectReference();
			const auto  placedAs = leveled && leveled->originalBase ? leveled->originalBase->GetFormID() : base ? base->GetFormID() : 0u;
			const auto  questWaits = [&](std::uint32_t a_quest, std::uint32_t a_flags) -> RE::TESQuest* {
				if (const auto quest = a_wanted(a_quest) ? RE::TESForm::GetFormByID<RE::TESQuest>(a_quest) : nullptr) {
					const auto flags = quest->data.flags;
					if (RemoteEdits::KillWaitsForStart({ .flags = a_flags,
							.running = (flags & StageLog::QUEST_RUNNING) != 0,
							.anyStageDone = !QuestStageLayout::Done(quest).empty(),
							.completed = (flags & StageLog::QUEST_COMPLETED) != 0 })) {
						return quest;
					}
				}
				return nullptr;
			};
			const auto waits = [&](const std::vector<NamingAlias>& a_aliases) -> RE::TESQuest* {
				for (const auto& alias : a_aliases) {
					if (const auto quest = questWaits(alias.quest, alias.flags)) {
						return quest;
					}
				}
				return nullptr;
			};
			if (const auto unique = placedAs ? index.byUniqueActor.find(placedAs) : index.byUniqueActor.end(); unique != index.byUniqueActor.end()) {
				if (const auto quest = waits(unique->second)) {
					return quest;
				}
			}
			if (const auto forced = index.byForced.find(a_actor->GetFormID()); forced != index.byForced.end()) {
				if (const auto quest = waits(forced->second)) {
					return quest;
				}
			}
			// One of a type in a place: needed only while no other of that type there is left to take. One not loaded here stands
			// unless the session has it dead.
			for (const auto& row : index.byLocType.Of(a_actor->GetFormID())) {
				const auto quest = questWaits(row.quest, row.flags);
				if (quest && index.byLocType.OnlyOne(row, a_actor->GetFormID(), [&](std::uint32_t a_ref) {
						const auto other = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
						return !dead.Contains(a_ref) && (!other || (!other->IsDeleted() && !other->IsDead(false) &&
																	   ((row.flags & RemoteEdits::ALIAS_ALLOW_DISABLED) != 0 || !other->IsDisabled())));
					})) {
					return quest;
				}
			}
			return nullptr;
		}

		RE::TESQuest* StartWaitingFor(RE::Actor* a_actor)
		{
			return StartWaitingFor(a_actor, [](std::uint32_t) { return true; });
		}

		// Whether a_quest has the actor in one of its aliases.
		bool TakenBy(RE::Actor* a_actor, std::uint32_t a_quest)
		{
			const auto aliases = a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
			if (!aliases) {
				return false;
			}
			const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
			return std::ranges::any_of(aliases->aliasArray, [&](const RE::BGSRefAliasInstanceData& a_entry) { return a_entry.quest && a_entry.quest->GetFormID() == a_quest; });
		}

		// Whether a loaded one's kill waits for a quest that starts at its place (StartHold.h): held still from here on, or held
		// already.
		bool HoldForStart(std::uint32_t a_refId, RE::Actor* a_actor, std::uint32_t a_reporter)
		{
			if (startHolds.Holds(a_refId)) {
				return true;
			}
			if (startHolds.GaveUp(a_refId) || a_actor->IsDead(false)) {
				return false;
			}
			const auto place = a_actor->GetCurrentLocation();
			const auto quest = place ? StartWaitingFor(a_actor, [&](std::uint32_t a_quest) { return StartHolds::StartsAt(a_quest, place); }) : nullptr;
			if (!quest) {
				return false;
			}
			if (startHolds.Empty()) {
				startHoldsLooked = Clock::now();
			}
			startHolds.Hold(a_refId, quest->GetFormID());
			StartHolds::Still(a_actor);
			++startHoldsMade;
			REX::INFO("WorldSync: {:08X} died in player {}'s game, and quest {:08X} ({}) of ours starts here with it alive: held still, its kill waits", a_refId, a_reporter,
				quest->GetFormID(), quest->formEditorID.c_str() ? quest->formEditorID.c_str() : "");
			return true;
		}

		// Moves our copy to where the corpse lies in the reporter's game (a_at: all zero, unknown), unless it is close
		// enough already or far from ours: a report doesn't pull an NPC across the map.
		void PlaceCorpse(RE::Actor* a_actor, const RE::NiPoint3& a_at)
		{
			const bool  placed = a_at.x != 0.0f || a_at.y != 0.0f || a_at.z != 0.0f;
			const float apart = a_actor->data.location.GetDistance(a_at);
			if (placed && apart > CORPSE_SLACK && RemoteEdits::MayMoveCorpse(apart)) {
				const auto id = a_actor->GetFormID();
				ConsoleQueue::Run(std::format("{:08X}.setpos x {:.1f}", id, a_at.x));
				ConsoleQueue::Run(std::format("{:08X}.setpos y {:.1f}", id, a_at.y));
				ConsoleQueue::Run(std::format("{:08X}.setpos z {:.1f}", id, a_at.z));
				NpcSync::CountCommands(3);
				++corpsesMoved;
			}
		}

		// Kills an actor that died in another player's world. Returns true once it is dead here
		// (or can never be, or is not to be), false to try again later.
		// a_inWorld (each Try* takes it): CanApply(), worked out once by the caller for all it tries.
		bool                      CanApply();
		const RE::ActorValueInfo* HealthInfo();
		void                      LandKill(std::uint32_t a_refId, Clock::time_point a_now);
		bool TryKill(std::uint32_t a_refId, const DeathReports::Report& a_death, bool a_inWorld)
		{
			const RE::NiPoint3 at{ a_death.x, a_death.y, a_death.z };
			if (!a_inWorld) {
				return false;
			}
			// A settler of another player's raid (RaidWard): never for one that died in it, not now for one told as an ordinary death.
			if (RaidWard::Refuses(a_refId)) {
				if (!RaidWard::Hides(a_refId)) {
					return false;
				}
				dead.Forget(a_refId);
				return true;
			}
			const auto form = RE::TESForm::GetFormByID(a_refId);
			if (form && !form->As<RE::Actor>()) {
				return true;  // not an actor: nothing to kill
			}
			const auto actor = form ? form->As<RE::Actor>() : nullptr;
			if (actor && (actor->IsPlayerRef() || Puppets::IsPuppet(actor))) {
				return true;
			}
			// A town scene's NPC whose run we followed and which ended there (its shutdown deleted it): it stays off here.
			if (PlacedScenes::KeepsOff(a_refId)) {
				return true;
			}
			if (actor && DeadHere(actor)) {
				dead.SawDead(a_refId);
				return true;
			}
			// A friend's kill move plays on our copy: its death lands as it ends (KillMoves.h), not halfway through it.
			if (actor && KillMoveSync::HoldsDeath(actor->GetFormID(), Clock::now() - a_death.heard)) {
				return false;
			}
			// Our copy lies down with its runner's (Puppets::SetNpcDown), essential through an override of ours while it does: the
			// death that came is the runner's, so the copy's own override is back before it is judged and killed (an essential
			// one would only kneel).
			if (actor) {
				Puppets::EndNpcHold(actor);
			}
			// Off here, while the reporter's game switched it on and it died there before any state of it reached us (a
			// script enabled it: the mole rats that burrow up at Red Rocket): switched on once its cell is drawn, as NpcSync
			// does for one whose owner's copy runs, so the kill finds it and leaves a corpse here too. Off, it has no 3D and
			// the kill waited for good. Never a character of our own story (RemoteEdits::MaySwitchOn); tried once.
			if (actor && actor->IsDisabled() && !actor->IsDeleted()) {
				// ... unless a quest of ours that never ran here needs it alive to start: its start is what switches it on here,
				// and killed first, the quest could never start (RemoteEdits::KillWaitsForStart). Left off till then; the kill
				// is tried again as it loads.
				if (const auto quest = StartWaitingFor(actor)) {
					if (waitForStartLogged.insert(a_refId).second) {
						++killsWaitingForStart;
						OurActs::Note(a_refId, OurActs::By::kWorldSync, OurActs::Act::kKeptOff, a_death.reporter);
						const char* name = quest->GetFullName();
						REX::INFO("WorldSync: {:08X} is off here and died in player {}'s game; left off, its kill waiting: {:08X} '{}' has not started here and needs it alive "
								  "to start (its start switches it on)",
							a_refId, a_death.reporter, quest->GetFormID(), name ? name : "");
					}
					return false;
				}
				const auto cell = actor->GetParentCell();
				if (RemoteEdits::SwitchOnToKill(true, false, cell && cell->IsAttached(), Story::Shared(), DescribeStory(actor)) && switchOnTried.insert(a_refId).second) {
					// One an enable parent switches through that parent: the engine ignores an enable of it (EnableChain.h).
					const auto plan = EnableParents::SwitchOn(actor, Story::Shared());
					if (EnableChain::SwitchesOn(plan)) {
						NpcSync::CountCommands(1);
						++switchedOnToKill;
						OurActs::Note(a_refId, OurActs::By::kWorldSync, OurActs::Act::kEnabled, a_death.reporter);
						REX::INFO("WorldSync: {:08X} is off here and died in player {}'s game: switched on to kill it: {}", a_refId, a_death.reporter, EnableParents::Describe(plan));
					} else {
						REX::INFO("WorldSync: {:08X} is off here and died in player {}'s game; left off: {}", a_refId, a_death.reporter,
							EnableParents::Describe(plan));
					}
				}
				return false;  // killed once it has loaded
			}
			if (!LoadedActor(a_refId)) {
				return false;  // not loaded yet; try again when its cell loads
			}
			// A unique or essential character that died in a friend's game nowhere near the friend (a quest of theirs
			// killed it, or the report is made up) lives on here, shared story or not; only a replay from the session
			// kills one unseen, and only with a shared story (RemoteEdits::KillsOurCopy). Ours is then
			// ours alone (the session has it dead, so nobody runs it for us and no health comes). It leaves the dead
			// we know of, so if we kill it ourselves later our report goes out like any other.
			// A report whose reporter seems nowhere near waits a moment first: their position may be behind it.
			switch (reports.Judge(Story::Shared(), a_death, { DescribeDead(actor), SpotOf(actor) }, Clock::now())) {
			case DeathReports::Verdict::kWait:
				return false;
			case DeathReports::Verdict::kKeepAlive:
				dead.Forget(a_refId);
				++storyKillsKept;
				if (storyKillsLogged.insert(a_refId).second) {
					REX::INFO("WorldSync: {:08X} died in player {}'s game with them nowhere near it; a character of our own story, it lives on here", a_refId, a_death.reporter);
				}
				return true;
			case DeathReports::Verdict::kKill:
				break;
			}
			// Essential here: the kill would only knock it down, and the death would pass for applied. It is held, and
			// tried again: a quest that killed it in the reporter's game can keep it essential in ours a while, and once
			// the flag goes it dies here too. Meanwhile our game may offer to run it, marked essential (MayClaim): from
			// the host's game that undoes a death an older build saved by mistake (Dogmeat, taken for dead as he went
			// down), and the owner the server then gives it tells us it lives (OnActorOwners).
			if (IsEssential(actor)) {
				if (essentialHeld.insert(a_refId).second) {
					++essentialHolds;
					REX::INFO("WorldSync: {:08X} is essential here; its death waits until it can die here", a_refId);
				}
				return false;
			}
			// Its health has no end here (an infinite maximum: a script or the console made it immortal) and our game runs it
			// (or nobody does): nothing fells it in our game, so it is held the same way until its health has an end again. One
			// a friend's game runs died there for real: it dies here too, whatever our copy's maximum.
			if (const auto runner = NpcSync::Owner(a_refId); (runner == 0 || runner == NpcSync::LocalPlayer()) && HealthWithoutEnd(actor)) {
				if (essentialHeld.insert(a_refId).second) {
					++essentialHolds;
					REX::INFO("WorldSync: {:08X}'s health has no end here; its death waits until it can die here", a_refId);
				}
				return false;
			}
			// A ghost of ours (a friend's explosion went off beside it a moment ago): the kill would not land. Its ghost is
			// taken off now (the death ends the NPC's run, which does so too), and the death waits for it to read off.
			if (CopyKill::WaitsForGhost(WeaponFire::GhostOfOurs(actor), Clock::now() - a_death.heard)) {
				WeaponFire::EndShield(a_refId);
				if (++killGhostWaits <= 20) {
					REX::INFO("WorldSync: {:08X} died in player {}'s game and is a ghost of ours here (a friend's explosion went off by it): the kill waits for the ghost to come off",
						a_refId, a_death.reporter);
				}
				return false;
			}

			// A quest of ours that starts as our player comes here needs it alive first.
			if (HoldForStart(a_refId, actor, a_death.reporter)) {
				return false;
			}

			// The console kill goes through the engine's normal death path (death animation,
			// ragdoll, quest/script death events), exactly as if it happened here.
			// The corpse lies where it fell in the reporter's game (each game's copy stood somewhere else when
			// the report came; a far-off corpse is confusing and its loot is in the wrong place), unless that is
			// far from ours: a report doesn't pull an NPC across the map.
			PlaceCorpse(actor, at);
			killsLanding.Forget(a_refId);  // a death told again starts its tries over
			killsLanding.Add(a_refId);
			killsLandingFor.insert_or_assign(a_refId, a_death);
			LandKill(a_refId, Clock::now());
			++applied;
			// Killed by a friend: their stand-in gives the corpse the push it got in the friend's game, so it
			// ragdolls away instead of dropping flat.
			if (const auto standIn = a_death.killer ? RemotePlayers::ActorIdOf(a_death.killer) : 0) {
				// The calling reference is the source of the push and the argument is what flies: the stand-in
				// pushes the corpse (the other way round ragdolled the stand-in).
				ConsoleQueue::Run(std::format("{:08X}.pushactoraway {:08X} 3", standIn, a_refId));
				NpcSync::CountCommands(1);
			}
			REX::INFO("WorldSync: killed {:08X} (died in another player's world)", a_refId);
			return true;
		}

		// A reported death's kill (TryKill), made and watched until our copy lies dead (killsLanding): the first try from
		// TryKill, the next ones from LandKills every CopyKill::RETRY_AFTER while it stands loaded in the world. Knocked
		// down is not dead (CopyKill::LiesDead): a protected copy the kill only knocked down gets up again.
		void LandKill(std::uint32_t a_refId, Clock::time_point a_now)
		{
			const auto report = killsLandingFor.find(a_refId);
			if (report == killsLandingFor.end()) {
				killsLanding.Forget(a_refId);
				return;
			}
			if (RaidWard::Refuses(a_refId)) {
				killsLanding.Forget(a_refId);
				killsLandingFor.erase(report);
				return;
			}
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_refId);
			const bool there = actor && !actor->IsDeleted();
			const bool essential = there && IsEssential(actor);
			const bool down = there && SessionDeaths::GetsUp(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState), essential);
			// A ghost of ours is no copy to kill yet (CopyKill::WaitsForGhost): a try made on it would only be spent.
			const bool ghost = there && WeaponFire::GhostOfOurs(actor) && CopyKill::WaitsForGhost(true, a_now - report->second.heard);
			// The first try goes whether its 3D is loaded or not, as the kill always did (a persistent NPC dies unloaded); one
			// tried again waits for its 3D.
			const auto            tries = killsLanding.Tries(a_refId);
			const CopyKill::Facts facts{ .there = there, .deadHere = there && CopyKill::LiesDead(actor->IsDead(false), down, essential), .inWorld = CanApply() && !ghost,
				.loaded = there && (tries == 0 || actor->Get3D() != nullptr) };
			switch (killsLanding.Judge(a_refId, facts, a_now)) {
			case CopyKill::Verdict::kKill:
				{
					const auto& death = report->second;
					// Protected (only the player may kill it): the console's kill names no killer, and the engine would only knock
					// it down. Lifted for the kill alone when a player killed it (the reporter's own, or the friend whose blow its
					// game names); else it stands here, as the game keeps it (CopyKill::ForReportedDeath), and is not tried again.
					const auto protection = CopyKill::ForReportedDeath(actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kProtected), false, death.killer != 0);
					if (protection == CopyKill::Protection::kKept) {
						if (protectedKept.insert(a_refId).second) {
							++protectionsKept;
							REX::INFO("WorldSync: {:08X} is protected here (only a player may kill it) and player {}'s game reports no kill of theirs: it stands here", a_refId,
								death.reporter);
						}
						if (tries == 0) {
							KillNamingNoKiller(actor, false);  // as the game takes it: down, not dead
						}
						killsLanding.Forget(a_refId);
						killsLandingFor.erase(report);
						return;
					}
					if (KillNamingNoKiller(actor, protection == CopyKill::Protection::kLift) && tries == 0) {
						++protectionsLifted;
						REX::INFO("WorldSync: {:08X} is protected here (only a player may kill it): lifted for player {}'s kill", a_refId, death.killer);
					}
					if (tries > 0) {
						++killsAgain;
						REX::INFO("WorldSync: {:08X} still stood here {} s after its kill for player {}'s report (life state {}, health {:.0f}, ghost {}): killed again (try {})", a_refId,
							std::chrono::duration_cast<std::chrono::seconds>(CopyKill::RETRY_AFTER).count() * tries, death.reporter,
							static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState), HealthInfo() ? static_cast<RE::ActorValueOwner&>(*actor).GetActorValue(*HealthInfo()) : -1.0f,
							WeaponFire::GhostOfOurs(actor), tries + 1);
					}
					break;
				}
			case CopyKill::Verdict::kGiveUp:
				++killsGivenUp;
				REX::WARN("WorldSync: {:08X} still stands after {} kills for its death in player {}'s game; left as it is (protected {}, essential {}, life state {})", a_refId,
					tries, report->second.reporter, actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kProtected), essential,
					static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState));
				killsLandingFor.erase(report);
				break;
			case CopyKill::Verdict::kDone:
			case CopyKill::Verdict::kNone:
				killsLandingFor.erase(report);
				break;
			case CopyKill::Verdict::kWait:
				break;
			}
		}

		// Every reported death's kill still watched (LandKill), each frame: cheap, as there are none once each lies dead.
		void LandKills(Clock::time_point a_now)
		{
			if (killsLandingFor.empty()) {
				return;
			}
			for (const auto id : killsLanding.Ids()) {
				LandKill(id, a_now);
			}
		}

		void TakeDeath(std::uint32_t a_refId, const DeathReports::Report& a_death, bool a_inWorld)
		{
			if (!IsShareableRef(a_refId) || RaidWard::Refuses(a_refId)) {
				return;
			}
			const auto now = Clock::now();
			if (dead.Add(a_refId, now, a_death.reporter)) {
				if (!TryKill(a_refId, a_death, a_inWorld)) {
					reports.Hold(a_refId, a_death);
				}
				return;
			}
			// Known dead already, and told again: the session's reminder, sent when our game offered to run it or hit it
			// alive (its cell reset here while the session, which the host's world alone brings back, has it dead), or a
			// replay. A copy alive and loaded here is killed after all, unless its death is held already (killed as it
			// loads) or was learned of a moment ago (that kill is landing).
			if (!a_inWorld || reports.Holds(a_refId) || !dead.KnownFor(a_refId, SessionDeaths::KILL_RETRY_AFTER, now)) {
				return;
			}
			const auto actor = LoadedActor(a_refId);
			if (!actor || DeadHere(actor)) {
				return;
			}
			++killsRetried;
			REX::INFO("WorldSync: {:08X} is alive here though the session has it dead (told again); killing it after all", a_refId);
			if (!TryKill(a_refId, a_death, a_inWorld)) {
				reports.Hold(a_refId, a_death);
			}
		}

		// Who dealt a death, as Frame takes it (Killers): our player's own ID for theirs, another actor's for its.
		void NoteKiller(Killers& a_killers, std::uint32_t a_id, RE::TESObjectREFR* a_dying, RE::TESObjectREFR* a_killer, bool a_byPlayer)
		{
			if (a_byPlayer) {
				a_killers[a_id] = Protocol::PLAYER_REF_ID;
			} else if (a_killer && a_killer->As<RE::Actor>() && a_killer != a_dying) {
				a_killers[a_id] = a_killer->GetFormID();
			}
		}

		class DeathWatcher :
			public RE::BSTEventSink<RE::TESDeathEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& a_event, RE::BSTEventSource<RE::TESDeathEvent>*) override
			{
				const auto ref = a_event.actorDying.get();
				if (!ref) {
					return RE::BSEventNotifyControl::kContinue;
				}

				const auto id = ref->GetFormID();
				const auto actor = ref->As<RE::Actor>();
				const auto killer = a_event.actorKiller.get();
				const bool byPlayer = killer && killer->IsPlayerRef() && !ref->IsPlayerRef();
				if (actor && Puppets::IsPuppet(actor)) {
					return RE::BSEventNotifyControl::kContinue;
				}
				// A protected or essential NPC dying here, with its killer, now and then: in single play only the player kills a
				// protected one and nothing an essential one (Actor::KillImpl asks CanKillMe), so one dying with another killer
				// is the session's doing: a friend's reported death landing here (WorldSync's TryKill, Spawns: the console's kill,
				// which names nobody) or a bug. The flags are its reference's own as the kill worked them out.
				if (!a_event.dead && actor && !ref->IsPlayerRef() && (actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kProtected) || actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kEssential)) &&
					++protectedDeaths <= 40) {
					REX::INFO("WorldSync: {:08X} ({}) dying here, killed by {}", id, actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kEssential) ? "essential" : "protected",
						byPlayer ? "our player"s : killer ? std::format("{:08X}", killer->GetFormID()) : "nobody (a kill that names no killer)"s);
				}
				// The dying event, as the fall begins: one our game runs may be reported dead now (ReportFalling), with the
				// killer this event names. Its death event follows at the end of the fall.
				if (actor && IsShareableRef(id) && !ref->IsPlayerRef()) {
					RaidSettlements::NoteDeath(id);  // as it falls, and again as it lies: its script takes it off the workbench at once
				}
				if (!a_event.dead) {
					if (actor && IsShareableRef(id)) {
						std::scoped_lock l{ inboxLock };
						if (dyingInbox.size() < MAX_DYING) {
							dyingInbox.push_back(id);
							NoteKiller(dyingKillers, id, ref, killer, byPlayer);
						}
					} else if (actor && Protocol::IsSpawnRef(id)) {
						// One of our game's runtime NPCs: whether it is a spawn of ours is asked in Frame (Spawns).
						const bool killerNamed = byPlayer || (killer && killer->As<RE::Actor>() && killer != ref);
						std::scoped_lock l{ inboxLock };
						if (runtimeDyingInbox.size() < MAX_RUNTIME_DEATHS) {
							runtimeDyingInbox.push_back({ id, byPlayer, killerNamed });
						}
					}
					return RE::BSEventNotifyControl::kContinue;
				}
				if (byPlayer) {
					++playerKills;
				}
				if (!IsShareableRef(id)) {
					if (actor && Protocol::IsSpawnRef(id)) {
						// Our copy of a friend's spawn, maybe: watched like any other copy.
						WeaponFire::NoteDeath(id);
						CopyWatch::NoteDeath(id, killer ? killer->GetFormID() : 0);
						std::scoped_lock l{ inboxLock };
						if (runtimeDeathInbox.size() < MAX_RUNTIME_DEATHS) {
							runtimeDeathInbox.push_back({ id, byPlayer, byPlayer || (killer && killer->As<RE::Actor>() && killer != ref) });
						}
					}
					return RE::BSEventNotifyControl::kContinue;
				}
				WeaponFire::NoteDeath(id);
				CopyWatch::NoteDeath(id, killer ? killer->GetFormID() : 0);
				std::scoped_lock l{ inboxLock };
				deathInbox.push_back(id);
				NoteKiller(killInbox, id, ref, killer, byPlayer);
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		DeathWatcher deathWatcher;

		// Only the ID is taken here: the event comes from whichever thread loaded the actor.
		class LoadWatcher :
			public RE::BSTEventSink<RE::TESObjectLoadedEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent& a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				if (IsShareableRef(a_event.formID)) {
					if (a_event.loaded) {
						std::scoped_lock l{ inboxLock };
						refLoadInbox.push_back(a_event.formID);
					}
					const auto form = RE::TESForm::GetFormByID(a_event.formID);
					if (form && form->GetFormType() == RE::ENUM_FORM_ID::kACHR) {
						std::scoped_lock l{ inboxLock };
						loadInbox.emplace_back(a_event.formID, a_event.loaded);
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		LoadWatcher loadWatcher;

		void TrackLoads(const std::vector<std::pair<std::uint32_t, bool>>& a_events)
		{
			const auto now = Clock::now();
			for (const auto& [id, isLoaded] : a_events) {
				if (!isLoaded) {
					loadedActors.erase(id);
					continue;
				}
				toCheck.insert(id);
				// Killed here a while ago and loaded alive: its cell reset (days away, or a long sleep). It is no longer
				// dead for us, so our game offers to run it again; the host's game doing so brings it back for everyone.
				const auto actor = SaveGuard::LookUp<RE::Actor>(id);
				const bool alive = actor && !actor->IsDeleted() && actor->Get3D() && !DeadHere(actor);
				if (dead.OnLoaded(id, alive, reports.Holds(id) || pendingHealth.contains(id), now)) {
					REX::INFO("WorldSync: {:08X} is alive again here (its cell reset); no longer dead for us", id);
				} else if (actor && DeadHere(actor)) {
					dead.SawDead(id);  // its corpse
				}
				FoundDead::TrackLoad(loadedActors, id, [](std::uint32_t a_id) {
					const auto actor = SaveGuard::LookUp<RE::Actor>(a_id);
					return actor && actor->Get3D();
				});
			}
		}

		// A quest holds the reference in an alias: a quest item, or a character a quest is about.
		bool InQuestAlias(RE::TESObjectREFR* a_ref)
		{
			return a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
		}

		// A quest other than a random encounter (Spawns::IsEncounter: the story manager's quest nodes list it, else its event
		// decides) holds the reference in an alias. An encounter's alias is no mark of a story: the game makes a new run of one
		// at every trigger, and a friend's run followed here (EncounterRuns) forces our copies of its actors into its aliases, so
		// a raider so held is a copy like any other. An alias that names no quest counts as a story's, as InQuestAlias has it.
		bool InStoryAlias(RE::TESObjectREFR* a_ref)
		{
			const auto aliases = a_ref->extraList ? a_ref->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
			if (!aliases) {
				return false;
			}
			const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
			for (const auto& entry : aliases->aliasArray) {
				if (!entry.quest || !Spawns::IsEncounter(entry.quest)) {
					return true;
				}
			}
			return false;
		}

		FoundDead::Npc DescribeDead(RE::Actor* a_actor)
		{
			const auto base = a_actor->GetObjectReference();
			const auto npc = base ? base->As<RE::TESNPC>() : nullptr;
			return { npc && npc->IsUnique(), npc && (npc->IsEssential() || npc->IsProtected()), InQuestAlias(a_actor) };
		}

		// When we host, reports the actors to check that are dead in our world and not known to be yet.
		void CheckFoundDead(bool a_hosting)
		{
			if (!a_hosting) {
				// Not ours to say. Once we host (again), everything loaded is checked: a new session knows nothing.
				toCheck.clear();
				falling.Clear();
				checkAllLoaded = true;
				return;
			}
			if (!InWorld() || Story::InOpening()) {
				return;
			}
			if (checkAllLoaded) {
				checkAllLoaded = false;
				toCheck.insert(loadedActors.begin(), loadedActors.end());
			}
			const auto                 now = Clock::now();
			std::vector<std::uint32_t> later;
			for (const auto id : toCheck) {
				const auto actor = SaveGuard::LookUp<RE::Actor>(id);
				if (!actor || actor->IsDeleted() || !actor->IsDead(false) || actor->IsPlayerRef() || Puppets::IsPuppet(actor) || dead.Contains(id)) {
					continue;
				}
				if (!DeadHere(actor)) {
					++downNotDead;  // down, and gets up again
					continue;
				}
				// Falling as we look, or our player hit it lately: not found dead but dying here, and its death event
				// reports it as a death seen happen, our kill. Our hit on a copy a friend's game runs asks to take it over,
				// and the server's answer (it stays theirs) brings it here the frame the killing blow lands: reported
				// found dead, the kill was not believed (only the host's game, and only of what it never had alive), and
				// the death event that followed was taken for the same death. Every host's kill of a friend's NPC was
				// lost so. Checked again each frame, for at most NpcHold::DYING, then found dead after all.
				const bool fallingNow = static_cast<RE::ActorState&>(*actor).lifeState == static_cast<std::uint32_t>(RE::ACTOR_LIFE_STATE::kDying);
				if (NpcHold::LeaveToEvent(falling, id, fallingNow, NpcSync::FoughtLately(id), now)) {
					later.push_back(id);
					continue;
				}
				if (!FoundDead::Shared(Story::Shared(), DescribeDead(actor))) {
					++ownStoryDead;
					continue;
				}
				dead.Add(id, Clock::now());
				dead.SawDead(id);
				dead.Reported(id);
				// Said to be found dead, so the server takes it over the NPC's runner (see Server.cpp, handleDeath).
				// No position: a friend's copy dies where it stands. Ours can lie in another cell than theirs
				// (an NPC that walks about, alive in their game), and coordinates in one cell are nowhere in
				// another.
				ReportDead({ .refId = id, .foundDead = true });
				++foundDead;
				reports.Forget(id);
				pendingHealth.erase(id);
			}
			for (const auto id : toCheck) {
				if (!std::ranges::contains(later, id)) {
					falling.Forget(id);
				}
			}
			leftToEvent += static_cast<std::uint32_t>(later.size());
			toCheck.clear();
			toCheck.insert(later.begin(), later.end());
		}

		CopyRevive::Book  raises;
		// Copies down of their own while their runner's game has them up (CopyDown::DownOfItsOwn): stood up on the same clock.
		CopyRevive::Book  standUps;
		Clock::time_point nextRaiseLook{};
		std::uint32_t     raisesLeft = 0;  // copies of story characters left as they lie (CopyRevive::Facts::story), each logged once
		std::unordered_set<std::uint32_t> raisesLeftLogged;
		// Who the session had dead before our link last went, and whether one of them, a character of a story, was since heard
		// alive and left lying here (TakeStoryBodyLeft): the session went back, and our game can't follow it there.
		std::unordered_set<std::uint32_t> deadBefore;
		bool                              storyBodyLeft = false;
		std::unordered_set<std::uint32_t> raisesHeldLogged;  // copies whose raise waited for our player's menu on them, logged once
		// The reference our player's container menu is open on (Equipment's ContainerMenu hook, OnMenuShown), 0 when it
		// closes or before the main thread has read the handle: a copy lying dead is not raised while looted (RaiseCopies).
		// Set on the main thread, cleared on the UI's (MenuWatcher).
		std::atomic<std::uint32_t> containerOpenOn{ 0 };

		// Whether our player has a menu open on a_id: the container menu, open on it or on one not known yet (the handle is
		// read a frame after the menu shows).
		bool MenuOn(std::uint32_t a_id)
		{
			if (!OpenMenus::Open(OpenMenus::Menu::kContainer)) {
				return false;
			}
			const auto on = containerOpenOn.load();
			return on == 0 || on == a_id;
		}

		std::uint32_t ashRaised = 0;  // raise steps on copies turned to ash here (AshedCopy)

		// Our copy of a_id, dead and turned to ash here (NpcSync::IsAshed: no 3D, disabled or not, a glowing pile in its place,
		// ExtraAshPileRef) in a cell that is loaded; NpcSync hears it dead by that, as it can't by its body. LoadedActor gives none with no 3D, so such a copy was never
		// raised: its runner's game had it alive and fighting, its hits on our player landed, and nothing showed here, after a
		// cell reload too (the rig, 2026-12-09, Concord: a raider dead in the joiner's save, alive in the host's game).
		RE::Actor* AshedCopy(std::uint32_t a_id)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_id);
			return NpcSync::IsAshed(actor) ? actor : nullptr;
		}

		// The ash pile an actor turned to ash left (ExtraAshPileRef, extra data kAshpileRef: after BSExtraData's 0x18 bytes
		// the pile's handle, as ExtraReferenceHandles holds its own), when that names a reference, not an actor, near it.
		RE::TESObjectREFR* AshPileOf(RE::Actor* a_actor)
		{
			const auto extra = a_actor->extraList ? a_actor->extraList->GetByType(RE::EXTRA_DATA_TYPE::kAshpileRef) : nullptr;
			if (!extra) {
				return nullptr;
			}
			std::uint32_t raw = 0;
			std::memcpy(&raw, reinterpret_cast<const std::byte*>(extra) + 0x18, sizeof(raw));
			RE::ObjectRefHandle handle;
			static_assert(sizeof(handle) == sizeof(raw));
			std::memcpy(&handle, &raw, sizeof(raw));
			const auto pile = raw != 0 ? handle.get() : RE::NiPointer<RE::TESObjectREFR>{};
			if (!pile || pile->IsDeleted() || pile->As<RE::Actor>() || pile->GetParentCell() != a_actor->GetParentCell() ||
				pile->data.location.GetDistance(a_actor->data.location) > 1024.0f) {
				return nullptr;
			}
			return pile.get();
		}

		// Copies lying dead here while the NPC lives in its runner's game (CopyRevive.h), once a second. First our own death
		// reports the server did not take (SessionDeaths::Ledger::StillRun): no longer dead for us. Then the copies of NPCs
		// alive in their runner's game (a state of it came while ours lay dead: NpcSync::HeardDead) and alive for the session
		// as we know it are raised, so they are mirrored again. A copy whose death was forgotten when a game was named to
		// run it (OnActorOwners, "lives after all") is raised the same way.
		void RaiseCopies(Clock::time_point a_now)
		{
			if (a_now < nextRaiseLook) {
				return;
			}
			nextRaiseLook = a_now + std::chrono::seconds(1);
			const auto local = NpcSync::LocalPlayer();
			if (local == 0) {
				return;
			}
			const auto runsElsewhere = [local](std::uint32_t a_id) {
				const auto owner = NpcSync::Owner(a_id);
				return owner != 0 && owner != local;
			};
			for (const auto id : dead.StillRun(a_now, runsElsewhere)) {
				reports.Forget(id);
				killsLanding.Forget(id);  // no longer dead for us: not killed again (LandKill)
				killsLandingFor.erase(id);
				essentialHeld.erase(id);
				REX::INFO("WorldSync: {:08X} lives after all: our report of its death was not taken (player {} still runs it); its death is forgotten here", id, NpcSync::Owner(id));
			}
			for (const auto& [id, heardAt] : NpcSync::HeardDead()) {
				if (RaidSettlements::DiedInOurs(id)) {
					continue;  // killed in a raid of our player's: alive in every other world, and dead in ours
				}
				const auto body = LoadedActor(id);
				const auto ashed = body ? nullptr : AshedCopy(id);
				const auto actor = body ? body : ashed;
				if (!actor || actor->IsDeleted() || (!ashed && !actor->Get3D())) {
					continue;
				}
				// Down of its own here (not lying down for its runner's: CopyDown) while its runner's game has it up (a state
				// saying so: NpcSync::HeardDead keeps none that says down): stood up once that lasts, as a dead one is raised
				// below. A story character too: down is no death of its story. Not one the session has dead.
				const bool downOwn = !ashed && CopyDown::DownOfItsOwn(actor->IsDead(false) && DownRules::IsDownState(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState)), Puppets::IsNpcDown(actor), false);
				const auto standUp = standUps.Judge(id,
					{ .deadHere = downOwn, .deadForUs = dead.Contains(id), .runsElsewhere = runsElsewhere(id), .heardAlive = true, .heardNow = a_now - heardAt <= CopyRevive::HEARD_NOW },
					a_now);
				if (standUp == CopyRevive::Verdict::kRaise) {
					const bool stood = Puppets::StandUpOwnDown(actor);
					if (stood) {
						if (const auto health = HealthInfo()) {
							CopyWatch::HealthSet(id, static_cast<RE::ActorValueOwner&>(*actor).GetActorValue(*health));  // its runner's next report sets it
						}
						NpcSync::CountCommands(1);
					}
					REX::INFO("WorldSync: our copy of {:08X} lay down of its own while player {}'s game has it up; {}", id, NpcSync::Owner(id),
						stood ? "stood up, so it is mirrored again" : "not down any more");
					continue;
				}
				if (standUp == CopyRevive::Verdict::kGiveUp) {
					REX::WARN("WorldSync: our copy of {:08X} stays down after {} tries to stand it up, while player {}'s game has it up", id, CopyRevive::TRIES, NpcSync::Owner(id));
				}
				if (downOwn) {
					continue;
				}
				// Dead and done falling: a robot's fall can last 10 s, and nothing is raised mid-fall.
				const bool lies = DeadHere(actor) && static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState) != SessionDeaths::LIFE_DYING;
				// A quest's alias marks a character of a story only when the quest is no random encounter's (InStoryAlias): a
				// friend's encounter followed here holds our copies of its raiders in its aliases, and those are raised as any
				// copy is. (The copies raised here are plugin NPCs: a spawn's copy is never heard dead, NpcSync::HeardDead, and
				// Spawns raises those: RaiseCopies.)
				auto npc = DescribeDead(actor);
				npc.questAlias = npc.questAlias && InStoryAlias(actor);
				const bool story = FoundDead::IsStoryCharacter(npc);
				// A state within CopyRevive::HEARD_NOW: alive in its runner's game now, not one that began to fall there a
				// moment ago. And not while our player loots it (the container menu on it): raised once that closes.
				const bool inMenu = MenuOn(id);
				const auto heldInMenu = raises.HeldInMenu();
				const auto verdict = raises.Judge(id,
					{ .deadHere = lies, .deadForUs = dead.Contains(id), .runsElsewhere = runsElsewhere(id), .heardAlive = true, .heardNow = a_now - heardAt <= CopyRevive::HEARD_NOW, .inMenu = inMenu, .story = story },
					a_now);
				if (raises.HeldInMenu() != heldInMenu && raisesHeldLogged.insert(id).second) {
					REX::INFO("WorldSync: our copy of {:08X} lies dead while player {}'s game has it alive; our player has it open (looting), so it is raised once the menu closes", id, NpcSync::Owner(id));
				}
				if (story && lies && !dead.Contains(id) && raisesLeftLogged.insert(id).second) {
					++raisesLeft;
					storyBodyLeft = storyBodyLeft || deadBefore.contains(id);
					REX::INFO("WorldSync: our copy of {:08X} lies dead while player {}'s game has it alive; a character of a story, it is left as it lies", id, NpcSync::Owner(id));
				}
				if (verdict == CopyRevive::Verdict::kRaise && ashed) {
					// Disabled (as an ash kill may leave it): first enabled, so the engine loads its body, raised as any copy on
					// the next try (RETRY_AFTER). Not disabled (the rig, 2026-12-09), or still bodiless on a later try: raised as
					// it is, the engine putting its 3D back with it. Its pile is taken away either way.
					const bool first = actor->IsDisabled();
					const auto pile = AshPileOf(actor);
					if (first) {
						actor->Enable(false);
					} else {
						killsLanding.Forget(id);
						killsLandingFor.erase(id);
						actor->Resurrect(false, true);
						CopyWatch::Raised(id);
						RestoreHeardHealth(id);
					}
					if (pile && !pile->IsDisabled()) {
						pile->Disable();
					}
					++ashRaised;
					NpcSync::CountCommands(1);
					REX::INFO("WorldSync: our copy of {:08X} lay as ash while player {}'s game has it alive; {}{}", id, NpcSync::Owner(id),
						first ? "its body put back, raised on the next try" : "raised with no body here (the engine puts its 3D back)",
						pile ? std::format(", its ash pile {:08X} taken away", pile->GetFormID()) : std::string{ ", no ash pile found" });
				} else if (verdict == CopyRevive::Verdict::kRaise) {
					// Its inventory as it is (what our player took from the corpse stays taken), its 3D put back. Health is the
					// runner's last word on it (RestoreHeardHealth: told while ours lay dead, and not again until the runner's game
					// hurts the NPC once more), and CopyWatch's book of the copy goes with the raise (CopyWatch::Raised), so it is a
					// copy first seen there: kept, the book would hold the dead figure its fall
					// booked, read the full health as a gain no report gave it, and take it back down to 1 a tenth of a second
					// on; no report would set it right until the runner's game damaged the NPC, and the next scratch killed it.
					killsLanding.Forget(id);  // alive for the session: not killed again (LandKill)
					killsLandingFor.erase(id);
					actor->Resurrect(false, true);
					CopyWatch::Raised(id);
					RestoreHeardHealth(id);
					NpcSync::CountCommands(1);
					REX::INFO("WorldSync: our copy of {:08X} lay dead while player {}'s game has it alive; raised ({}), so it is mirrored again", id, NpcSync::Owner(id),
						DeadHere(actor) ? "still dead after it: tried again later" : "up");
				} else if (verdict == CopyRevive::Verdict::kGiveUp) {
					REX::WARN("WorldSync: our copy of {:08X} stays dead after {} tries to raise it, while player {}'s game has it alive", id, CopyRevive::TRIES, NpcSync::Owner(id));
				}
			}
			raises.Prune(a_now - CopyRevive::FORGET_AFTER);
			standUps.Prune(a_now - CopyRevive::FORGET_AFTER);
		}

		const RE::ActorValueInfo* HealthInfo()
		{
			const auto values = RE::ActorValue::GetSingleton();
			return values ? values->health : nullptr;
		}

		// Sets a loaded actor's current health to a fraction of its maximum. Returns false to try again later.
		bool TrySetHealth(std::uint32_t a_refId, float a_fraction, bool a_inWorld)
		{
			if (!a_inWorld) {
				return false;
			}
			const auto info = HealthInfo();
			const auto actor = LoadedActor(a_refId);
			if (!info || !actor) {
				return false;
			}
			if (actor->IsDead(false)) {
				return true;
			}
			auto&       values = static_cast<RE::ActorValueOwner&>(*actor);
			const float maximum = values.GetPermanentActorValue(*info);
			const float before = values.GetActorValue(*info);
			// On a copy, a raise that may be from before our latest hits is held back (CopyHealth::Book::Heard).
			const float target = CopyWatch::HealthToSet(a_refId, before, std::clamp(a_fraction, 0.0f, 1.0f) * maximum);
			const float delta = target - before;
			if (delta < 0.0f) {
				values.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *info, delta);
			} else if (delta > 0.0f) {
				values.RestoreActorValue(*info, delta);
			}
			const float after = values.GetActorValue(*info);
			CopyWatch::HealthSet(a_refId, after);
			// Our copy of a friend's spawn whose last health this took: its death here, if the death event names nobody, is
			// its owner's game's to report (ReportRuntimeDeaths). One that has health again is no longer marked.
			if (Protocol::IsSpawnRef(a_refId)) {
				if (before > 0.0f && after <= 0.0f) {
					const auto now = Clock::now();
					std::erase_if(ownersLastWord, [&](const auto& a_entry) { return now - a_entry.second > FRIENDS_BLOW_KEEP; });
					if (ownersLastWord.size() < MAX_DYING) {
						ownersLastWord.insert_or_assign(a_refId, now);
					}
				} else if (after > 0.0f) {
					ownersLastWord.erase(a_refId);
				}
			}
			return true;
		}

		void RestoreHeardHealth(std::uint32_t a_id)
		{
			const auto it = heardHealth.find(a_id);
			if (it == heardHealth.end() || it->second >= 1.0f) {
				return;  // none told, or unhurt: the engine's full health is right
			}
			const float fraction = it->second;
			if (const auto actor = LoadedActor(a_id); actor && actor->IsDead(false)) {
				return;  // the raise has not taken yet: kept for its next try (RaiseCopies calls this again)
			}
			const bool  set = TrySetHealth(a_id, fraction, CanApply());
			if (!set) {
				pendingHealth[a_id] = fraction;  // taken once it can be (ApplyWaiting)
			}
			++healthRestored;
			REX::INFO("WorldSync: our raised copy of {:08X} takes the health its runner last told, {:.0f}%{}", a_id, fraction * 100.0f, set ? "" : " (once it can)");
		}

		// The health of the NPCs our game runs, as the friends last heard it (HealthShare): what changed is reported.
		HealthShare::Book healthShare;

		// Our player's hits on NPCs nobody ran as we knew, until the server names their runner (UnrunBlows).
		UnrunBlows::Book unrunBlows;
		std::uint32_t    unrunBlowsSent = 0;

		// NPCs our player's hit took over a moment ago, until their old runner's last word on them comes (HandOverWord).
		HandOverWord::Book handOverWords;
		std::uint32_t      lastWordsSent = 0;  // our last readings reported as our game stopped running an NPC (HealthShare::Book::Final)
		LogPace::Pace      lastWordLog, wordsNotTakenLog;

		// An actor's health, as a fraction of its maximum (none: no sound numbers), and its maximum (0: none).
		float MaximumOf(RE::Actor* a_actor)
		{
			const auto info = HealthInfo();
			const float maximum = info ? static_cast<RE::ActorValueOwner&>(*a_actor).GetPermanentActorValue(*info) : 0.0f;
			return std::isfinite(maximum) && maximum > 0.0f ? maximum : 0.0f;
		}

		std::optional<float> HealthFractionOf(RE::Actor* a_actor)
		{
			const auto info = HealthInfo();
			if (!info) {
				return std::nullopt;
			}
			const auto& values = static_cast<RE::ActorValueOwner&>(*a_actor);
			return Protocol::HealthFraction(values.GetActorValue(*info), values.GetPermanentActorValue(*info));
		}

		// Reports the health of every loaded NPC our game runs that changed since the session last heard it, by
		// anything (a fire, a burn, poison: no hit of ours reports those), a few times a second at most for each.
		void ShareHealth(const RE::ActorValueInfo& a_info, Clock::time_point a_now)
		{
			const auto local = NpcSync::LocalPlayer();
			const auto lists = RE::ProcessLists::GetSingleton();
			if (local == 0 || !lists) {
				healthShare.Clear();
				return;
			}
			std::unordered_set<std::uint32_t> seen;
			for (const auto& handle : lists->highActorHandles) {
				const auto ptr = handle.get();
				const auto actor = ptr.get();
				if (!actor || actor->IsPlayerRef() || actor->IsDeleted() || Puppets::IsPuppet(actor) || actor->IsDead(false) || !actor->Get3D() || !actor->GetParentCell()) {
					continue;
				}
				const auto id = actor->GetFormID();
				const auto wire = WireId(id);
				if (wire == 0 || dead.Contains(id) || NpcSync::Owner(wire) != local) {
					continue;
				}
				const auto& values = static_cast<RE::ActorValueOwner&>(*actor);
				const float maximum = values.GetPermanentActorValue(a_info);
				// A maximum that is not a finite number above 0, or a health that is no number, has no share to tell: an
				// infinite maximum would make it 0 and set friends' copies to no health. The NPC is left out (and dropped
				// from the book) until its numbers are sound again.
				const auto fraction = Protocol::HealthFraction(values.GetActorValue(a_info), maximum);
				if (!fraction) {
					continue;
				}
				seen.insert(wire);
				// One whose maximum moved while the fraction stood (a console command on an unhurt NPC) is due as well.
				if (healthShare.Due(wire, *fraction, a_now, maximum)) {
					Queue(Protocol::Encode(Protocol::ActorHealth{ wire, *fraction, 0, 0, maximum }, Protocol::MessageType::kReportHealth));
				}
			}
			healthShare.Prune([&](std::uint32_t a_wire) { return seen.contains(a_wire); }, a_now);
		}

		// Our game stops running the plugin NPC a_wire now (another game's hit took it over, or we let it go): its last
		// reading as a health report, when the friends don't have it (HealthShare::Book::Final), else nothing. Read now when
		// it stands loaded here, else what ShareHealth last read. One dead here has its death reported instead.
		std::optional<std::vector<std::uint8_t>> LastWord(std::uint32_t a_wire, const char* a_why)
		{
			if (Protocol::IsSpawnRef(a_wire) || !IsShareableRef(a_wire)) {
				return std::nullopt;  // a spawn's reports go to its owner from every game (Server.cpp's handleHealth): nothing is lost
			}
			std::optional<HealthShare::Book::Reading> reading;
			if (const auto actor = LoadedActor(a_wire)) {
				if (actor->IsDead(false) || dead.Contains(a_wire)) {
					healthShare.Forget(a_wire);
					return std::nullopt;
				}
				if (const auto fraction = HealthFractionOf(actor)) {
					reading = HealthShare::Book::Reading{ *fraction, MaximumOf(actor) };
				}
			}
			const auto last = healthShare.Final(a_wire, reading);
			if (!last) {
				return std::nullopt;
			}
			++lastWordsSent;
			if (lastWordLog.Due(Clock::now())) {
				REX::INFO("WorldSync: {:08X} stands at {:.0f}% here, not yet reported, as {}: reported now ({} such since the last line)", a_wire, last->fraction * 100.0f,
					a_why, lastWordLog.Since());
			}
			return Protocol::Encode(Protocol::ActorHealth{ a_wire, last->fraction, 0, 0, last->maximum }, Protocol::MessageType::kReportHealth);
		}

		// A report on the plugin NPC a_wire, which our game runs: the server sends one only from the game our hit took it
		// over from, for a moment after the takeover (common/TakeoverWord.h). What it says the NPC lost there beyond our
		// reading as we took it over is taken off (HandOverWord); it never sets our NPC.
		void TakeOldRunnersWord(std::uint32_t a_wire, float a_word)
		{
			const auto now = Clock::now();
			if (!handOverWords.Waits(a_wire, now)) {
				if (wordsNotTakenLog.Due(now)) {
					REX::INFO("WorldSync: a report of {:.0f}% for {:08X}, which our game runs, with no takeover of ours waiting for its old runner's word: not taken ({} since the last line)",
						a_word * 100.0f, a_wire, wordsNotTakenLog.Since());
				}
				return;
			}
			const auto info = HealthInfo();
			const auto actor = LoadedActor(a_wire);
			if (!info || !actor || actor->IsDead(false) || dead.Contains(a_wire) || !CanApply()) {
				handOverWords.Forget(a_wire);
				return;
			}
			const auto from = handOverWords.From(a_wire);
			const auto drop = handOverWords.Word(a_wire, a_word, now);
			if (!drop) {
				REX::INFO("WorldSync: player {}'s game, which ran {:08X} until our hit took it over, has it at {:.0f}%: nothing beyond our own reading", from, a_wire, a_word * 100.0f);
				return;
			}
			auto&       values = static_cast<RE::ActorValueOwner&>(*actor);
			const float maximum = values.GetPermanentActorValue(*info);
			if (!std::isfinite(maximum) || maximum <= 0.0f) {
				return;
			}
			const float before = values.GetActorValue(*info);
			values.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *info, -*drop * maximum);
			REX::INFO("WorldSync: player {}'s game, which ran {:08X} until our hit took it over, has it at {:.0f}%: what it dealt there since our copy heard it, {:.1f} health, "
			          "taken off here ({:.1f} -> {:.1f}; {} such so far)",
				from, a_wire, a_word * 100.0f, *drop * maximum, before, values.GetActorValue(*info), handOverWords.Lowered());
		}

		std::atomic<std::uint32_t> hitsOnUsByPuppets{ 0 };  // hits on our player by a friend's stand-in (HitWatcher)
		std::atomic<std::uint32_t> npcBlowsOnUs{ 0 };       // real blows on our player by NPCs acting here (HitWatcher)
		std::atomic<std::uint32_t> npcBlowDamageOnUs{ 0 };  // ... and their damage, in tenths
		std::atomic<std::uint32_t> hitsByPuppets{ 0 };      // hits on any actor (our player, a settler, a companion, an NPC) by a friend's stand-in
		std::uint32_t              standInBlowsThere = 0;  // explosions' hits on stand-ins not passed on: they go off in that game too
		std::uint32_t              standInHitsNotOurs = 0;  // hits on stand-ins by NPCs our game doesn't run, not passed on (PlayerHits::Forward)
		std::uint32_t              standInHitsSilent = 0;   // hits on stand-ins kept through their friend's silence, not passed on (RemotePlayers::Silent)

		// What an NPC's hit on a stand-in was, read off its HitData before the stand-in's armor took its share, for the
		// victim's game (RealHits): melee, a shot or an explosion's blow, the weapon, the explosion's base form (the source
		// reference's, while it is there) and its damage before any armor, the attack's event, the flags it is made with.
		void DescribeHit(const RE::HitData& a_data, StandInHit& a_hit)
		{
			const auto flags = a_data.flags.underlying();
			a_hit.kind = PlayerHits::KindOf(flags);
			a_hit.flags = flags & PlayerHits::HitFlag::kCarried;
			a_hit.weapon = a_data.weapon.object ? a_data.weapon.object->GetFormID() : 0;
			if (a_data.attackData && a_data.attackData->event.size() <= Protocol::MAX_ATTACK_EVENT_LENGTH) {
				a_hit.attack = a_data.attackData->event.c_str();
			}
			if (a_hit.kind == Protocol::HitKind::kExplosion) {
				const auto source = a_data.sourceRef.get();
				const auto base = source ? source->GetObjectReference() : nullptr;
				a_hit.explosionBase = base && base->Is(RE::ENUM_FORM_ID::kEXPL) ? base->GetFormID() : 0;
				a_hit.rawDamage = PlayerHits::RawPhysical(a_data.physicalDamage, a_data.resistedPhysicalDamage);
				if (a_hit.explosionBase == 0 || a_hit.rawDamage <= 0.0f) {
					a_hit.kind = Protocol::HitKind::kNone;  // nothing to make it from: taken as the stand-in took it
				}
			}
			if (a_hit.kind == Protocol::HitKind::kNone) {
				a_hit.weapon = 0;
				a_hit.explosionBase = 0;
				a_hit.rawDamage = 0.0f;
				a_hit.attack.clear();
				a_hit.flags = 0;
			}
		}

		class HitWatcher :
			public RE::BSTEventSink<RE::TESHitEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent& a_event, RE::BSTEventSource<RE::TESHitEvent>*) override
			{
				EventTap::HitSunk(&a_event);  // the tap's send hook is told this one reached us, so it is handled once
				return Handle(a_event);
			}

			// What a hit does here: read and queued for Frame(), on whichever thread sent it. The event tap runs it too for a hit
			// our sink never got (EventTap.h), never for one it did.
			RE::BSEventNotifyControl Handle(const RE::TESHitEvent& a_event)
			{
				EventTap::Finish(a_event);  // before anything reads who hit whom
				// Any hit, by anything (a hazard's has no cause): our copies of NPCs other games run are watched.
				CopyWatch::NoteHit(a_event);
				const auto target = a_event.target.get();
				const auto cause = a_event.cause.get();
				if (!target || !cause) {
					return RE::BSEventNotifyControl::kContinue;
				}
				// An NPC in our world (or we, with friendly fire on) hit another player's stand-in:
				// that player takes the damage. Hits on mirrored NPCs are dropped in Frame(). One made
				// at runtime (random encounters, spawned enemies) is passed on only if our game shares
				// it (Spawns: the victim's game has a copy of it), as Frame() finds.
				const bool byPlayer = cause->IsPlayerRef();
				const auto attacker = byPlayer ? 0 : cause->GetFormID();
				// A friend's stand-in replays their attacks and must hit nobody (its shots fly inert, its swings and other shots
				// deal nothing): every hit of one on an actor is counted (puppetHits=: the rig's trails step asks it to stay 0), and
				// logged, with what it hit and with what.
				if (!byPlayer && target != cause && target->As<RE::Actor>()) {
					const auto by = cause->As<RE::Actor>();
					if (by && Puppets::IsPuppet(by)) {
						const auto n = ++hitsByPuppets;
						if (n <= 20) {
							REX::INFO("WorldSync: puppet {:08X} hit actor {:08X}{} (weapon {:08X}, projectile {:08X}, damage {:.1f}, flags {:08X}); {} so far", attacker, target->GetFormID(),
								target->IsPlayerRef() ? " (our player)" : "", a_event.hitData.weapon.object ? a_event.hitData.weapon.object->GetFormID() : 0, a_event.projectileFormID,
								a_event.usesHitData ? a_event.hitData.totalDamage : -1.0f, a_event.usesHitData ? a_event.hitData.flags.underlying() : 0u, n);
						}
					}
				}
				// One that hits our player is logged as well, for the rig.
				if (target->IsPlayerRef() && !byPlayer) {
					const auto by = cause->As<RE::Actor>();
					if (by && Puppets::IsPuppet(by)) {
						const auto n = ++hitsOnUsByPuppets;
						if (n <= 20) {
							REX::INFO("WorldSync: our player was hit by puppet {:08X} (weapon {:08X}, projectile {:08X}, damage {:.1f}, flags {:08X}); {} so far", attacker,
								a_event.hitData.weapon.object ? a_event.hitData.weapon.object->GetFormID() : 0, a_event.projectileFormID,
								a_event.usesHitData ? a_event.hitData.totalDamage : -1.0f, a_event.usesHitData ? a_event.hitData.flags.underlying() : 0u, n);
						}
					} else if (by) {
						// A real blow on our player by an NPC acting here (ours, nobody's, or let go): counted with its damage, and
						// each logged at debug level, so the rig can set our own copies' blows beside the friends' reports of
						// theirs (Session's hits: dealt=; specs/tla/NpcAttack.tla). A mirrored NPC's (IsRegistered) is its runner's
						// blow replayed, which deals nothing here: not counted.
						if (!Puppets::IsRegistered(by)) {
							const float dealt = a_event.usesHitData && std::isfinite(a_event.hitData.totalDamage) ? (std::max)(a_event.hitData.totalDamage, 0.0f) : 0.0f;
							const auto  n = ++npcBlowsOnUs;
							npcBlowDamageOnUs.fetch_add(static_cast<std::uint32_t>(dealt * 10.0f));
							REX::DEBUG("WorldSync: our player was hit by {:08X} acting here (damage {:.1f}); {} such so far", attacker, dealt, n);
						}
						if (Protocol::IsSpawnRef(attacker)) {
							Spawns::OnPlayerHitBy(attacker);  // an encounter's actor that hurt our player: its run stands (Spawns' next frame)
						}
					}
				}
				// Our player shot a loose object: where it comes to rest is ours to report (MovedObjects). Or a destructible one
				// (a car, a barrel): the stages it passes are (Destructibles).
				if (byPlayer && !target->As<RE::Actor>()) {
					MovedObjects::OnHit(target->GetFormID());
					Destructibles::OnHit(target->GetFormID());
				}
				const auto victim = target->As<RE::Actor>();
				if (victim && Puppets::IsPuppet(victim) && (byPlayer || IsShareableRef(attacker) || Protocol::IsSpawnRef(attacker))) {
					if ((!byPlayer || friendlyFire) && a_event.usesHitData) {
						// An infinite blow (a console or script kill) still lands: sent as the largest number, which the server
						// holds to its cap per hit. One that is no number fails the test and is not sent.
						const float damage = (std::min)(a_event.hitData.healthDamage > 0.0f ? a_event.hitData.healthDamage : a_event.hitData.totalDamage,
							std::numeric_limits<float>::max());
						// (Our own vehicle's strike at the friend who rides on it: RiderStrike.h.)
						const auto weaponForm = a_event.hitData.weapon.object ? a_event.hitData.weapon.object->GetFormID() : 0;
						if (damage > 0.0f && !RiderStrikes::Struck(victim->GetFormID(), byPlayer, weaponForm, a_event.projectileFormID, damage)) {
							StandInHit hit{ victim->GetFormID(), damage, byPlayer, attacker, CopyWatch::BlowOf(a_event), CopyWatch::SourceOf(a_event) };
							if (!byPlayer) {
								DescribeHit(a_event.hitData, hit);
							}
							std::scoped_lock l{ inboxLock };
							standInHits.push_back(std::move(hit));
						}
					}
				}
				// Only damage dealt to others (not the attacker itself); each game reports its own hits: our player's, and
				// those of the actors our game runs (decided in Frame()). One made at runtime
				// is reported if it is shared (Frame() asks Spawns).
				const auto actor = target->As<RE::Actor>();
				if (actor && target != cause && (byPlayer || cause->As<RE::Actor>()) && (IsShareableRef(target->GetFormID()) || Protocol::IsSpawnRef(target->GetFormID())) && !Puppets::IsPuppet(actor)) {
					std::scoped_lock l{ inboxLock };
					if (byPlayer || hitInbox.size() < MAX_HIT_INBOX) {
						hitInbox.push_back({ target->GetFormID(), byPlayer ? Protocol::PLAYER_REF_ID : cause->GetFormID(), CopyWatch::BlowOf(a_event), CopyWatch::SourceOf(a_event),
							a_event.usesHitData && std::isfinite(a_event.hitData.healthDamage) ? (std::max)(a_event.hitData.healthDamage, 0.0f) : 0.0f });
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		HitWatcher hitWatcher;

		void HandleStoppedHit(const RE::TESHitEvent& a_event)
		{
			hitWatcher.Handle(a_event);
		}

		class ContainerWatcher :
			public RE::BSTEventSink<RE::TESContainerChangedEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent& a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
			{
				// What gets out of, or into, our copy of a friend's armor rack, and our own work on one: put right there, and never
				// anybody's loot.
				if (WorkshopSync::OnRackMoved(a_event.oldContainerFormID, a_event.newContainerFormID, a_event.baseObjectFormID, a_event.itemCount, a_event.referenceFormID)) {
					return RE::BSEventNotifyControl::kContinue;
				}
				// Shared storage's own changes (a friend's copy shown, a refused move undone) and Gifts' (a gift's copy, a take held
				// back or granted): never a move of the player's.
				// Trades' (giving a friend an item directly), and the player's moves into and out of its window: no container of the world.
				if (Storage::Applying() || Gifts::Applying() || Trades::Applying() || Trades::IsBox(a_event.oldContainerFormID) || Trades::IsBox(a_event.newContainerFormID)) {
					return RE::BSEventNotifyControl::kContinue;
				}
				// (What the session puts in isn't a move of anybody's here.)
				const bool gearInPile = applyingRemote == 0 &&
				                        StorageGuard::OnChanged(a_event.oldContainerFormID, a_event.newContainerFormID, a_event.baseObjectFormID, a_event.itemCount);
				// Only moves the local player makes. Changes we apply for other players go between a
				// container and nothing, so they never match and never echo back.
				using Protocol::PLAYER_REF_ID;
				std::optional<Move> move;
				const auto          count = a_event.itemCount;
				if (a_event.newContainerFormID == PLAYER_REF_ID && a_event.oldContainerFormID == 0) {
					// Picked up from the world. The event doesn't say which reference (referenceFormID is 0),
					// so Frame() pairs it with the item the player just activated. A copy of a friend's rack weapon that left
					// the world beside our player now is theirs to give back (RackDisplays).
					RackDisplays::OnPlayerPickedUp(a_event.baseObjectFormID);
					std::scoped_lock l{ inboxLock };
					pickupInbox.push_back(a_event.baseObjectFormID);
					return RE::BSEventNotifyControl::kContinue;
				}
				NoteScripted(a_event);
				if (a_event.oldContainerFormID != 0 && a_event.newContainerFormID != 0 && a_event.newContainerFormID != PLAYER_REF_ID && count > 0) {
					// A companion told to loot it (+C750B0, ID 2229922), or a script's move to somebody.
					Gifts::OnMovedAway(a_event.oldContainerFormID, a_event.baseObjectFormID, count);
				}
				if (!gearInPile) {
					NoteTaken(a_event);
				}
				// A settlement's workbench kept as shared storage: the engine's own changes there (a build's components out, a scrap's
				// in) are moves of ours, as the player's are, never a friend's change we apply (Storage.h).
				if (!gearInPile) {
					OnBenchChanged(a_event);
				}
				if (a_event.oldContainerFormID == 0 && a_event.newContainerFormID != 0) {
					// From nothing into a container: in workshop mode, maybe a scrap's components in its workbench (Drops). Never a
					// friend's put we make (applyingRemote: it comes in the call now, where the console's came a moment later).
					if (applyingRemote == 0) {
						Drops::OnAddedFromNowhere(a_event.newContainerFormID, a_event.baseObjectFormID, count);
					}
					return RE::BSEventNotifyControl::kContinue;
				}
				if (a_event.oldContainerFormID == PLAYER_REF_ID && a_event.newContainerFormID == 0) {
					// Dropped (or used up: Drops tells them apart): an item that may be given to a friend.
					if (a_event.referenceFormID == 0) {
						// Used up: in workshop mode at a friend's workbench, maybe for a build the shared pile can't pay for.
						Storage::PlayerUsed(a_event.baseObjectFormID, count);
					}
					Drops::OnLeftInventory(a_event.baseObjectFormID, count, a_event.referenceFormID);
					return RE::BSEventNotifyControl::kContinue;
				}
				if (count <= 0 || count > Protocol::MAX_ITEM_COUNT) {
					return RE::BSEventNotifyControl::kContinue;
				}
				// Into a container: maybe a piece on a power armor frame, which is our player's from then on and shows in friends'
				// games with its pieces (both look at what it is on the main thread).
				if (a_event.oldContainerFormID == PLAYER_REF_ID && a_event.newContainerFormID != 0) {
					NpcSync::OnPlayerPutInMade(a_event.newContainerFormID);
					ParkedSuits::OnPutIn(a_event.newContainerFormID);
				}
				// A plugin's reference, or one our game made at runtime that may be a container a player built (BuiltHolders:
				// LootSync::Report keeps only those of the runtime ones, on the main thread).
				const auto holder = [](std::uint32_t a_id) { return IsShareableRef(a_id) || Protocol::IsBuiltHolderRef(a_id); };
				if (a_event.newContainerFormID == PLAYER_REF_ID && holder(a_event.oldContainerFormID)) {
					move = Move{ a_event.oldContainerFormID, a_event.baseObjectFormID, -count };
				} else if (a_event.oldContainerFormID == PLAYER_REF_ID && holder(a_event.newContainerFormID)) {
					move = Move{ a_event.newContainerFormID, a_event.baseObjectFormID, count };
				}
				if (!move) {
					return RE::BSEventNotifyControl::kContinue;
				}
				// A weapon or armor put in a container may be a gift, and a take of one may be of a gift's copy: Gifts keeps
				// every move at the container its view watches (never a vendor's), so a take just after a trade isn't lost.
				Gifts::OnMoved(move->holder, move->item, move->count);
				const auto closed = Clock::time_point{ Clock::duration{ barterClosedAt.load() } };
				if (bartering || Clock::now() - closed < BARTER_TAIL) {
					++barterMoves;  // a trade
					return RE::BSEventNotifyControl::kContinue;
				}
				if (gearInPile) {
					return RE::BSEventNotifyControl::kContinue;  // told by its kind (TakeGearMoves)
				}
				std::scoped_lock l{ inboxLock };
				lootInbox.push_back(*move);
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		ContainerWatcher containerWatcher;

		// What no player moved at a runtime reference: a script's RemoveComponents, RemoveItem, AddItem or DropFirstObject (each
		// runs on the main thread after the frame, +114EEC0 and its like, and raises this event through the reference's own
		// +502B10, ID 2200947). Never a change of ours: the session's put in (applyingRemote) or our emptying of a new piece.
		void NoteScripted(const RE::TESContainerChangedEvent& a_event)
		{
			using Protocol::PLAYER_REF_ID;
			const auto oldId = a_event.oldContainerFormID;
			const auto newId = a_event.newContainerFormID;
			const auto count = a_event.itemCount;
			if (applyingRemote > 0 || ownContainerWork > 0 || oldId == PLAYER_REF_ID || newId == PLAYER_REF_ID || count <= 0 || count > Protocol::MAX_ITEM_COUNT) {
				return;
			}
			const bool outOf = Protocol::IsBuiltHolderRef(oldId);
			const bool into = Protocol::IsBuiltHolderRef(newId);
			if (!outOf && !into) {
				return;
			}
			std::scoped_lock l{ inboxLock };
			if (scriptedInbox.size() + 2 > MAX_SCRIPTED_INBOX) {
				++scriptedInboxFull;
				return;
			}
			if (outOf) {
				scriptedInbox.push_back({ oldId, a_event.baseObjectFormID, -count });
			}
			if (into) {
				scriptedInbox.push_back({ newId, a_event.baseObjectFormID, count });
			}
		}

		// Somebody else took something from a container or a body every game has: a companion told to loot it (+C750B0, ID
		// 2229922, each stack through the holder's RemoveItem, +500BA0), or any other NPC or script. The event comes inside that
		// call, with the holder's inventory locked: only noted here, in its place among our player's moves. Who the taker is
		// is asked on the main thread (LootSync's Report: only our companion's takes are told).
		void NoteTaken(const RE::TESContainerChangedEvent& a_event)
		{
			using Protocol::PLAYER_REF_ID;
			const auto oldId = a_event.oldContainerFormID;
			const auto newId = a_event.newContainerFormID;
			const auto count = a_event.itemCount;
			if (applyingRemote > 0 || ownContainerWork > 0 || oldId == PLAYER_REF_ID || newId == PLAYER_REF_ID || newId == 0 || count <= 0 || count > Protocol::MAX_ITEM_COUNT ||
				!IsShareableRef(oldId) || Storage::WatchesBench(oldId)) {  // (a watched workbench's: OnBenchChanged)
				return;
			}
			std::scoped_lock l{ inboxLock };
			if (lootInbox.size() >= MAX_TAKEN_INBOX) {
				++takenInboxFull;
				return;
			}
			lootInbox.push_back(Move{ oldId, a_event.baseObjectFormID, -count, newId });
		}

		// A change at a workbench shared storage keeps that isn't a move between it and our player (those are reported as any
		// loot) and isn't one of the session's changes WorldSync puts in (applyingRemote): the engine's. The components a build
		// or a craft takes out of it, and what a scrap or a recipe's leftovers put in, go out as moves of ours at it (a friend's
		// game: only while it views it; LootSync keeps the rest its own). What our scripts add or take there (a settlement's
		// day of food and water, its settlers' meals) is our world's: the host's game reports it, the keeper's word; a friend's
		// keeps it out of the one pile (Storage::LocalChange), or each game's production would go in. So does what another
		// container is emptied into it (a scrapped piece's contents: ours, never the session's). What an NPC takes out of it in
		// the host's game is no move of the player's: it keeps its taker, as NoteTaken's do (LootSync::BenchMove).
		void OnBenchChanged(const RE::TESContainerChangedEvent& a_event)
		{
			using Protocol::PLAYER_REF_ID;
			const auto oldId = a_event.oldContainerFormID;
			const auto newId = a_event.newContainerFormID;
			const auto count = a_event.itemCount;
			if (applyingRemote > 0 || oldId == PLAYER_REF_ID || newId == PLAYER_REF_ID || count <= 0 || count > Protocol::MAX_ITEM_COUNT) {
				return;
			}
			const bool        into = newId != 0 && Storage::WatchesBench(newId);
			const bool        outOf = !into && oldId != 0 && Storage::WatchesBench(oldId);
			if (!into && !outOf) {
				return;
			}
			const auto bench = into ? newId : oldId;
			const auto change = into ? count : -count;
			const bool local = !Storage::KeepsTrueCopies() && (Storage::Scripted() || (into && oldId != 0));
			if (Storage::Tracing()) {
				REX::INFO("Storage: trace {:08X} -> {:08X}: {} of {:08X} (scripted={} keeper={}): {}", oldId, newId, count, a_event.baseObjectFormID, Storage::Scripted(),
					Storage::KeepsTrueCopies(), local ? "kept local" : "a move of ours");
			}
			if (local) {
				Storage::LocalChange(bench, a_event.baseObjectFormID, change);
				return;
			}
			std::scoped_lock l{ inboxLock };
			lootInbox.push_back(LootSync::BenchMove(bench, a_event.baseObjectFormID, change, newId, Storage::KeepsTrueCopies()));
		}

		// Only a flag is set here (the event's thread); see bartering.
		class MenuWatcher :
			public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (IsCraftingMenu(a_event.menuName.c_str())) {
					Storage::OnWorkbenchMenu(a_event.opening);  // it may read the host's workbench: a view of its true copy
				}
				if (!a_event.opening && a_event.menuName == "ContainerMenu"sv) {
					containerOpenOn = 0;  // a copy looted is raised now (RaiseCopies)
					Storage::OnMenuClosed();  // a friend's storage viewed: the session's things leave our copy
					Gifts::OnMenuClosed();  // our copies of the gifts in it leave it
				}
				if (a_event.menuName == "BarterMenu"sv) {
					if (!a_event.opening) {
						barterClosedAt = Clock::now().time_since_epoch().count();
					}
					bartering = a_event.opening;
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		MenuWatcher menuWatcher;

		class ActivateWatcher :
			public RE::BSTEventSink<RE::TESActivateEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent& a_event, RE::BSTEventSource<RE::TESActivateEvent>*) override
			{
				const auto& target = a_event.objectActivated;
				const auto& by = a_event.actionRef;
				if (Lifts::Pressing()) {
					return RE::BSEventNotifyControl::kContinue;  // a friend's press, made in our player's name (Lifts.h)
				}
				if (by && by->IsPlayerRef()) {
					FrameLoans::OnPlayerActivated(target.get());  // their own fusion cores, before the game puts one into a friend's frame (FrameLoans.h)
					QuestSync::OnPlayerActivated();  // a menu it opens (a workbench, a bobblehead's inspection) is our player's (CatchUpMenus)
					BenchWatch::OnPlayerActivated(target.get());  // an E at a crafting bench is watched until its menu opens (GitHub #816)
					// With the dev channel on, every activation of our player's is said: what a rig's E landed on (a door, a friend's
					// stand-in in front of it, an NPC) tells a press the game took from one at something else. A press at nothing
					// raises no event.
					if (target && Config::Get().devChannel) {
						const auto base = target->GetObjectReference();
						REX::INFO("WorldSync: our player activated {:08X} (base {:08X}, form type {})", target->GetFormID(), base ? base->GetFormID() : 0,
							base ? static_cast<int>(base->GetFormType()) : -1);
					}
				}
				if (const auto pressed = ForeignScene::Pressed(target ? target->GetFormID() : 0, by && by->IsPlayerRef()); pressed != 0) {
					std::scoped_lock l{ inboxLock };
					pressedInbox = pressed;
				}
				if (target && by && by->IsPlayerRef() && target->IsCreated()) {
					Drops::OnActivated(target->GetFormID());  // perhaps a copy of an item a friend dropped: Take asks the server
				}
				// An NPC opening a door: only taken here (the event's thread), and looked at in Frame().
				if (target && by && !by->IsPlayerRef() && by->Is(RE::ENUM_FORM_ID::kACHR) && IsShareableRef(target->GetFormID())) {
					const auto doorBase = target->GetObjectReference();
					if (doorBase && doorBase->Is(RE::ENUM_FORM_ID::kDOOR)) {
						std::scoped_lock l{ inboxLock };
						npcDoorInbox.push_back({ target->GetFormID(), by->GetFormID() });
					}
					return RE::BSEventNotifyControl::kContinue;
				}
				if (!target || !by || !by->IsPlayerRef() || !IsShareableRef(target->GetFormID())) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto base = target->GetObjectReference();
				std::scoped_lock l{ inboxLock };
				activateInbox.push_back({ target->GetFormID(), base ? base->GetFormID() : 0, {}, PlaceOf(target.get()) });
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		ActivateWatcher activateWatcher;

		// A plant picked: only the reference is taken here (the event's thread); see FloraShare.
		class HarvestWatcher :
			public RE::BSTEventSink<RE::TESHarvestEvent::ItemHarvested>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESHarvestEvent::ItemHarvested& a_event, RE::BSTEventSource<RE::TESHarvestEvent::ItemHarvested>*) override
			{
				const auto ref = a_event.referenceHarvested;
				const auto by = a_event.harvestedBy;
				const auto id = ref ? ref->GetFormID() : 0;
				if (FloraShare::Reports(by && by->IsPlayerRef(), IsShareableRef(id))) {
					std::scoped_lock l{ inboxLock };
					if (harvestInbox.size() < MAX_HARVEST_INBOX) {
						harvestInbox.push_back(id);
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		HarvestWatcher harvestWatcher;

		// Our player equipping something: using up food or a stim is one too, which Drops tells from a drop by it.
		class EquipWatcher :
			public RE::BSTEventSink<RE::TESEquipEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent& a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
			{
				if (a_event.equipped && a_event.actor && a_event.actor->IsPlayerRef()) {
					Drops::OnEquipped(a_event.baseObject);
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		EquipWatcher equipWatcher;

		constexpr std::uint32_t FEATURED_ITEM_KEYWORD = 0x001B3FAC;  // bobbleheads and magazines

		// What kind of item a base form is, for LootScope (the quest-alias fact is the holder's, see
		// HoldsAsQuestItem).
		LootScope::ItemFacts ReadItemFacts(RE::TESForm* a_item)
		{
			using Item = LootScope::Item;
			using Type = RE::ENUM_FORM_ID;
			LootScope::ItemFacts facts;
			if (!a_item) {
				return facts;
			}
			switch (a_item->GetFormType()) {
			case Type::kKEYM:
				facts.kind = Item::kKey;
				break;
			case Type::kNOTE:
				facts.kind = Item::kNote;
				break;
			case Type::kBOOK:
				facts.kind = Item::kBook;
				break;
			case Type::kWEAP:
				facts.kind = Item::kWeapon;
				break;
			case Type::kARMO:
				facts.kind = Item::kArmor;
				break;
			case Type::kMISC:
				facts.kind = Item::kMisc;
				break;
			case Type::kAMMO:
				facts.kind = Item::kAmmo;
				break;
			case Type::kALCH:
				facts.kind = Item::kAid;
				break;
			case Type::kINGR:
				facts.kind = Item::kIngredient;
				break;
			case Type::kCMPO:
				facts.kind = Item::kComponent;
				break;
			default:
				return facts;
			}
			const auto keywords = a_item->As<RE::BGSKeywordForm>();
			facts.featured = keywords && keywords->HasKeywordID(FEATURED_ITEM_KEYWORD);
			return facts;
		}

		constexpr std::uint32_t PLAYER_BASE = 0x00000007;     // the player's NPC
		constexpr std::uint32_t PLAYER_FACTION = 0x0001C21C;  // PlayerFaction

		bool OwnedByPlayer(const RE::TESForm* a_owner)
		{
			return a_owner && (a_owner->GetFormID() == PLAYER_BASE || a_owner->GetFormID() == PLAYER_FACTION);
		}

		// A container that keeps what the player puts in it (LootScope::IsStorage), so a friend's copy of it may hold their
		// stash: one the player owns, or whose cell they own (a home bought: FFDiamondCity02 gives Home Plate's cell to
		// PlayerFaction); a settlement's workbench or a piece built there; or one in the build area of a settlement the
		// player owns (WorkshopScript.SetOwnedByPlayer makes the player's NPC the workbench's owner). A Sanctuary house's
		// dresser is a roll of loot until Sanctuary is the player's.
		bool IsStorage(RE::TESObjectREFR* a_ref)
		{
			LootScope::StorageFacts facts;
			const auto              cell = a_ref->GetParentCell();
			facts.playerOwned = OwnedByPlayer(a_ref->GetOwner()) || (cell && OwnedByPlayer(cell->GetOwner()));
			facts.workshopItem = WorkshopSync::IsWorkbenchAnchor(a_ref) || WorkshopSync::WorkbenchOf(*a_ref) != nullptr;
			if (!facts.playerOwned && !facts.workshopItem) {
				const auto bench = RE::Workshop::FindNearestValidWorkshop(*a_ref);
				// Ours through a raid of our player's on it too: what stands there stays the settlement's storage.
				facts.inOwnedSettlement = bench && RaidSettlements::Owns(bench) && RE::Workshop::IsLocationWithinBuildableArea(*bench, a_ref->data.location);
			}
			return LootScope::IsStorage(facts);
		}

		// IsStorage, looked up again after STORAGE_FOR (a settlement taken, a home bought): each move and each friend's change
		// asks it, and the nearest workbench is a search.
		constexpr auto STORAGE_FOR = std::chrono::seconds{ 5 };
		std::unordered_map<std::uint32_t, std::pair<bool, Clock::time_point>> storageSeen;  // main thread

		bool StorageOf(RE::TESObjectREFR* a_ref)
		{
			const auto now = Clock::now();
			if (const auto it = storageSeen.find(a_ref->GetFormID()); it != storageSeen.end() && now - it->second.second < STORAGE_FOR) {
				return it->second.first;
			}
			if (storageSeen.size() >= 256) {
				std::erase_if(storageSeen, [&](const auto& a_entry) { return now - a_entry.second.second >= STORAGE_FOR; });
			}
			const bool storage = IsStorage(a_ref);
			storageSeen[a_ref->GetFormID()] = { storage, now };
			return storage;
		}

		// What holds the items, for LootScope: a reference ID from either end of a move.
		LootScope::HolderFacts ReadHolderFacts(std::uint32_t a_id)
		{
			using Holder = LootScope::Holder;
			LootScope::HolderFacts facts;
			if (!IsShareableRef(a_id)) {
				// A container a player built, ours or our copy of a friend's (BuiltHolders): a container that keeps what is put
				// in it (storage: never a roll of loot), shared as a plugin's chest is.
				if (Protocol::IsBuiltHolderRef(a_id)) {
					if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id); ref && WorkshopSync::BuiltContainerKey(*ref)) {
						facts.kind = Holder::kContainer;
						facts.storage = true;
						return facts;
					}
				}
				facts.kind = a_id == Protocol::PLAYER_REF_ID ? Holder::kPlayer : Holder::kRuntime;
				return facts;
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			if (!ref || ref->IsDeleted()) {
				return facts;
			}
			if (const auto actor = ref->As<RE::Actor>()) {
				if (actor->IsPlayerRef() || Puppets::IsPuppet(actor)) {
					facts.kind = Holder::kPlayer;
					return facts;
				}
				facts.kind = Holder::kActor;
				facts.alive = !actor->IsDead(false);
				facts.knownDead = dead.Contains(a_id);
				facts.companion = NpcSync::IsOurCompanion(actor);  // holds what we gave them: a friend's loot says nothing of ours
				return facts;
			}
			const auto base = ref->GetObjectReference();
			if (base && base->Is(RE::ENUM_FORM_ID::kCONT)) {
				facts.kind = Holder::kContainer;
				facts.storage = StorageOf(ref);
			} else if (base && base->Is(RE::ENUM_FORM_ID::kFURN)) {
				facts.kind = Holder::kFurniture;  // a power armor frame
			}
			// A settlement's workbench holds what we gave it (as WorkshopSync finds them: the anchor, not every
			// reference with workshop data).
			facts.workshop = WorkshopSync::IsWorkbenchAnchor(ref);
			facts.sharedBench = facts.workshop && Storage::SharedBench(a_id);  // the host's, kept for the session (Storage.h)
			facts.vendorChest = vendorChests.contains(a_id);
			return facts;
		}

		// Each faction's merchant container, once game data is loaded.
		void FindVendorChests()
		{
			const auto data = RE::TESDataHandler::GetSingleton();
			if (!data) {
				return;
			}
			std::size_t unknown = 0;
			for (const auto faction : data->GetFormArray<RE::TESFaction>()) {
				const auto chest = faction ? faction->vendorData.merchantContainer : nullptr;
				// Like a linked reference (see LinkedTargets), the field may still hold the form ID the engine
				// read from the file rather than the reference.
				const auto raw = reinterpret_cast<std::uintptr_t>(chest);
				const auto id = raw <= 0xFFFFFFFFull ? static_cast<std::uint32_t>(raw) : chest->GetFormID();
				if (!IsShareableRef(id)) {
					continue;
				}
				// No reference by that ID: a reference the engine put below 4 GB would look like this, and
				// its chest would be missing from the set (its trades are still kept by the barter menu).
				if (raw <= 0xFFFFFFFFull && !SaveGuard::LookUp<RE::TESObjectREFR>(id)) {
					++unknown;
				}
				vendorChests.insert(id);
			}
			REX::INFO("WorldSync: {} vendor chests ({} not found as references)", vendorChests.size(), unknown);
		}

		// Whether a container holds the item as part of a quest (it's in a quest alias).
		bool HoldsAsQuestItem(RE::TESObjectREFR* a_container, const RE::TESForm* a_item)
		{
			const auto list = a_container->inventoryList;
			if (!list) {
				return false;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (entry.object != a_item) {
					continue;
				}
				for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
					if (stack->extra && stack->extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray)) {
						return true;
					}
				}
			}
			return false;
		}

		// The engine's side of the loot (LootSync). Main thread only.
		class EngineWorld final :
			public LootSync::World
		{
		public:
			// CanApply(), when the caller worked it out once for everything it offers (a whole world state).
			std::optional<bool> inWorld;

			bool Loaded(std::uint32_t a_holder) override
			{
				if (!(inWorld ? *inWorld : InWorld() && !Story::InOpening())) {  // in the opening: once they're out
					return false;
				}
				// In a cell, loaded or not (a reference of a cell the game let go of keeps its cell): one in none is
				// between places, or on its way out, and waits.
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_holder);
				return ref && !ref->IsDeleted() && ref->GetParentCell();
			}

			// A corpse or an NPC takes a friend's loot only once the engine has it ready and quiet (Equipment::ReadyForItems): the
			// change (a removeitem or additem) queues inventory work in the engine for the actor, which reads its 3D a frame or
			// more later. Loaded is true for an actor of a cell that is not loaded here (it has a cell), and for one whose 3D
			// has just come in: a host's game crashed in that queue (AttachEnchantmentVisuals) as a friend joined and the loot
			// was caught up. A container is never an actor: always ready.
			bool ReadyForItems(std::uint32_t a_holder) override
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_holder);
				const auto actor = ref && !ref->IsDeleted() ? ref->As<RE::Actor>() : nullptr;
				if (!actor || actor->IsPlayerRef() || Puppets::IsPuppet(actor)) {
					return true;
				}
				return Equipment::ReadyForItems(actor, "loot change");
			}

			void ItemWorked(std::uint32_t a_holder) override
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_holder);
				if (const auto actor = ref && !ref->IsDeleted() ? ref->As<RE::Actor>() : nullptr) {
					Equipment::ItemWorkDone(actor);
				}
			}

			// A settlement's workbench shared storage keeps, though Loaded says no: a persistent reference far from our player,
			// which seems to be in no cell then (an NPC of an unloaded cell logs cell 0 here too). A friend's take at such a
			// workbench of the host's waited for the host to come near, while the server's book had it taken (the rig, a supply
			// line far from both players). The engine takes from it there for a build's supply lines
			// (Workshop::RemoveItemFromWorkshopContainers' RemoveItem) and its scripts add the day's production to it, so
			// Storage's change goes in there too (ApplyAtBench: the same RemoveItem and AddObjectToContainer).
			bool FromAfar(std::uint32_t a_holder) override
			{
				if (!(inWorld ? *inWorld : InWorld() && !Story::InOpening())) {
					return false;
				}
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_holder);
				return ref && !ref->IsDeleted() && Storage::WatchesBench(a_holder) && WorkshopSync::IsWorkbenchAnchor(ref);
			}

			LootScope::HolderFacts Holder(std::uint32_t a_holder) override { return ReadHolderFacts(a_holder); }

			// Containers players built (BuiltHolders): the piece one of ours is, and our copy of a friend's piece.
			std::optional<BuiltHolders::Key> BuiltKeyOf(std::uint32_t a_holder) override
			{
				const auto ref = Protocol::IsBuiltHolderRef(a_holder) ? SaveGuard::LookUp<RE::TESObjectREFR>(a_holder) : nullptr;
				const auto key = ref ? WorkshopSync::BuiltContainerKey(*ref) : std::nullopt;
				return key ? std::optional{ BuiltHolders::Key{ key->first, key->second } } : std::nullopt;
			}

			std::uint32_t CopyOf(const BuiltHolders::Key& a_key) override { return WorkshopSync::LiveCopyOf(a_key.builder, a_key.ref); }

			// A refused move of ours at one of those undone (LootSync's BuiltRefused): Storage changes our player, unreported.
			std::int64_t ChangePlayer(const StorageView::PlayerChange& a_change) override { return Storage::UndoOnPlayer(a_change); }

			void Reordered(const Protocol::ContainerChange& a_change, std::int64_t a_wanted, std::int64_t a_moved) override
			{
				REX::WARN("WorldSync: a friend's change of {} of {:08X} at {:08X} is numbered before our player's own move of it in the same moment: {} of it {} "
						  "our player's inventory ({} moved)",
					a_change.count, a_change.item, a_change.container, a_wanted < 0 ? -a_wanted : a_wanted, a_wanted < 0 ? "went back out of" : "came into", a_moved);
				if (a_wanted < 0) {
					Hud::Notify(Text::Get("gifts.taken_first"));  // "A friend took it first"
				}
			}

			std::vector<LootSync::Stack> Stacks(std::uint32_t a_holder) override
			{
				std::vector<LootSync::Stack> stacks;
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_holder);
				const auto list = ref && !ref->IsDeleted() ? ref->inventoryList : nullptr;
				if (!list) {
					return stacks;
				}
				RE::BSAutoReadLock l{ list->rwLock };
				for (auto& entry : list->data) {
					if (!entry.object) {
						continue;
					}
					bool alias = false;
					for (auto stack = entry.stackData.get(); stack && !alias; stack = stack->nextStack.get()) {
						alias = stack->extra && stack->extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
					}
					const auto count = entry.GetCount();
					stacks.push_back({ entry.object->GetFormID(), static_cast<std::int32_t>((std::min)(count, static_cast<std::uint32_t>(Protocol::MAX_ITEM_COUNT))), alias });
				}
				return stacks;
			}

			bool Stocked(std::uint32_t a_holder) override
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_holder);
				return ref && !ref->IsDeleted() && ref->inventoryList != nullptr;
			}

			LootScope::ItemFacts Item(std::uint32_t a_item) override
			{
				if (Protocol::IsGearNumber(a_item)) {
					const auto entry = Storage::Gear().Find(a_item);
					auto       facts = ReadItemFacts(entry ? RE::TESForm::GetFormByID(entry->base) : nullptr);
					facts.numbered = true;
					return facts;
				}
				return ReadItemFacts(RE::TESForm::GetFormByID(a_item));
			}

			std::optional<std::map<std::uint32_t, std::int64_t>> Gear(std::uint32_t a_holder) override
			{
				if (!Storage::GearOn()) {
					return std::map<std::uint32_t, std::int64_t>{};
				}
				const auto stacks = Gifts::OwnStacks(a_holder);
				if (!stacks) {
					return std::nullopt;
				}
				auto counted = Storage::Gear().Count(*stacks);
				if (!counted) {
					Storage::GearUncounted(a_holder);
				}
				return counted;
			}

			bool QuestAlias(std::uint32_t a_holder, std::uint32_t a_item) override
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_holder);
				const auto item = RE::TESForm::GetFormByID(a_item);
				return ref && item && HoldsAsQuestItem(ref, item);
			}

			void Apply(const Protocol::ContainerChange& a_change) override
			{
				// LootScope keeps the player and stand-ins out already (Holder::kPlayer); judged once more where it is done.
				if (!Equipment::MayChange(SaveGuard::LookUp<RE::TESObjectREFR>(a_change.container), OwnGear::Change::kContainer)) {
					return;
				}
				// And only ever an item an inventory holds (LootScope judged it one already): a console additem of anything else (an
				// NPC, a projectile) a modified game names is never run.
				if (!ItemCopies::InventoryObject(a_change.item)) {
					return;
				}
				Storage::SessionChanges(a_change.container);
				// A workbench shared storage keeps: put in as one of Storage's own changes, there and then (a console command's
				// change reaches ContainerWatcher too late to be told from the engine's own, which we report there).
				if (Storage::ApplyAtBench(a_change)) {
					return;
				}
				PutInNow(a_change);
			}

			// The session's share out of a copy that goes: out of its inventory before the copy's delete and the move of what is
			// left (InventoryStacks::MoveAll) right after (the rig, with the console's queued removeitem: a crate carried over a
			// cell edge, its shared stimpaks doubled in the copy made again; scrapped, they came to the pockets too). Apply puts
			// every change in there and then now too; this one is never a workbench's.
			void TakeOutNow(const Protocol::ContainerChange& a_change) override
			{
				if (a_change.count >= 0 || !Equipment::MayChange(SaveGuard::LookUp<RE::TESObjectREFR>(a_change.container), OwnGear::Change::kContainer)) {
					return;
				}
				PutInNow(a_change);
			}

			// A friend's move at a container of ours that was scrapped before it came. A watched workbench's change is told as a
			// move of ours, as the scrap's own were: Apply makes it as one of Storage's, which the watcher leaves out.
			void AtScrapBench(const Protocol::ContainerChange& a_change) override
			{
				Apply(a_change);
				if (Storage::WatchesBench(a_change.container)) {
					ReportBenchMove(a_change.container, a_change.item, a_change.count);
				}
				REX::INFO("WorldSync: a friend's move of {} of {:08X} came after their container was scrapped here: made at workbench {:08X}, where the rest went", a_change.count,
					a_change.item, a_change.container);
			}

			// Shared storage: who keeps a container, and our view of a friend's (Storage).
			StorageView::Keeper Keeper(std::uint32_t a_holder) override { return Storage::KeeperOf(a_holder); }

			std::optional<std::uint32_t> ViewFrom(std::uint32_t a_holder) override { return Storage::ViewFrom(a_holder); }

			std::uint32_t KeptSince(std::uint32_t a_holder) override { return Storage::KeptSince(a_holder); }

			bool Aliased(std::uint32_t a_holder, std::uint32_t a_item) override { return Storage::Aliased(a_holder, a_item); }

			// The one pile (Storage).
			bool PileChange(const Protocol::IndexedContainerChange& a_change) override { return Storage::PileChange(a_change); }

			bool PileBack(std::uint32_t a_index) override { return Storage::PileBack(a_index); }
			bool OwnShare(std::uint32_t a_index) override { return Storage::OwnShare(a_index); }
			bool PlayerHere() override { return Storage::PlayerHere(); }

			void CopyMoved(const Protocol::ContainerChange& a_change, bool a_ours) override { Storage::CopyMoved(a_change, a_ours); }
			void ShowGear(const Protocol::ContainerChange& a_change) override { Storage::ShowGear(a_change); }
			std::int64_t GearShown(std::uint32_t a_holder, std::uint32_t a_item) override { return Storage::GearShown(a_holder, a_item); }
			bool KeepsPile() override { return Storage::KeepsPile(); }
			void TooManyKinds(std::uint32_t a_holder) override { Storage::TooManyKinds(a_holder); }
			std::optional<std::int64_t> GearHere(std::uint32_t a_holder, std::uint32_t a_item) override { return Storage::GearHere(a_holder, a_item); }
			bool CanMake(std::uint32_t a_item) override { return Storage::CanMake(a_item); }
			std::int64_t PutGear(const Protocol::ContainerChange& a_change) override { return Storage::PutGear(a_change); }
			std::int64_t TakeGear(const Protocol::ContainerChange& a_change, bool a_toPlayer) override { return Storage::TakeGear(a_change, a_toPlayer); }

			std::optional<std::int64_t> PutThere(std::uint32_t a_holder, std::uint32_t a_item) override { return Storage::PutThere(a_holder, a_item); }

			void Rewound(std::uint32_t a_next) override { Storage::Rewound(a_next); }

			void Corrected(const LootSync::Corrected& a_told) override { Storage::Corrected(a_told); }

			bool UsedByUs(std::uint32_t a_holder) override { return Storage::UsedByPlayer(a_holder); }

			bool PerPlayerLoot() override { return lootRule.PerPlayerLoot(); }

			bool OurCompanion(std::uint32_t a_taker) override
			{
				const auto actor = SaveGuard::LookUp<RE::Actor>(a_taker);
				const auto session = NpcSync::SessionId(a_taker);
				return actor && CompanionRules::TakesForUs(NpcSync::IsOurCompanion(actor), session ? NpcSync::Owner(session) : 0, NpcSync::LocalPlayer());
			}

			bool IsNpc(std::uint32_t a_taker) override
			{
				const auto actor = SaveGuard::LookUp<RE::Actor>(a_taker);
				return actor && !actor->IsPlayerRef() && !Puppets::IsPuppet(actor) && !NpcSync::IsOurCompanion(actor) && !Companions::FollowsFriend(a_taker);
			}

			bool Reporting(const Protocol::ContainerChange& a_change) override { return Storage::Reporting(a_change); }
			std::int32_t OwnTaken(const Protocol::ContainerChange& a_change) override { return Storage::OwnTaken(a_change); }

			void OwnStorage(const Protocol::IndexedContainerChange& a_change, bool a_lacking) override { Storage::OwnStorage(a_change, a_lacking); }

			void CopyShort(std::uint32_t a_holder) override { Storage::CopyShort(a_holder); }

			void OwnPut(std::uint32_t a_holder) override { Storage::OwnPut(a_holder); }

			void OthersTook(std::uint32_t a_holder) override { Storage::OthersTook(a_holder); }

			void Short(std::uint32_t a_index, const Protocol::ContainerChange& a_change, std::int32_t a_missing) override
			{
				Storage::Short(a_index, a_change, a_missing);
			}

		private:
			// A friend's change put into our world there and then, as the console's removeitem or additem would put it in a
			// moment later (InventoryNow.h): what LootSync reads next (its own bookkeeping, the next change to the same holder,
			// a copy's delete and the move of what is left) finds it in. Adds and takes alike, so they stay in their order. The
			// container-changed events it raises come in the call: applyingRemote keeps them from ever being taken for ours.
			void PutInNow(const Protocol::ContainerChange& a_change)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_change.container);
				const auto object = ItemCopies::InventoryObject(a_change.item);
				if (!ref || !object || a_change.count == 0) {
					return;
				}
				const auto count = static_cast<std::int32_t>((std::min)(std::abs(static_cast<std::int64_t>(a_change.count)), std::int64_t{ Protocol::MAX_ITEM_COUNT }));
				Trace::Mark(Trace::MarkId::kLootApply, a_change.container, a_change.item);  // the engine trace's ring, when it records
				++applyingRemote;  // never our own change (ContainerWatcher)
				if (a_change.count < 0) {
					InventoryNow::Remove(ref, object, count);
				} else {
					InventoryNow::Add(ref, object, count);
				}
				--applyingRemote;
			}
		};

		EngineWorld engine;

		// What waits for a_container tried again, as it loads or a sweep comes to it (see ApplyWaiting).
		std::size_t RetryContainer(std::uint32_t a_container, bool a_inWorld)
		{
			if (!a_inWorld) {
				return 0;
			}
			engine.inWorld = true;
			const auto done = loot.Retry(a_container, engine);
			engine.inWorld.reset();
			return done;
		}

		// Whether a_holder's own script acts on what is put in it.
		bool OwnPuts(std::uint32_t a_holder)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_holder);
			return ref && BaseScripts::Handles(*ref, "OnItemAdded");
		}

		// The player's own moves, and what others took (Move::taker): those that are the session's are reported.
		void ReportMoves(const std::vector<Move>& a_moves)
		{
			for (const auto& move : a_moves) {
				if (move.taker != 0) {
					continue;
				}
				Storage::PlayerMoved(move.holder);
				// A weapon or armor put in a container: a friend's game would get a plain copy, so it isn't shared there.
				// Our player is told once a session how to give it instead. (With the host's bContainerGifts, one put in a gift's place
				// is given: Gifts.) Nor said of a container whose own script has what is put in it (a weapon rack shows it: RackDisplays).
				if (move.count > 0 && !Gifts::GivesIn(move.holder) && LootScope::Of(ReadHolderFacts(move.holder), ReadItemFacts(RE::TESForm::GetFormByID(move.item)), LootScope::Direction::kPut) ==
										  LootScope::Scope::kWeaponArmor &&
					!OwnPuts(move.holder)) {
					Drops::OnKeptInContainer();
				}
			}
			for (auto& packet : loot.Report(a_moves, engine)) {
				if (const auto change = Protocol::PeekType(packet) == Protocol::MessageType::kReportContainer ? Protocol::DecodeContainerChange(packet) : std::nullopt) {
					Trace::Mark(Trace::MarkId::kLootSent, change->container, change->item);  // the engine trace's ring, when it records
				}
				Queue(std::move(packet));
			}
		}

		// ... and with them the weapons and armor moved at containers of the pile (StorageGuard::Take), by our numbers.
		void ReportWithGear(std::vector<Move> a_moves)
		{
			const auto gear = StorageGuard::Take([](std::uint32_t a_who) {
				return a_who == Protocol::PLAYER_REF_ID ? PileStacks::By::kPlayer :
				       engine.OurCompanion(a_who)       ? PileStacks::By::kCompanion :
				       engine.IsNpc(a_who)              ? PileStacks::By::kNpc :
				                                          PileStacks::By::kOther;
			});
			a_moves.insert(a_moves.end(), gear.moves.begin(), gear.moves.end());
			ReportMoves(a_moves);
			for (const auto container : gear.again) {
				Storage::GearUnknown(container);
			}
		}

		void ReportScripted(const std::vector<MachineShare::Change>& a_changes)
		{
			std::vector<Move> moves;
			moves.reserve(a_changes.size());
			for (const auto& change : a_changes) {
				moves.push_back({ change.holder, change.item, change.count });
			}
			for (auto& packet : loot.ReportMachines(moves, engine)) {
				Queue(std::move(packet));
			}
		}

		// What scripts moved since the last frame, at containers our player built, summed; then each sum that is due is
		// reported (MachineShare::ScriptedMoves). a_players: our player's moves about to be reported, which a sum at the same
		// container goes before. a_all: everything goes now (a save or a load).
		void ShareScripted(const std::vector<Move>& a_scripted, const std::vector<Move>& a_players, bool a_all)
		{
			const auto now = Clock::now();
			// (a burst names the same few references: each is asked about once)
			std::unordered_map<std::uint32_t, bool> ours;
			for (const auto& move : a_scripted) {
				auto it = ours.find(move.holder);
				if (it == ours.end()) {
					const auto key = engine.BuiltKeyOf(move.holder);
					it = ours.emplace(move.holder, key && key->builder == 0).first;
				}
				if (it->second) {
					scriptedMoves.Add(move.holder, move.item, move.count, now);
				}
			}
			if (!loot.TellsMachines()) {
				// Kept until the session can hear them. Too many: a join says what our pieces should hold (Overtold).
				if (scriptedMoves.Size() > MachineShare::ScriptedMoves::MAX_SUMS) {
					scriptedMoves.Clear();
				}
				return;
			}
			if (a_all) {
				ReportScripted(scriptedMoves.All());
				return;
			}
			for (const auto& move : a_players) {
				ReportScripted(scriptedMoves.At(move.holder));
			}
			if (now < nextScripted) {
				return;
			}
			nextScripted = now + SCRIPTED_EVERY;
			if (CanApply()) {
				std::vector<MachineShare::Change> shorts;
				for (const auto& move : loot.Overtold(engine, [&](std::uint32_t a_holder) { ReportScripted(scriptedMoves.At(a_holder)); })) {
					REX::INFO("WorldSync: our piece {:08X} holds {} fewer of {:08X} than the session has there (an older save, or changes lost on the way): told so", move.holder, -move.count,
						move.item);
					shorts.push_back({ move.holder, move.item, move.count });
				}
				ReportScripted(shorts);
			}
			if (scriptedMoves.Size() == 0) {
				return;
			}
			const auto friends = RemotePlayers::List();
			ReportScripted(scriptedMoves.Due(now, [&](std::uint32_t a_holder) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_holder);
				const auto cell = ref ? ref->GetParentCell() : nullptr;
				return cell && std::ranges::any_of(friends, [&](const RemotePlayers::Info& a_friend) {
					const auto at = RemotePlayers::PositionIn(a_friend.id, cell);
					return at && at->GetDistance(ref->data.location) <= SCRIPTED_NEAR;
				});
			}));
		}

		// A death our game reported as a friend's kill (a_killer, not 0): our report goes to everyone but us, so the kill
		// feed's line is shown here as the report shows it there (a_local: our game's own id for the NPC, for its name).
		void ShowFriendsKill(std::uint32_t a_local, std::uint32_t a_id, std::uint32_t a_killer)
		{
			if (a_killer == 0) {
				return;
			}
			if (++friendsKills <= 20) {
				REX::INFO("WorldSync: {:08X} died of player {}'s blow here: reported as their kill", a_id, a_killer);
			}
			Party::OnActorDied({ .refId = a_local, .playerId = a_killer, .killed = true });
		}

		// Deaths in our world: reported, unless someone else reported them (we caused those because they did).
		// Our player's kill: theirs, or our companion's (CopyHealth::Credited).
		bool KilledByUs(const Killers& a_killers, std::uint32_t a_id)
		{
			const auto it = a_killers.find(a_id);
			return it != a_killers.end() && CopyHealth::Credited(CopyWatch::CauseOf(it->second), NpcSync::LocalPlayer());
		}

		// a_atFall: reported as they began to fall (ReportFalling); their death events, at the end of the fall, say where
		// the corpse came to rest if it was thrown or fell elsewhere meanwhile (Protocol::CORPSE_REST_WINDOW).
		void ReportDeaths(const std::vector<std::uint32_t>& a_deaths, const Killers& a_killers, bool a_atFall = false)
		{
			for (const auto id : a_deaths) {
				// Gone down, not dead: it gets up again (Dogmeat at the end of his health). Never reported, nor known dead
				// here: the session would have it dead for good.
				if (const auto actor = SaveGuard::LookUp<RE::Actor>(id); actor && GetsUp(actor)) {
					if (++downNotDead <= 20) {
						REX::INFO("WorldSync: {:08X} went down but gets up again; not reported dead", id);
					}
					continue;
				}
				if (dead.Add(id, Clock::now())) {
					dead.Reported(id);  // ours: an owner named for it in the next moments crossed this report (SessionDeaths::OnOwned)
					// Our kill, of a friend's NPC too: a grenade's, a mine's or a fire's blows name no attacker, so no hit
					// of ours told the server we fight it. The takeover claim leaves this frame, the death next frame
					// (Session::Frame), so the server believes it (Server.cpp, handleDeath).
					if (KilledByUs(a_killers, id)) {
						NpcSync::OnLocalInteraction(id);
					}
					const auto corpse = SaveGuard::LookUp<RE::Actor>(id);
					const auto at = corpse && corpse->Get3D() ? corpse->data.location : RE::NiPoint3{};  // a script can kill one with no 3D
					const auto credit = NpcHold::CreditOf(KilledByUs(a_killers, id), friendsBlows.On(id, Clock::now()), friendsBlows.FelledByTheirNpc(id, Clock::now()));
					ReportDead({ .refId = id, .killed = credit.killed, .x = at.x, .y = at.y, .z = at.z, .killerId = credit.killerId });
					ShowFriendsKill(id, id, credit.killerId);
					if (a_atFall && corpse && corpse->Get3D()) {
						dead.FellReported(id, { at.x, at.y, at.z });
					}
				} else if (const auto fell = dead.TakeFell(id)) {
					// Its death event, the fall over: the same death once more, not a kill, if the corpse lies elsewhere now.
					const auto corpse = SaveGuard::LookUp<RE::Actor>(id);
					if (corpse && corpse->Get3D() && corpse->data.location.GetDistance(RE::NiPoint3{ (*fell)[0], (*fell)[1], (*fell)[2] }) > CORPSE_SLACK) {
						const auto& at = corpse->data.location;
						ReportDead({ .refId = id, .x = at.x, .y = at.y, .z = at.z });
						++restsReported;
					}
				}
				dead.SawDead(id);  // ours, or the kill we ran for another game's report: it fell here
				reports.Forget(id);
				pendingHealth.erase(id);
				friendsBlows.Forget(id);
			}
		}

		// The NPCs our game runs that began to fall since the last frame (their dying events) are reported dead now
		// (NpcHold::ReportAtFall), not when their death event comes at the end of the fall: the friends' copies would
		// stand and fight for those seconds. The kill credit is the dying event's killer, as the death event's would be,
		// or the friend's whose blow took the last of its health here (ReportDeaths names them).
		void ReportFalling(const std::vector<std::uint32_t>& a_dying, const Killers& a_killers)
		{
			const auto local = NpcSync::LocalPlayer();
			std::vector<std::uint32_t> fell;  // not `falling`, the book above
			for (const auto id : a_dying) {
				const bool friendsBlow = friendsBlows.Felled(id, Clock::now());  // kept: ReportDeaths credits it, now or at the death event
				const auto actor = local != 0 && !dead.Contains(id) ? LoadedActor(id) : nullptr;
				if (actor && actor->IsDead(false) && NpcHold::ReportAtFall(NpcSync::Owner(id) == local, a_killers.contains(id), friendsBlow, GetsUp(actor))) {
					fell.push_back(id);
				}
			}
			ReportDeaths(fell, a_killers, true);
		}

		// Our own spawns that began to fall since the last frame (their dying events) are reported dead now, under their
		// spawn ids (NpcHold::ReportSpawnAtFall), not seconds later when their death event comes at the end of the fall:
		// the friends' copies would stand and fight for those seconds. Our copies of friends' spawns are left to the death
		// event (their owner's game runs them), as is one our game killed for a friend's report (theirs is the report).
		void ReportRuntimeFalling(const std::vector<RuntimeDying>& a_dying)
		{
			const auto localPlayer = NpcSync::LocalPlayer();
			const auto now = Clock::now();
			for (const auto& [local, byPlayer, killerNamed] : a_dying) {
				const auto friendsBlow = friendsBlows.On(local, now);  // kept for the death event if the fall is not reported now
				const bool friendsNpc = friendsBlows.FelledByTheirNpc(local, now);
				const auto id = localPlayer != 0 ? Spawns::OwnIdOf(local) : 0;
				const auto actor = id != 0 ? LoadedActor(local) : nullptr;
				if (!actor || !actor->IsDead(false) || spawnFalls.Contains(local, now) ||
					!NpcHold::ReportSpawnAtFall(NpcSync::Owner(id) == localPlayer, Spawns::KilledHere(local), killerNamed, friendsBlow != 0 || friendsNpc, GetsUp(actor))) {
					continue;
				}
				const auto& at = actor->data.location;
				const auto  credit = NpcHold::CreditOf(byPlayer, friendsBlow, friendsNpc);
				ReportDead({ .refId = id, .killed = credit.killed, .x = at.x, .y = at.y, .z = at.z, .killerId = credit.killerId });
				ShowFriendsKill(local, id, credit.killerId);
				friendsBlows.Forget(local);
				spawnFalls.Reported(local, now);
			}
		}

		// Deaths of NPCs our game made at runtime: a shared one's (ours, or our copy of a friend's that died here first) is
		// reported under its spawn id. Not our copy that died of its owner's own health report (NpcHold::ReportCopyDeath):
		// its owner's game reports that one, with the kill it saw. Not kept with the session's dead: the id may name
		// another spawn later.
		void ReportRuntimeDeaths(const std::vector<RuntimeDeath>& a_deaths)
		{
			const auto now = Clock::now();
			for (const auto& [local, byUs, killerNamed] : a_deaths) {
				const auto friendsBlow = friendsBlows.On(local, now);
				const bool friendsNpc = friendsBlows.FelledByTheirNpc(local, now);
				friendsBlows.Forget(local);
				const auto word = ownersLastWord.find(local);
				const bool byOwnersWord = word != ownersLastWord.end() && now - word->second <= FRIENDS_BLOW_KEEP;
				if (word != ownersLastWord.end()) {
					ownersLastWord.erase(word);
				}
				const bool copy = Spawns::OwnIdOf(local) == 0;
				// Reported as it began to fall (ReportRuntimeFalling): not again at the end of the fall.
				const bool fallReported = spawnFalls.TakeReported(local, now);
				const auto id = Spawns::OnLocalDeath(local, fallReported);  // first: a kill made here for a friend's report is forgotten
				if (fallReported || id == 0) {
					continue;
				}
				if (copy && !NpcHold::ReportCopyDeath(byOwnersWord, killerNamed)) {
					if (++copyDeathsLeft <= 20) {
						REX::INFO("WorldSync: our copy of spawn {:08X} died of player {}'s report of its health; its death is left to their game to report", id, NpcSync::Owner(id));
					}
					continue;
				}
				const auto corpse = SaveGuard::LookUp<RE::Actor>(local);
				const auto at = corpse && corpse->Get3D() ? corpse->data.location : RE::NiPoint3{};
				const auto credit = NpcHold::CreditOf(byUs, friendsBlow, friendsNpc);
				ReportDead({ .refId = id, .killed = credit.killed, .x = at.x, .y = at.y, .z = at.z, .killerId = credit.killerId });
				ShowFriendsKill(local, id, credit.killerId);
			}
		}

		void WarnIfLootFull()
		{
			if (loot.Stats().pendingFull && !std::exchange(lootFullWarned, true)) {
				REX::WARN("WorldSync: {} container changes wait already; dropping more", LootSync::Loot::MAX_PENDING);
			}
		}

		// Loot waiting for a living NPC waits only so long in the world (LootSync::Loot::NOT_YET_DEAD_LIMIT): its
		// time is counted every sweep interval, not every frame (the wait is minutes long), and not in loading
		// screens. Everything waiting is tried again then too.
		void AgeLoot(Clock::time_point a_now, bool a_inWorld)
		{
			if (!a_inWorld || !loot.WaitsForTheLiving()) {
				lootAgedAt = a_now;
				return;
			}
			if (a_now - lootAgedAt < SWEEP_INTERVAL) {
				return;
			}
			engine.inWorld = true;
			loot.Retry(engine, a_now - lootAgedAt);
			engine.inWorld.reset();
			lootAgedAt = a_now;
		}

		// Pairs world pickups with the reference the player activated, and reports them.
		void MatchPickups(Clock::time_point a_now, std::vector<Activation>& a_activations, const std::vector<std::uint32_t>& a_pickups)
		{
			for (auto& activation : a_activations) {
				activation.time = a_now;
				recentActivations.push_back(activation);
			}
			for (const auto base : a_pickups) {
				unmatchedPickups.push_back({ 0, base, a_now });
			}
			std::erase_if(unmatchedPickups, [&](const Activation& a_pickup) {
				const auto match = std::ranges::find(recentActivations, a_pickup.base, &Activation::base);
				if (match == recentActivations.end()) {
					return false;
				}
				// Per-player loot: the item stays in friends' worlds (the host's bPerPlayerLoot). Drops still hears of it: dropped
				// again, it is a gift like any other (its own claim, not this report).
				if (!lootRule.PerPlayerLoot()) {
					Queue(PickupReport(match->ref, match->place));
				}
				Drops::OnPickedUp(match->ref);  // dropped again, the item comes back into the world as this reference
				recentActivations.erase(match);
				return true;
			});
			const auto expired = [&](const Activation& a_entry) { return a_now - a_entry.time > MATCH_WINDOW; };
			std::erase_if(recentActivations, expired);
			std::erase_if(unmatchedPickups, expired);
		}

		// Calls a_visit with the name of each script bound to the reference (from its base, or of its own). A plain
		// ObjectReference object is only Papyrus holding the reference somewhere, not a script on it.
		template <class F>
		void ForEachScript(RE::TESObjectREFR* a_ref, F&& a_visit)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), a_ref);
			if (handle == handles.EmptyHandle()) {
				return;
			}
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto  type = a_object ? a_object->type.get() : nullptr;
				const char* name = type ? type->GetName() : nullptr;
				if (name && *name && _stricmp(name, "ObjectReference") != 0) {
					a_visit(std::string_view{ name });
				}
				return Papyrus::BOUND_NEXT;  // on to the next script, not only the first
			} };
			vm->ForEachBoundObject(handle, visit);
		}

		// DoorShare::NEVER by the IDs this game has them under, once its data is loaded.
		void ResolveDoorList()
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler || doorListResolved) {
				return;
			}
			for (const auto& ref : DoorShare::NEVER) {
				if (const auto id = handler->LookupFormID(ref.id, ref.file)) {
					doorRefsOut.insert(id);
				}
			}
			doorListResolved = !doorRefsOut.empty();  // else asked again: the game's data may not be loaded yet
		}

		// Whether a loaded reference's open state is a player's to share (DoorShare::SharesOpen), and whether the poll
		// reads it (DoorShare::Polled), worked out once per reference: an elevator's, or a gear door's, is its script's, a
		// load door's its user's going through. What it is is logged when the player used it (a_log), not for every door
		// the poll comes across.
		DoorShares SharesOf(RE::TESObjectREFR* a_ref, bool a_log = true)
		{
			if (const auto it = opensShared.find(a_ref->GetFormID()); it != opensShared.end()) {
				if (!a_log || !opensUnlogged.erase(a_ref->GetFormID())) {
					return it->second;
				}
				opensShared.erase(it);  // worked out by the poll, used now: worked out again, and logged
			}
			const auto       base = a_ref->GetObjectReference();
			const auto       door = base ? base->As<RE::TESObjectDOOR>() : nullptr;
			DoorShare::Facts facts;
			facts.door = door != nullptr;
			facts.doorFlags = door ? static_cast<std::uint8_t>(door->flags) : 0;
			facts.loadDoor = a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kTeleport);
			facts.lock = a_ref->GetLock() != nullptr;
			std::string others;
			bool        saysOpen = false;
			if (door) {
				ResolveDoorList();
				facts.listedOut = doorRefsOut.contains(a_ref->GetFormID());
				ForEachScript(a_ref, [&](std::string_view a_name) {
					++facts.scripts;
					if (DoorShare::IsQuiet(a_name)) {
						++facts.quietScripts;
						saysOpen = saysOpen || DoorShare::SaysOpen(a_name);
					} else {
						others += others.empty() ? "" : ", ";
						others += a_name;
					}
				});
			}
			const DoorShares shares{ .open = DoorShare::SharesOpen(facts), .polled = DoorShare::Polled(facts), .saysOpen = saysOpen && DoorShare::SharesOpen(facts) };
			if (!shares.open && a_log) {
				// Not a door: an activator's script, or a container's lid, a chair, a marker (by the base's type). A door
				// only a quest stage opens is shared by that stage (ScriptDoors), not by its open state. A load door opens
				// for whoever goes through it, in their game only.
				REX::INFO("WorldSync: {:08X} (base {:08X}) is opened by {}; its open state isn't shared", a_ref->GetFormID(), base ? base->GetFormID() : 0,
					!door                              ? std::format("a script or itself (a {}, not a door)", base ? base->GetFormTypeString() : "?") :
					facts.listedOut                    ? std::string("the story (a door listed out)") :
					facts.scripts > facts.quietScripts ? std::format("a script on the door ({})", others) :
					facts.loadDoor                     ? std::string("whoever goes through it (a load door; its lock is shared)") :
														 std::string("itself (an automatic door)"));
			} else if (shares.open && facts.scripts > 0 && a_log) {
				REX::INFO("WorldSync: {:08X} (base {:08X}) has {} quiet script(s); its open state is shared as a plain door's", a_ref->GetFormID(), base ? base->GetFormID() : 0, facts.scripts);
			}
			opensShared.emplace(a_ref->GetFormID(), shares);
			if (!a_log) {
				opensUnlogged.insert(a_ref->GetFormID());
			}
			return shares;
		}

		bool OpensShared(RE::TESObjectREFR* a_ref, bool a_log = true)
		{
			return SharesOf(a_ref, a_log).open;
		}

		// SharedGates::NOT_A_WAY, NEVER and QUEST_OPENED by the IDs this game has them under, once its data is loaded.
		void ResolveGateLists()
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler || !gateBasesOut.empty() || !gateRefsOut.empty()) {
				return;
			}
			for (const auto& base : SharedGates::NOT_A_WAY) {
				if (const auto id = handler->LookupFormID(base.id, base.file)) {
					gateBasesOut.insert(id);
				}
			}
			for (const auto& ref : SharedGates::NEVER) {
				if (const auto id = handler->LookupFormID(ref.id, ref.file)) {
					gateRefsOut.insert(id);
				}
			}
			for (const auto& ref : SharedGates::QUEST_OPENED) {
				if (const auto id = handler->LookupFormID(ref.id, ref.file)) {
					gateRefsPolled.insert(id);
				}
			}
		}

		// Whether a loaded reference is a gate whose open state is shared (SharedGates::Shares): an activator that runs
		// the game's two-state script, or one of the few that extend it, with nothing beside it but the quiet ones.
		// Worked out once per reference, while it is loaded (its scripts are bound to it then); false, and asked again
		// later, while it isn't.
		bool IsSharedGate(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return false;
			}
			if (const auto it = gates.find(a_ref->GetFormID()); it != gates.end()) {
				return it->second;
			}
			const auto base = a_ref->GetObjectReference();
			if (!base || !base->Is(RE::ENUM_FORM_ID::kACTI)) {
				gates.emplace(a_ref->GetFormID(), false);
				return false;
			}
			if (!a_ref->Get3D() || a_ref->IsDeleted()) {
				return false;
			}
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return false;
			}
			SharedGates::Facts facts;
			facts.activator = true;
			facts.listedOut = gateBasesOut.contains(base->GetFormID()) || gateRefsOut.contains(a_ref->GetFormID());
			std::string      names;
			std::string_view running = SharedGates::SCRIPT;
			ForEachScript(a_ref, [&](std::string_view a_name) {
				names += names.empty() ? "" : ", ";
				names += a_name;
				++facts.scripts;
				if (SharedGates::IsGateScript(a_name)) {
					++facts.gateScripts;
				} else if (const auto child = SharedGates::RunningScript(a_name)) {
					++facts.childScripts;
					running = *child;
				} else if (SharedGates::IsSibling(a_name)) {
					++facts.siblings;
				}
			});
			const bool shared = SharedGates::Shares(facts);
			if (shared) {
				REX::INFO("WorldSync: {:08X} (base {:08X}) is a two-state gate ({}{}); its open state is shared", a_ref->GetFormID(), base->GetFormID(), running,
					facts.siblings > 0 ? " and a quiet script beside it" : "");
				gateScripts.emplace(a_ref->GetFormID(), running);
			} else if (facts.gateScripts + facts.childScripts > 0) {
				REX::INFO("WorldSync: {:08X} (base {:08X}) runs the two-state script {}; its open state isn't shared", a_ref->GetFormID(), base->GetFormID(),
					facts.listedOut ? "but is listed out (not a way through, or the story's)" :
									  std::format("with {} other script(s)", facts.scripts - facts.gateScripts - facts.childScripts - facts.siblings));
			} else if (facts.scripts > 0 && facts.siblings > 0) {
				// A gate the survey shares with a script beside it, seen without its two-state script: not bound yet, or not visited.
				REX::INFO("WorldSync: {:08X} (base {:08X}) has a script the two-state gates have beside them but not the two-state script ({}); its open state isn't shared", a_ref->GetFormID(), base->GetFormID(), names);
			}
			gates.emplace(a_ref->GetFormID(), shared);
			return shared;
		}

		// Whether a loaded reference is a gate a quest opens by itself, read by the doors' poll (SharedGates::QUEST_OPENED).
		bool IsPolledGate(RE::TESObjectREFR* a_ref)
		{
			return a_ref && gateRefsPolled.contains(a_ref->GetFormID()) && IsSharedGate(a_ref);
		}

		// The script a shared gate runs by (SharedGates::RunningScript): the two-state script itself, or the one that
		// extends it.
		std::string_view GateScript(std::uint32_t a_ref)
		{
			const auto it = gateScripts.find(a_ref);
			return it != gateScripts.end() ? it->second : SharedGates::SCRIPT;
		}

		// What a shared gate's script says of it, or nullopt if there is no script object to read (yet). A script that
		// extends the two-state one has its isOpen and its states (GetProperty looks in the script it extends too).
		std::optional<SharedGates::ScriptState> ReadGate(RE::TESObjectREFR* a_ref)
		{
			const auto object = Papyrus::BoundObject(a_ref, GateScript(a_ref->GetFormID()), false);
			if (!object) {
				return std::nullopt;
			}
			const auto isOpen = object->GetProperty(RE::BSFixedString{ "isOpen" });
			if (!isOpen || !isOpen->is<bool>()) {
				return std::nullopt;
			}
			SharedGates::ScriptState state;
			state.open = RE::BSScript::get<bool>(*isOpen);
			const auto current = object->currentState.c_str();
			state.busy = current && _stricmp(current, "busy") == 0;
			return state;
		}

		// When the game last loaded this activator, if it was a moment ago (SharedGates::Settled).
		std::optional<Clock::time_point> GateLoadedAt(std::uint32_t a_ref)
		{
			const auto it = gateLoads.find(a_ref);
			return it != gateLoads.end() ? std::optional{ it->second } : std::nullopt;
		}

		// Whether a reference is an invisible wall a plugin placed (a CollisionMarker, BlockerShare): its state is whether it
		// is up, and travels as a door's open state does (open = the wall is down).
		bool IsBlocker(RE::TESObjectREFR* a_ref)
		{
			const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
			return base && BlockerShare::IsBlockerBase(base->GetFormID()) && IsShareableRef(a_ref->GetFormID());
		}

		// What AmbushShare reads of a reference's base, an ambush furniture's keywords.
		AmbushShare::Facts AmbushFactsOf(const RE::TESObjectREFR* a_ref)
		{
			AmbushShare::Facts facts;
			const auto         base = a_ref ? a_ref->GetObjectReference() : nullptr;
			if (!base || !base->Is(RE::ENUM_FORM_ID::kFURN)) {
				return facts;
			}
			facts.furniture = true;
			if (const auto keywords = base->As<RE::BGSKeywordForm>()) {
				facts.sleeps = keywords->HasKeywordID(AmbushShare::IS_SLEEP_FURNITURE);
				facts.detects = keywords->HasKeywordID(AmbushShare::DETECT_WHILE_SLEEPING);
			}
			return facts;
		}

		bool IsAmbush(const RE::TESObjectREFR* a_ref)
		{
			return a_ref && AmbushShare::IsAmbush(AmbushFactsOf(a_ref)) && IsShareableRef(a_ref->GetFormID());
		}

		// Whether a loaded reference has a behavior graph of its own (its model names one, and the game built it).
		bool HasOwnGraph(const RE::TESObjectREFR* a_ref)
		{
			RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
			return a_ref && a_ref->Get3D() && a_ref->GetAnimationGraphManagerImpl(manager) && manager && manager->graph.size() > 0;
		}

		// A friend's state of an ambush furniture, played on its graph (AmbushShare::Decide). False to try again later.
		bool TryApplyAmbush(RE::TESObjectREFR* a_ref, const Protocol::RefState& a_state)
		{
			const auto now = Clock::now();
			const auto loadedAt = ambushLoads.find(a_state.refId);
			const auto apply = AmbushShare::Decide(a_state, a_ref->Get3D() != nullptr && !a_ref->IsDisabled(),
				AmbushShare::Settled(loadedAt != ambushLoads.end() ? std::optional{ loadedAt->second } : std::nullopt, applyingSince, now), HasOwnGraph(a_ref));
			switch (apply) {
			case AmbushShare::Apply::kWait:
				return a_ref->IsDeleted();  // dropped if gone for good
			case AmbushShare::Apply::kDrop:
				return true;
			default:
				break;
			}
			// The furniture's graph takes the event as its user's ambush exit sends it in the game that runs the creature.
			const auto events = AmbushShare::EventsFor(apply);
			auto&      holder = static_cast<RE::IAnimationGraphManagerHolder&>(*a_ref);
			const bool taken = holder.NotifyAnimationGraphImpl(RE::BSFixedString{ events.first }) || holder.NotifyAnimationGraphImpl(RE::BSFixedString{ events.second });
			const auto base = a_ref->GetObjectReference();
			if (!taken) {
				++ambushRefused;
				REX::INFO("WorldSync: ambush furniture {:08X} (base {:08X}) {} in another player's world, but its graph took neither \"{}\" nor \"{}\" and it is left as it is", a_state.refId,
					base ? base->GetFormID() : 0, apply == AmbushShare::Apply::kOpen ? "opened" : "closed again", events.first, events.second);
				return true;
			}
			++(apply == AmbushShare::Apply::kOpen ? ambushOpened : ambushReset);
			++refStatesApplied;
			REX::INFO("WorldSync: ambush furniture {:08X} (base {:08X}) {} (its creature {} in another player's world)", a_state.refId, base ? base->GetFormID() : 0,
				apply == AmbushShare::Apply::kOpen ? "opened" : "reset", apply == AmbushShare::Apply::kOpen ? "came out of it" : "lies in it again");
			return true;
		}

		// LairDoors' forms by the IDs this game has them under, once its data is loaded.
		void ResolveLairDoors()
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return;
			}
			lairControlBase = handler->LookupFormID(LairDoors::CONTROL_BASE, LairDoors::PLUGIN);
			lairQuest = handler->LookupFormID(LairDoors::LAIR_QUEST, LairDoors::PLUGIN);
			lairStoryQuest = handler->LookupFormID(LairDoors::STORY_QUEST, LairDoors::PLUGIN);
		}

		// Whether a reference is a control of the Mechanist's lair doors (LairDoors).
		bool IsLairControl(RE::TESObjectREFR* a_ref)
		{
			const auto base = a_ref && lairControlBase != 0 ? a_ref->GetObjectReference() : nullptr;
			return base && base->GetFormID() == lairControlBase && IsShareableRef(a_ref->GetFormID());
		}

		struct LairControl
		{
			LairDoors::State state = LairDoors::State::kUnread;
			bool             setsStages = true;  // unless its script says it doesn't
		};

		// What a loaded control's script says of it.
		LairControl ReadLairControl(RE::TESObjectREFR* a_ref)
		{
			LairControl read;
			const auto  object = Papyrus::BoundObject(a_ref, LairDoors::SCRIPT, false);
			if (!object) {
				return read;
			}
			// The link to the second control, held by the one that runs the doors while its cell is loaded.
			const auto second = Papyrus::Variable(*object, "mySecondary");
			const bool runsDoors = second && second->is<RE::BSScript::Object>() && static_cast<bool>(RE::BSScript::get<RE::BSScript::Object>(*second));
			const auto current = object->currentState.c_str();
			read.state = LairDoors::StateOf(current ? current : "", runsDoors);
			const auto start = Papyrus::Variable(*object, "myStageToSet_GreenOnStart");
			const auto done = Papyrus::Variable(*object, "myStageToSet_GreenOnDone");
			if (start && done && start->is<std::int32_t>() && done->is<std::int32_t>()) {
				read.setsStages = RE::BSScript::get<std::int32_t>(*start) >= 0 || RE::BSScript::get<std::int32_t>(*done) >= 0;
			}
			return read;
		}

		LairDoors::Quests ReadLairQuests()
		{
			LairDoors::Quests quests;
			if (const auto lair = RE::TESForm::GetFormByID<RE::TESQuest>(lairQuest)) {
				quests.lairRuns = (lair->data.flags & StageLog::QUEST_RUNNING) != 0;
				quests.lairEntered = QuestStageLayout::IsStageDone(lair, LairDoors::LAIR_ENTERED);
				quests.lairSealed = QuestStageLayout::IsStageDone(lair, LairDoors::LAIR_SEALED) || QuestStageLayout::IsStageDone(lair, LairDoors::LAIR_POWER_OUT);
				quests.lairReleased = QuestStageLayout::IsStageDone(lair, LairDoors::LAIR_RELEASED);
			}
			if (const auto story = RE::TESForm::GetFormByID<RE::TESQuest>(lairStoryQuest)) {
				quests.storyStarted = (story->data.flags & StageLog::QUEST_RUNNING) != 0 || !QuestStageLayout::Done(story).empty();
				quests.storyReleased = QuestStageLayout::IsStageDone(story, LairDoors::STORY_RELEASED);
			}
			return quests;
		}

		// A friend's word that a lair control is open, made so by our own control's script (LairDoors::Decide). Kept
		// waiting until ours is green, so a control asked in a fight or sealed by our own boss fight opens later.
		bool TryApplyLairControl(RE::TESObjectREFR* a_ref, const Protocol::RefState& a_state)
		{
			if (a_state.open != Protocol::RefState::kYes || a_ref->IsDeleted()) {
				return true;  // a control is never shut from another game
			}
			if (!a_ref->Get3D() || !a_ref->GetParentCell()) {
				return false;
			}
			const auto now = Clock::now();
			const auto control = ReadLairControl(a_ref);
			const auto ruling = LairDoors::Decide(control.state, SharedGates::Settled(GateLoadedAt(a_state.refId), applyingSince, now), control.setsStages, ReadLairQuests(),
				lairBook.AskedAt(a_state.refId), now);
			if (ruling.step == LairDoors::Step::kDone) {
				if (lairBook.AskedAt(a_state.refId)) {
					++lairOpened;
					++refStatesApplied;
					REX::INFO("WorldSync: lair door control {:08X} is open here too", a_state.refId);
				}
				lairBook.Told(a_state.refId);
				return true;
			}
			if (ruling.step == LairDoors::Step::kWait) {
				const bool sealed = ruling.why == LairDoors::Why::kSealed;
				if ((sealed || ruling.why == LairDoors::Why::kStory) && lairBook.NewWait(a_state.refId, ruling.why)) {
					REX::INFO("WorldSync: lair door control {:08X} is open in another player's world and waits here ({})", a_state.refId,
						sealed ? "our own boss fight has the doors shut" : "our game hasn't begun the quest it would move on");
				}
				return false;
			}
			// The lair holds the overlook's control back with forceBlinking until a scene is over. The way is open already
			// for the friend. A blinking control then opens by its own timer, the next second nobody fights.
			if (!Papyrus::CallMethod(a_ref, LairDoors::SCRIPT, "ForceBlinking", false, false)) {
				return false;
			}
			if (control.state == LairDoors::State::kShut && !Papyrus::CallMethod(a_ref, LairDoors::SCRIPT, "ChangeState", false, RE::BSFixedString{ "GreenOn" }, true, false)) {
				return false;
			}
			lairBook.Asked(a_state.refId, now);
			++lairAsked;
			REX::INFO("WorldSync: lair door control {:08X} asked to open (a robot opened it in another player's world)", a_state.refId);
			return false;
		}

		// The shared open/lock state of a loaded reference (see DoorShare::Shared; either part may be
		// unknown), or nullopt if it isn't loaded. A shared gate's open state is where its script is taking it. a_log: as OpensShared's.
		std::optional<Protocol::RefState> ReadRefState(RE::TESObjectREFR* a_ref, bool a_log = true)
		{
			// A wall that is down has no 3D: its state is read from the reference alone.
			if (a_ref && !a_ref->IsDeleted() && IsBlocker(a_ref)) {
				return BlockerShare::Read(a_ref->GetFormID(), a_ref->IsDisabled());
			}
			if (!a_ref || a_ref->IsDeleted() || !a_ref->Get3D() || a_ref->As<RE::Actor>()) {
				return std::nullopt;  // talking to someone is an activation too, but an actor has no door or lock state
			}
			using Open = RE::BGSOpenCloseForm::OPEN_STATE;
			Protocol::RefState state{ a_ref->GetFormID() };
			if (IsSharedGate(a_ref)) {
				if (const auto gate = ReadGate(a_ref)) {
					state.open = SharedGates::Target(*gate) ? Protocol::RefState::kYes : Protocol::RefState::kNo;
				}
				if (const auto lock = a_ref->GetLock()) {
					state.locked = (lock->flags & std::to_underlying(RE::REFR_LOCK::Flags::kLocked)) ? Protocol::RefState::kYes : Protocol::RefState::kNo;
				}
				return state;
			}
			switch (RE::BGSOpenCloseForm::GetOpenState(a_ref)) {
			case Open::kOpen:
			case Open::kOpening:
				state.open = Protocol::RefState::kYes;
				break;
			case Open::kClosed:
			case Open::kClosing:
				state.open = Protocol::RefState::kNo;
				break;
			default:
				break;
			}
			if (const auto lock = a_ref->GetLock()) {
				state.locked = (lock->flags & std::to_underlying(RE::REFR_LOCK::Flags::kLocked)) ? Protocol::RefState::kYes : Protocol::RefState::kNo;
			}
			if (state.open != Protocol::RefState::kUnknown) {
				state = DoorShare::Shared(state, OpensShared(a_ref, a_log));
			}
			return state;
		}

		// Whether our player carries the key to a lock.
		bool HaveKey(const RE::REFR_LOCK* a_lock)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !a_lock || !a_lock->key) {
				return false;
			}
			std::uint32_t count = 0;
			player->GetItemCount(count, a_lock->key, false);
			return count > 0;
		}

		// Applies another player's door/lock state. Returns false to try again later.
		bool TryApplyRefState(const Protocol::RefState& a_state, bool a_inWorld)
		{
			if (!a_inWorld) {
				return false;
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_state.refId);
			if (ref && ref->As<RE::Actor>()) {
				return true;
			}
			// Ambush furniture, whose graph plays what the creature's exit played in the game that runs it (AmbushShare).
			if (ref && IsAmbush(ref)) {
				return TryApplyAmbush(ref, a_state);
			}
			// A control of the Mechanist's lair doors, asked through its script (LairDoors).
			if (ref && IsLairControl(ref)) {
				return TryApplyLairControl(ref, a_state);
			}
			const auto current = ReadRefState(ref);
			if (!current) {
				return ref && ref->IsDeleted();  // gone for good: drop it
			}
			// A wall a friend's game took down comes down here too; one they put back up is not put up here (BlockerShare).
			if (IsBlocker(ref)) {
				if (BlockerShare::Decide(a_state, ref->IsDisabled()) == BlockerShare::Apply::kOpen) {
					ref->Disable();
					++blockersOpened;
					++refStatesApplied;
					REX::INFO("WorldSync: invisible wall {:08X} taken down (it came down in another player's world)", a_state.refId);
				}
				return true;
			}
			// A shared gate is opened or closed through its script, once it has settled after loading (SharedGates).
			const bool gate = a_state.open != Protocol::RefState::kUnknown && IsSharedGate(ref);
			std::optional<SharedGates::Apply> gateApply;
			if (gate) {
				const auto now = Clock::now();
				const bool open = a_state.open == Protocol::RefState::kYes;
				gateApply = SharedGates::Decide(open, ReadGate(ref), SharedGates::Settled(GateLoadedAt(a_state.refId), applyingSince, now));
				if (*gateApply == SharedGates::Apply::kWait) {
					return false;
				}
			}
			if (!DoorShare::Says(*current)) {
				return true;  // here, and nothing of it is shared (an elevator's open state is its script's)
			}
			// A lock no pick opens is locked here by another player's word only while our player has its key (DoorShare::TakesFriendsLock).
			const auto lock = ref->GetLock();
			const bool lockRefused = a_state.locked == Protocol::RefState::kYes && current->locked == Protocol::RefState::kNo && lock &&
			                         !DoorShare::TakesFriendsLock(lock->baseLevel, HaveKey(lock));
			if (lockRefused) {
				// Ours stays unlocked, and is not said back to the session as a change of ours (which would unlock it for the
				// player whose game locked it): what we last told it is now where ours stands.
				if (const auto said = watched.find(a_state.refId); said != watched.end()) {
					said->second.lastSent.locked = current->locked;
				}
				++friendsLocksRefused;
				if (locksRefusedLogged.size() < 64 && locksRefusedLogged.insert(a_state.refId).second) {
					REX::INFO("WorldSync: {:08X} not locked by another player's word: no pick opens its lock (level {}) and our player lacks its key", a_state.refId, lock->baseLevel);
				}
			}
			if (!lockRefused && a_state.locked != Protocol::RefState::kUnknown && current->locked != Protocol::RefState::kUnknown && a_state.locked != current->locked) {
				ref->GetLock()->SetLocked(a_state.locked == Protocol::RefState::kYes);
				ref->AddLockChange();
				++refStatesApplied;
				// A door whose script flips its lock is applied every few seconds for as long as both players are near it: one line per interval.
				if (refStateLog.Due(Clock::now())) {
					REX::INFO("WorldSync: {:08X} {} (changed in another player's world) ({} such since the last line)", a_state.refId, a_state.locked == Protocol::RefState::kYes ? "locked" : "unlocked", refStateLog.Since());
				}
			}
			if (gate) {
				if (*gateApply == SharedGates::Apply::kSet) {
					const bool open = a_state.open == Protocol::RefState::kYes;
					// As a terminal does: the script plays the animation and turns the gate's collision off or on.
					if (!Papyrus::CallMethod(ref, GateScript(a_state.refId), "SetOpenNoWait", false, open)) {
						return false;
					}
					gatesApplied.Set(a_state.refId, open, Clock::now());
					++gatesSet;
					++refStatesApplied;
					REX::INFO("WorldSync: {} gate {:08X} (changed in another player's world)", open ? "opening" : "closing", a_state.refId);
				}
				return true;
			}
			if (a_state.open != Protocol::RefState::kUnknown && current->open != Protocol::RefState::kUnknown && a_state.open != current->open) {
				RE::BGSOpenCloseForm::SetOpenState(ref, a_state.open == Protocol::RefState::kYes, false);
				++refStatesApplied;
			}
			return true;
		}

		// The references a reference links to (any keyword), as far as they can be had (LinkedTargets::Target: by the
		// form ID the engine may hold in the entry, or by a pointer that names itself).
		template <class F>
		void ForEachLinked(RE::TESObjectREFR* a_ref, F&& a_visit)
		{
			const auto links = a_ref && a_ref->extraList ? a_ref->extraList->GetByType<RE::ExtraLinkedRef>() : nullptr;
			if (!links) {
				return;
			}
			for (const auto& link : links->linkedRefs) {
				if (const auto target = LinkedTargets::Target(link)) {
					a_visit(target);
				}
			}
		}

		// Puts on watch the doors NPCs our game runs opened near our player (DoorShare::WatchesNpcOpen): their state is
		// reported as a door our player opened is, so a friend's door opens and closes as their copy of the NPC walks
		// through it.
		void WatchNpcDoors(Clock::time_point a_now, const std::vector<Activation>& a_opens)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (a_opens.empty() || !player) {
				return;
			}
			for (const auto& open : a_opens) {
				const auto door = SaveGuard::LookUp<RE::TESObjectREFR>(open.ref);
				const auto npc = SaveGuard::LookUp<RE::Actor>(open.base);
				if (!door || !npc || npc->IsPlayerRef() || door->IsDeleted() || !door->Get3D() || !door->GetParentCell()) {
					continue;
				}
				DoorShare::NpcOpen facts;
				const auto session = RemotePlayers::PlayerIdFor(npc->GetFormID()) == 0 && !Puppets::IsPuppet(npc) ? NpcSync::SessionId(npc->GetFormID()) : 0;
				facts.runsHere = session != 0 && NpcSync::RunsLocally(session);
				facts.sharesOpen = OpensShared(door);
				facts.loadDoor = door->extraList && door->extraList->HasType(RE::EXTRA_DATA_TYPE::kTeleport);
				facts.playerDistance = player->GetParentCell() ? player->data.location.GetDistance(door->data.location) : DoorShare::NPC_REACH * 2;
				if (!DoorShare::WatchesNpcOpen(facts)) {
					continue;
				}
				auto& entry = watched[open.ref];
				entry.until = std::max(entry.until, a_now + DoorShare::NPC_WATCH);
				++npcDoorsWatched;
			}
		}

		// The STORY_LOCKS row of a door here, if it is one.
		std::optional<std::size_t> StoryLockOf(std::uint32_t a_id)
		{
			for (std::size_t i = 0; i < storyLockRefs.size(); ++i) {
				if (storyLockRefs[i] != 0 && storyLockRefs[i] == a_id) {
					return i;
				}
			}
			return std::nullopt;
		}

		// Whether a door's state found here may be said now, and so noted as said (TellGate).
		bool MaySay(Clock::time_point a_now)
		{
			return tellGate.MaySay(a_now);
		}

		bool SessionHasUnlocked(std::uint32_t a_id)
		{
			const auto known = refBook.Known(a_id);
			return known && known->locked == Protocol::RefState::kNo;
		}

		// One look at a watched reference (DoorShare::OnLook): a change is reported, or held, or a polled door's first
		// read taken as where it stands. False when it isn't to be watched any more (gone, or nothing of it is shared).
		bool LookAt(std::uint32_t a_id, Watched& a_entry, Clock::time_point a_now, RE::PlayerCharacter* a_player)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			const auto state = ReadRefState(ref, !a_entry.quiet);
			if (!state || !DoorShare::Says(*state)) {
				return false;
			}
			// A door our own quest locks for the story: its lock is nobody's news, a press on it neither (LookAtStoryLocks).
			if (StoryLockOf(a_id) && !ScriptDoors::StoryDoor::Shares(state->locked == Protocol::RefState::kYes, SessionHasUnlocked(a_id))) {
				a_entry.used = false;
				a_entry.held = false;
				return true;
			}
			const bool blocker = IsBlocker(ref);
			// A wall put back up is nothing to say: only its coming down is (BlockerShare::Opened).
			if (blocker && state->open != Protocol::RefState::kYes && a_entry.lastSent.refId != 0) {
				a_entry.lastSent = *state;
				a_entry.held = false;
				return true;
			}
			// A gate we set from a friend's state reads as it was until its script gets round to it: not sent back.
			if (state->open != Protocol::RefState::kUnknown && gatesApplied.Holds(a_id, state->open == Protocol::RefState::kYes, a_now)) {
				if (!state->SameState(a_entry.lastSent)) {
					++gateReportsHeld;
				}
				return true;
			}
			// A gate the poll reads: only its opening is news (SharedGates::KeptUnsaid).
			const bool polledGate = a_entry.quiet && IsPolledGate(ref);
			if (polledGate && SharedGates::KeptUnsaid(a_entry.quiet, state->open == Protocol::RefState::kYes, a_entry.held, pendingRefStates.contains(a_id))) {
				a_entry.lastSent = *state;
				return true;
			}
			// The same state is no news whoever said it: one we took from a friend names them, ours doesn't. A change
			// is reported from near enough for a friend to take it (they refuse a report from a player far from the
			// thing), else kept for when we are; and no more often than DoorShare::Pace lets it.
			DoorShare::Watch look;
			look.quiet = a_entry.quiet;
			look.seen = a_entry.lastSent.refId != 0;
			look.changed = blocker ? BlockerShare::Opened(*state, a_entry.lastSent) : !state->SameState(a_entry.lastSent);
			look.used = a_entry.used && !blocker;
			look.locked = state->locked == Protocol::RefState::kYes;
			look.near = a_player && a_player->GetParentCell() &&
			            a_player->data.location.GetDistance(ref->data.location) <= (IsSharedGate(ref) ? SharedGates::REPORT_REACH : DoorShare::REPORT_REACH);
			look.pending = pendingRefStates.contains(a_id);
			// Found open as we first read it, and the session hasn't it so: said all the same, for the friend it is shut
			// for (DoorShare::QuietScript::saysOpen).
			if (!look.seen && !blocker && state->open == Protocol::RefState::kYes && SharesOf(ref, false).saysOpen) {
				const auto known = refBook.Known(a_id);
				look.seen = look.changed = !known || known->open != Protocol::RefState::kYes;
			}
			look.paced = !a_entry.pace.May(a_now);
			look = TellGate::Held(look, MaySay(a_now));
			const auto said = DoorShare::OnLook(look);
			if (DoorShare::OursSupersedes(said)) {
				refusedStates.Settled(a_id);  // a friend's older report refused before isn't offered over ours
			}
			switch (said) {
			case DoorShare::Look::kBaseline:
				a_entry.lastSent = *state;  // where it stands: a save's door, or the session's
				if (look.locked) {
					a_entry.held = false;
					if (std::exchange(a_entry.used, false)) {
						++pressesUnsaid;
						if (pressesUnsaidLogged.size() < 64 && pressesUnsaidLogged.insert(a_id).second) {
							REX::INFO("WorldSync: {:08X} stays locked after our player tried it: not said to the others", a_id);
						}
					}
				}
				break;
			case DoorShare::Look::kHold:
				if (!std::exchange(a_entry.held, true)) {
					++(look.near ? reportsPaced : reportsHeld);
				}
				break;
			case DoorShare::Look::kSend: {
				Protocol::RefState report = *state;
				report.mark = DoorShare::MarkOf(a_entry.lastSent, *state);
				wentBackLocks.Drop(a_id);
				a_entry.lastSent = *state;
				a_entry.held = false;
				a_entry.used = false;
				a_entry.pace.Spend(a_now);
				refBook.Sent(*state);
				Queue(Protocol::Encode(report, Protocol::MessageType::kReportRefState));
				if (blocker) {
					++blockersReported;
					REX::INFO("WorldSync: invisible wall {:08X} is down here; said to the others", a_id);
				} else if (polledGate) {
					REX::INFO("WorldSync: gate {:08X} is open here, by this game's quest; said to the others", a_id);
				}
				break;
			}
			case DoorShare::Look::kNothing:
				if (!look.changed) {
					a_entry.held = false;  // what was held went back: nothing to say
				}
				break;
			}
			return true;
		}

		// Reads the loaded lair controls twice a second. One that is open here and not said yet goes to the others.
		void LookAtLairControls(Clock::time_point a_now)
		{
			if (lairControls.empty() || a_now < nextLairLook || !CanApply()) {
				return;
			}
			nextLairLook = a_now + DoorShare::POLL_INTERVAL;
			const auto player = RE::PlayerCharacter::GetSingleton();
			const bool ended = LairDoors::EndedElsewhere(ReadLairQuests());
			for (auto it = lairControls.begin(); it != lairControls.end();) {
				const auto id = *it;
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(id);
				if (!ref || ref->IsDeleted() || !ref->Get3D() || !ref->GetParentCell()) {
					it = lairControls.erase(it);  // found again as it loads
					continue;
				}
				++it;
				if (!SharedGates::Settled(GateLoadedAt(id), applyingSince, a_now)) {
					continue;
				}
				const auto control = ReadLairControl(ref).state;
				if (ended && control == LairDoors::State::kShut && !pendingRefStates.contains(id)) {
					pendingRefStates[id] = Protocol::RefState{ id, Protocol::RefState::kYes };  // tried within SWEEP_INTERVAL
				}
				if (!lairBook.News(id, control, pendingRefStates.contains(id))) {
					continue;
				}
				if (!player || player->GetParentCell() != ref->GetParentCell() || player->data.location.GetDistance(ref->data.location) > LairDoors::REPORT_REACH) {
					continue;  // too far for a friend to take our word, so said when we are near
				}
				Protocol::RefState state{ id };
				state.open = Protocol::RefState::kYes;
				refBook.Sent(state);
				refusedStates.Settled(id);
				Queue(Protocol::Encode(state, Protocol::MessageType::kReportRefState));
				lairBook.Told(id);
				++lairSaid;
				REX::INFO("WorldSync: lair door control {:08X} is open here; said to the others", id);
			}
		}

		// One loaded door in the poll's sweep: a plain one is put on watch quietly (its first read is where it stands)
		// and looked at (a plain load door for its lock only: DoorShare::Polled). A door gone from the world, one that
		// isn't plain (an automatic door, a scripted one, the story's), a load door with no lock, or one with nothing to
		// share is forgotten until it loads again; a scripted door's lock is still shared when the player uses it.
		void PollDoor(std::uint32_t a_id, Clock::time_point a_now, RE::PlayerCharacter* a_player)
		{
			const auto loaded = loadedDoors.find(a_id);
			if (loaded == loadedDoors.end() || !DoorShare::Settled(loaded->second, applyingSince, a_now)) {
				return;  // dropped since the sweep began, or only just loaded, or our player only just out of the loading screen
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			const auto forget = [&] {
				loadedDoors.erase(a_id);
				if (const auto it = watched.find(a_id); it != watched.end() && it->second.quiet && !DoorShare::KeptWhenGone(it->second.held)) {
					watched.erase(it);
				}
			};
			if (ref && IsBlocker(ref)) {
				// A wall: read while it stands loaded, and once more when it is down (no 3D then) until that is said.
				const auto said = watched.find(a_id);
				if (!ref->GetParentCell() || !BlockerShare::WorthReading(ref->IsDisabled(), ref->Get3D() != nullptr, ref->IsDeleted(),
						said != watched.end() && said->second.lastSent.open == Protocol::RefState::kYes && !said->second.held)) {
					forget();
					return;
				}
			} else if (!ref || ref->IsDeleted() || !ref->Get3D() || !ref->GetParentCell() || !(SharesOf(ref, false).polled || IsPolledGate(ref))) {
				forget();
				return;
			}
			auto [it, added] = watched.try_emplace(a_id);
			auto& entry = it->second;
			if (added) {
				entry.quiet = true;
				++doorsPolled;
			}
			if (!entry.quiet) {
				return;  // the player used it lately: read every frame (WatchRefStates)
			}
			entry.until = a_now + WATCH_TIME;
			if (!LookAt(a_id, entry, a_now, a_player)) {
				forget();
			}
		}

		// The loaded doors the load event didn't name (DoorShare::FIND_PER_FRAME): a walk of the loaded cells'
		// references, a few a frame, puts every door with its 3D up on the poll's list from when it is found, as the
		// event does from when it loads (a door on the list already keeps its time). The cells: the interior we are in,
		// or the attached cells of the grid and the worldspace's persistent cell (a load door, and most doors a quest
		// holds, is a persistent reference, in no grid cell's list; most of the persistent cell's references have no
		// 3D up, and are passed over). The cells are the pass's as it began; one detached since is passed over. A door
		// the poll found not to be shared (an elevator's, a scripted one: opensShared) isn't put back each pass. Up to
		// a_cap references this frame (what the frame's DoorShare::Budget leaves); none: the walk waits a frame.
		void FindDoors(Clock::time_point a_now, std::size_t a_cap)
		{
			const auto tes = RE::TES::GetSingleton();
			if (!tes || a_cap == 0) {
				return;
			}
			const auto world = tes->interiorCell ? nullptr : tes->worldSpace;
			const auto persistent = world ? world->persistentCell : nullptr;
			if (doorWalk.Due(a_now)) {
				std::vector<std::uint32_t> cells;
				if (const auto interior = tes->interiorCell) {
					cells.push_back(interior->GetFormID());
				} else if (const auto grid = tes->gridCells) {
					for (std::uint32_t x = 0; x < grid->dimension; ++x) {
						for (std::uint32_t y = 0; y < grid->dimension; ++y) {
							const auto gridCell = grid->Get(x, y);
							const auto cell = gridCell ? gridCell->cell : nullptr;
							if (cell && cell->IsAttached()) {
								cells.push_back(cell->GetFormID());
							}
						}
					}
					if (persistent) {
						cells.push_back(persistent->GetFormID());
					}
				}
				doorWalk.Begin(std::move(cells), a_now);
			}
			const auto cellId = doorWalk.Cell();
			if (cellId == 0) {
				return;
			}
			RE::TESObjectCELL* cell = nullptr;
			if (tes->interiorCell && tes->interiorCell->GetFormID() == cellId) {
				cell = tes->interiorCell;
			} else if (persistent && persistent->GetFormID() == cellId) {
				cell = persistent;
			} else if (const auto found = RE::TESForm::GetFormByID<RE::TESObjectCELL>(cellId); found && found->IsAttached()) {
				cell = found;
			}
			if (!cell) {
				doorWalk.Skip(a_now);
				return;
			}
			std::vector<std::uint32_t> doors, controls;
			std::size_t                total = 0, read = 0;
			{
				RE::BSAutoLock l{ cell->spinLock };
				total = cell->references.size();
				read = doorWalk.Chunk(total, a_cap);
				for (std::size_t i = doorWalk.From(), end = i + read; i < end; ++i) {
					const auto ref = cell->references[static_cast<std::uint32_t>(i)].get();  // the array's index type (i < its size)
					const auto base = ref ? ref->GetObjectReference() : nullptr;
					if (base && base->Is(RE::ENUM_FORM_ID::kDOOR) && !ref->IsDeleted() && ref->Get3D() && IsShareableRef(ref->GetFormID())) {
						doors.push_back(ref->GetFormID());
					} else if (base && BlockerShare::Polled(BlockerShare::IsBlockerBase(base->GetFormID()), IsShareableRef(ref->GetFormID()), ref->IsDisabled(), ref->Get3D() != nullptr, ref->IsDeleted())) {
						doors.push_back(ref->GetFormID());  // an invisible wall that stands (BlockerShare)
					} else if (base && gateRefsPolled.contains(ref->GetFormID()) && !ref->IsDeleted() && ref->Get3D()) {
						doors.push_back(ref->GetFormID());  // a gate a quest opens by itself (SharedGates::QUEST_OPENED)
					} else if (base && IsLairControl(ref) && !ref->IsDeleted() && ref->Get3D()) {
						controls.push_back(ref->GetFormID());  // read by LookAtLairControls
					}
				}
			}
			doorWalk.Read(read, total, a_now);
			lairControls.insert(controls.begin(), controls.end());
			for (const auto id : doors) {
				if (const auto it = opensShared.find(id); it != opensShared.end() && !it->second.polled) {
					continue;
				}
				if (loadedDoors.try_emplace(id, a_now).second) {
					++doorsFound;
				}
			}
		}

		// Starts watching references the player activated, and reports changes to watched ones.
		void WatchRefStates(Clock::time_point a_now, const std::vector<Activation>& a_activations)
		{
			for (const auto& activation : a_activations) {
				auto& entry = watched[activation.ref];
				entry.until = a_now + WATCH_TIME;
				entry.quiet = false;  // used: read every frame again, as a door the poll found is only on its ticks
				entry.used = true;    // and its state goes once all the same: a load door's use changes nothing readable, and the poll's baseline filled lastSent
				// What the thing is linked to is watched as well: a terminal's door opens without anyone
				// activating the door, and the friend would otherwise stay locked out. A terminal opens a chain of
				// gates, each linking the next: the gates linked from a gate are followed too (SharedGates::CHAIN_DEPTH).
				std::vector<RE::TESObjectREFR*> chain;
				ForEachLinked(SaveGuard::LookUp<RE::TESObjectREFR>(activation.ref), [&](RE::TESObjectREFR* a_target) {
					if (Protocol::IsShareableRef(a_target->GetFormID())) {
						auto& linked = watched[a_target->GetFormID()];
						linked.until = a_now + WATCH_TIME;
						linked.quiet = false;
						linked.used = true;
						++linkedWatched;
						if (IsSharedGate(a_target)) {
							chain.push_back(a_target);
						}
					}
				});
				std::unordered_set<std::uint32_t> seen{ activation.ref };
				for (std::size_t depth = 0; depth < SharedGates::CHAIN_DEPTH && !chain.empty(); ++depth) {
					std::vector<RE::TESObjectREFR*> next;
					for (const auto gate : chain) {
						seen.insert(gate->GetFormID());
						ForEachLinked(gate, [&](RE::TESObjectREFR* a_target) {
							const auto id = a_target->GetFormID();
							if (Protocol::IsShareableRef(id) && !seen.contains(id) && IsSharedGate(a_target)) {
								seen.insert(id);
								watched[id].until = a_now + WATCH_TIME;
								++linkedWatched;
								next.push_back(a_target);
							}
						});
					}
					chain = std::move(next);
				}
			}
			// What the player used (and what it links to, a door an NPC opened) is read every frame. Once that watch is
			// over, a plain door still loaded goes back to the poll's sweep.
			const auto player = RE::PlayerCharacter::GetSingleton();
			for (auto it = watched.begin(); it != watched.end();) {
				auto& entry = it->second;
				if (entry.quiet) {
					++it;  // the sweep's (below)
					continue;
				}
				if (a_now > entry.until) {
					if (loadedDoors.contains(it->first)) {
						entry.quiet = true;
						++it;
					} else {
						it = watched.erase(it);
					}
					continue;
				}
				if (!LookAt(it->first, entry, a_now, player)) {
					if (DoorShare::KeptWhenGone(entry.held)) {
						entry.quiet = true;  // a change not sent yet outlives the door's 3D: the poll settles it when the door is back
						++it;
					} else {
						it = watched.erase(it);
					}
					continue;
				}
				++it;
			}
			// Every loaded plain door is on watch too (DoorShare's poll): a sweep of them every POLL_INTERVAL, a few
			// a frame (DoorShare::POLL_PER_FRAME), so a cell full of doors costs no frame more than a few of them. The
			// loaded doors are the load event's and the walk's (FindDoors); doorPollUs is the two together, per frame,
			// and both stop for the frame once they spent DoorShare::POLL_BUDGET (DoorShare::Budget; doorBudgetHits).
			const auto              started = Clock::now();
			const DoorShare::Budget budget{ started };
			if (doorSweepAt >= doorSweep.size() && a_now >= nextDoorPoll) {
				nextDoorPoll = a_now + DoorShare::POLL_INTERVAL;
				doorSweep.clear();
				for (const auto& door : loadedDoors) {
					doorSweep.push_back(door.first);
				}
				doorSweepAt = 0;
			}
			budget.Poll(doorSweep.size() - doorSweepAt, [] { return Clock::now(); }, [&] { PollDoor(doorSweep[doorSweepAt++], a_now, player); });  // the rest of the sweep next frame
			const auto walkAt = Clock::now();
			if (budget.Spent(walkAt)) {
				++doorBudgetHits;
			}
			FindDoors(a_now, doorWalk.Allowed(budget, walkAt));
			doorPollUs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count();
			doorPollUsMax = (std::max)(doorPollUsMax, doorPollUs);
		}

		// Removes an item another player picked up. Returns false to try again later.
		bool TryApplyPickup(std::uint32_t a_refId, bool a_inWorld)
		{
			MainThread::Assert("WorldSync::TryApplyPickup");
			if (!a_inWorld) {
				return false;
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_refId);
			if (!ref) {
				return false;
			}
			// Only loose items. Quest and personal items (bobbleheads, magazines, keys, holotapes, paper
			// notes) stay so every player can still pick up their own copy.
			if (ref->As<RE::Actor>()) {
				return true;
			}
			// Per-player loot: a friend's pickup (an item or a picked plant) leaves ours where it is, the session's
			// record of pickups at a join included. Done, not held: a later session without the host's rule doesn't take back
			// what was left meanwhile.
			if (lootRule.PerPlayerLoot()) {
				++personalSkipped;
				return true;
			}
			// A plant a friend picked is picked here too: marked harvested, nothing given (FloraShare).
			const auto base = ref->GetObjectReference();
			switch (FloraShare::OnPickup(base && base->Is(RE::ENUM_FORM_ID::kFLOR), FloraShare::Harvested(ref->formFlags))) {
			case FloraShare::Pickup::kHarvest:
				ConsoleQueue::Run(std::format("{:08X}.setharvested 1", a_refId));
				++harvestsApplied;
				return true;
			case FloraShare::Pickup::kHarvested:
				return true;
			case FloraShare::Pickup::kItem:
				break;
			}
			auto facts = ReadItemFacts(base);
			facts.questAlias = InQuestAlias(ref);
			switch (LootScope::OfPickup(facts)) {
			case LootScope::Scope::kShared:
				// A catch-up names pickups from anywhere: a weapon or armor goes only with a live report (LootScope::CatchUpTakes).
				if (catchUpPickups.contains(a_refId) && !LootScope::CatchUpTakes(facts.kind)) {
					++catchUpGearKept;
					return true;
				}
				break;
			case LootScope::Scope::kPersonal:
				++personalSkipped;
				return true;
			default:
				return true;
			}
			// Taken out of this world, never out of an inventory: a persistent item's reference stays itself in the
			// inventory that took it, ours too (OwnGear). One in no cell and no inventory the engine names may be
			// between cells for a moment: it waits and is tried again, for OwnGear::PICKUP_WAIT.
			const auto verdict = Equipment::Judge(ref, OwnGear::Change::kTakeLoose);
			if (verdict == OwnGear::Verdict::kNotPlaced) {
				const auto now = Clock::now();
				if (OwnGear::TryAgain(verdict, now - pickupUnplacedSince.try_emplace(a_refId, now).first->second)) {
					return false;
				}
			}
			pickupUnplacedSince.erase(a_refId);
			if (!Equipment::Count(ref, OwnGear::Change::kTakeLoose, verdict)) {
				return true;
			}
			if (!ref->IsDisabled() && !ref->IsDeleted()) {
				ref->Disable();
			}
			return true;
		}

		// Whether remote changes can be applied now: in the world, and out of the opening (once they're out).
		bool CanApply()
		{
			return InWorld() && !Story::InOpening();
		}

		// A health report that goes nowhere because the session has the NPC dead (a_what: whose): counted, and logged
		// now and then. With the ledger put right whenever a game runs the NPC (OnActorOwners), these are reports for an
		// NPC alive in one game only, which the session would drop too (Server.cpp, handleHealth).
		void DropHealth(std::uint32_t a_refId, const char* a_what, std::optional<float> a_fraction = std::nullopt)
		{
			++healthDropped;
			if (droppedHealthLog.Due(Clock::now())) {
				REX::INFO("WorldSync: {} dropped: the session has {:08X} dead{} ({} such since the last line)", a_what, a_refId,
					a_fraction ? std::format(" (said {:.0f}% of its health)", *a_fraction * 100.0f) : std::string{}, droppedHealthLog.Since());
			}
		}

		// The answer to a friend's numbered damage on an NPC (Protocol::DamageAnswer: a_seq their number for it, a_from whose
		// it is), to the server for them: taken off here, or why not. Their copy keeps the drop until it comes, and gives it
		// back on a refusal (CopyHealth). An unnumbered one (an older sim, the bot) is answered to nobody.
		void AnswerDamage(std::uint32_t a_refId, std::uint32_t a_seq, std::uint32_t a_from, Protocol::DamageAnswer::Why a_why, float a_damage)
		{
			if (a_seq == 0 || a_from == 0) {
				return;
			}
			Queue(Protocol::Encode(Protocol::DamageAnswer{ a_refId, a_seq, a_from, a_why, std::clamp(a_damage, 0.0f, 1.0f) }, Protocol::MessageType::kReportDamageAnswer));
			++(a_why == Protocol::DamageAnswer::Why::kApplied ? damageAnswered : damageRefusedHere);
			if (a_why == Protocol::DamageAnswer::Why::kApplied && OpenMenus::Open(OpenMenus::Menu::kPause)) {
				++damageAnsweredInPause;
			}
		}

		// Takes a friend's damage (a fraction of the NPC's maximum) off the NPC we run, if it can be now (DamageHold::Decide):
		// what can't be yet is held (a_retry: it is held already, so it stays), what can never be is refused. Either way the
		// friend is answered (AnswerDamage), at once or at the end of the hold.
		// What our game finds of the NPC a friend's damage names (DamageHold::Facts), and the actor and health value to take
		// it off: read once per NPC, for every hit on it this frame (RetryHeldDamage).
		struct DamageFacts
		{
			DamageHold::Facts         facts;
			std::uint32_t             local = 0;
			RE::Actor*                actor = nullptr;
			const RE::ActorValueInfo* info = nullptr;
		};

		DamageFacts FactsOf(std::uint32_t a_refId)
		{
			DamageFacts out;
			// A spawn's: our own NPC (a copy of a friend's is not ours to hurt). A plugin's reference is the same everywhere.
			out.local = Protocol::IsSpawnRef(a_refId) ? Spawns::LocalOf(a_refId) : IsShareableRef(a_refId) ? a_refId : 0;
			auto& facts = out.facts;
			facts.known = out.local != 0;
			facts.inWorld = CanApply();
			facts.local = NpcSync::LocalPlayer();
			facts.owner = NpcSync::Owner(a_refId);
			facts.letGo = facts.owner == 0 && NpcSync::LetGoLately(a_refId);
			out.info = HealthInfo();
			if (facts.known && facts.inWorld) {
				facts.ledgerDead = dead.Contains(out.local);
				out.actor = LoadedActor(out.local);
				facts.loaded = out.actor != nullptr;
				facts.deadHere = out.actor && out.actor->IsDead(false);
				// A finite maximum above 0: one set to no end (an NPC made immortal by an infinite health) would take a friend's
				// share of it as an infinite blow and fall to any hit, where in its own game nothing fells it.
				facts.hasHealth = out.actor && out.info && Protocol::SharableMaximum(static_cast<RE::ActorValueOwner&>(*out.actor).GetPermanentActorValue(*out.info));
			}
			return out;
		}

		// Whether the game's kill takes it as protected now. The kill works the actor's flags out again before it asks who
		// may kill it (Actor::CalculateEssentialProtected, 1.11.240 +C5B2B0: the reference's override, else its base's flag,
		// else its aliases'; KillNamingNoKiller), so Actor::boolFlags alone may be stale: one protected by an alias alone
		// (RRR07's courser) has it there only once a kill was tried. Worked out here the same way.
		bool ProtectedForKill(RE::Actor* a_actor)
		{
			static REL::Relocation<void (*)(RE::Actor*)> calculate{ REL::ID(2229621) };  // Actor::CalculateEssentialProtected +C5B2B0
			calculate(a_actor);
			return a_actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kProtected);
		}

		std::uint32_t friendsNpcKills = 0;  // NPCs we run whose last health a friend's NPC's blow took here (KillForFriendsNpc)

		// A friend's NPC's blow (a_by: its session id, 0 none named) took the last of a_actor's health here: the engine's kill
		// is run now, naming our copy of that NPC its killer, as a blow of it here would (Actor::KillImpl; a protected or
		// essential NPC is only knocked down, CanKillMe). With no copy of it loaded here (none named, a plugin we lack, one far
		// off), the kill names nobody: never our player, whom the engine names when they hit the NPC before.
		void KillForFriendsNpc(RE::Actor* a_actor, std::uint32_t a_refId, std::uint32_t a_from, Protocol::BlowBy a_byKind, std::uint32_t a_by, float a_damage)
		{
			if (!a_actor || a_actor->IsDead(false)) {
				return;
			}
			const auto local = Protocol::IsSpawnRef(a_by) ? Spawns::LocalOf(a_by) : IsShareableRef(a_by) ? a_by : 0;
			auto       killer = local != 0 ? LoadedActor(local) : nullptr;
			if (killer && (killer == a_actor || killer->IsDead(false) || killer->IsDeleted())) {
				killer = nullptr;
			}
			a_actor->KillImpl(killer, (std::max)(a_damage, 0.0f), true, false);
			if (++friendsNpcKills <= 20) {
				REX::INFO("WorldSync: player {}'s {} {:08X} took the last of {:08X}'s health here: killed naming {} (life state {} now)", a_from, Protocol::Name(a_byKind), a_by,
					a_refId, killer ? std::format("our copy {:08X}", killer->GetFormID()) : std::string{ "nobody (no copy of it here)" },
					static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState));
			}
		}

		// What our game has of whoever struck a friend's blow (Protocol::ActorHealth::byKind, by): their stand-in for their
		// player's own blow, our copy of their NPC for an NPC's. Null when there is none here (a stand-in not placed, an NPC
		// of a plugin we lack, one far off).
		RE::Actor* AttackerHere(std::uint32_t a_from, Protocol::BlowBy a_byKind, std::uint32_t a_by)
		{
			if (a_byKind == Protocol::BlowBy::kPlayer) {
				const auto standIn = RemotePlayers::ActorIdOf(a_from);
				return standIn != 0 ? SaveGuard::LookUp<RE::Actor>(standIn) : nullptr;
			}
			const auto local = Protocol::IsSpawnRef(a_by) ? Spawns::LocalOf(a_by) : IsShareableRef(a_by) ? a_by : 0;
			return local != 0 ? LoadedActor(local) : nullptr;
		}

		DamageHold::Decision TakeDamage(std::uint32_t a_refId, float a_damage, Clock::time_point a_now, bool a_retry, std::uint32_t a_seq, std::uint32_t a_from, const DamageFacts& a_of,
			Protocol::BlowBy a_byKind = Protocol::BlowBy::kPlayer, std::uint32_t a_by = 0)
		{
			const auto& [facts, local, actor, info] = a_of;
			const auto  decision = DamageHold::Decide(facts);
			switch (decision.verdict) {
			case DamageHold::Verdict::kHold:
				if (a_retry) {
					break;  // held already, and stays
				}
				if (heldDamage.Hold({ a_refId, a_damage, decision.why, a_now, a_seq, a_from, a_byKind, a_by })) {
					if (heldDamageLog.Due(a_now)) {
						REX::INFO("WorldSync: player {}'s damage on {:08X} ({:.0f}% of its health) held: {} ({} held since the last line, {} waiting)", a_from, a_refId,
							a_damage * 100.0f, DamageHold::Name(decision.why), heldDamageLog.Since(), heldDamage.Size());
					}
				} else {
					++damageDropped;
					if (droppedDamageLog.Due(a_now)) {
						REX::WARN("WorldSync: player {}'s damage on {:08X} ({:.0f}% of its health) refused: {} hits held already ({} refused since the last line)", a_from, a_refId,
							a_damage * 100.0f, DamageHold::MAX_HELD, droppedDamageLog.Since());
					}
					AnswerDamage(a_refId, a_seq, a_from, Protocol::DamageAnswer::Why::kHoldFull, a_damage);
				}
				break;
			case DamageHold::Verdict::kDrop:
				// Refused, and the friend told why: their copy gives the health back at once. Up to 0.10.0 this was a log line
				// here and a heal there. One for an NPC another game runs: the server sends damage to the runner it has on
				// record, and its grant to us comes ahead of any damage addressed to us on the same ordered connection, so
				// our table naming another game means we let the NPC go since (a release or a hand-off on its way to the
				// server): the server sends the hit on to whoever runs it now, and answers the friend itself.
				++(decision.why == DamageHold::Why::kNotOurs ? damageIgnored : damageDropped);
				if (droppedDamageLog.Due(a_now)) {
					REX::INFO("WorldSync: player {}'s damage on {:08X} ({:.0f}% of its health) refused: {} ({} refused since the last line)", a_from, a_refId, a_damage * 100.0f,
						DamageHold::Name(decision.why), droppedDamageLog.Since());
				}
				AnswerDamage(a_refId, a_seq, a_from, DamageHold::Answer(decision.why), a_damage);
				break;
			case DamageHold::Verdict::kApply: {
				auto&       values = static_cast<RE::ActorValueOwner&>(*actor);
				const float maximum = values.GetPermanentActorValue(*info);
				const float before = values.GetActorValue(*info);  // the health this blow finds: whether it is the one that fells it
				values.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *info, -a_damage * maximum);
				++damageApplied;
				if (a_retry) {
					++damageLate;
				}
				// Before the health report that has it (ShareHealth, later this frame): the friend's copy learns the hit
				// landed, then where the NPC stands.
				AnswerDamage(a_refId, a_seq, a_from, Protocol::DamageAnswer::Why::kApplied, a_damage);
				// The engine's reaction to a hit, with the attacker our game has of it, as Actor::DoHitMe gives every hit here:
				// a raider we run fights back at the friend who shoots it, and its combat group's entry for that friend's
				// stand-in is stamped with the attack, which its target selector weighs (CombatReaction::JudgeBlow says how,
				// and when not). Before the kill below: the reaction returns at once for one dead already.
				CombatReactions::FriendsBlow(actor, AttackerHere(a_from, a_byKind, a_by));
				// The friend's killing blow: the kill is theirs, and our report of the death names them (ReportDeaths and the
				// runtime reports: Protocol::ActorDeath::killerId). Only the blow that took the last of its health, by the
				// health read before it: the engine marks the NPC dead at its next update, so a later hit of this frame
				// lands on one with none left, and that overkill never takes the kill (NpcHold::FriendsBlows).
				// The friend's blow names no attacker: a protected NPC (only the player may kill it) or an essential one is only
				// knocked down by it, as by any blow but the player's own in single play (Actor::KillImpl asks CanKillMe;
				// SessionDeaths::RunnerKeeps), so it is not kept as the kill (NpcHold::FriendsBlowKills): the death that may
				// follow is whoever's the engine names. Said for each one, now and then: a death of one here without a player's
				// kill would be a bug (DeathWatcher says those, with their killer).
				//
				// Whose blow it was (since 0.29.0, Protocol::ActorHealth::byKind): their player's, or an NPC's their game runs
				// (their companion, a settler, a turret, their ghoul). An NPC's felling blow is that NPC's kill, as the game would
				// have it: our copy of it is named the killer (Actor::KillImpl, the engine's own kill with its killer, which also
				// knocks a protected or essential one down for an NPC's blow), so no script reads our player as akKiller and no
				// kill of a friend's is reported for it, but their companion's, which their own game counts as their kill
				// (CopyHealth::Credited). Up to 0.28 every relayed blow was their player's: an NPC our game ran that the joiner's
				// ghouls killed was reported as the joiner's kill (rig, 2026-12-02).
				if (const float after = values.GetActorValue(*info); NpcHold::FellBy(before, after)) {
					const bool essential = IsEssential(actor);
					const bool isProtected = !essential && ProtectedForKill(actor);
					const bool byNpc = a_byKind != Protocol::BlowBy::kPlayer;
					if (byNpc) {
						KillForFriendsNpc(actor, a_refId, a_from, a_byKind, a_by, before - after);
					}
					if (NpcHold::FriendsBlowKills(isProtected, essential)) {
						friendsBlows.Took(local, a_from, before, after, a_now, a_byKind != Protocol::BlowBy::kNpc);
					} else if (++friendsDowns <= 20) {
						REX::INFO("WorldSync: player {}'s {} blow took the last of {:08X}'s health here; {}: the game knocks it down, and the blow is no kill", a_from,
							Protocol::Name(a_byKind), a_refId, essential ? "essential (nothing kills it)" : "protected (only our player's own blow kills it)");
					}
				}
				break;
			}
			}
			return decision;
		}

		// Tries every NPC damage is held for again (DamageHold), each frame in the world: applied as the NPC loads or the
		// server's word that we run it comes, dropped once it can never be or after DamageHold::HOLD in the world.
		void RetryHeldDamage(Clock::time_point a_now)
		{
			const bool inWorld = CanApply();
			if (inWorld && !heldInWorld) {
				heldDamage.BackInWorld(a_now);  // the loading screen's time didn't count
			}
			heldInWorld = inWorld;
			if (!inWorld || heldDamage.Size() == 0) {
				return;
			}
			// The facts of each NPC once a pass, however many hits are held for it (a friend's automatic fire through our
			// loading screen is hundreds).
			std::unordered_map<std::uint32_t, DamageFacts> facts;
			heldDamage.Retry([&](DamageHold::Held& a_held) {
				auto of = facts.find(a_held.id);
				if (of == facts.end()) {
					of = facts.emplace(a_held.id, FactsOf(a_held.id)).first;
				}
				const auto decision = TakeDamage(a_held.id, a_held.fraction, a_now, true, a_held.seq, a_held.from, of->second, a_held.byKind, a_held.by);
				a_held.why = decision.why;
				// One of the hits took the last of its health: the rest held for it find it dead (the facts are read once a
				// pass), and are refused as such rather than taken off a corpse and answered applied.
				if (decision.verdict == DamageHold::Verdict::kApply && of->second.actor && of->second.info &&
					static_cast<RE::ActorValueOwner&>(*of->second.actor).GetActorValue(*of->second.info) <= 0.0f) {
					of->second.facts.deadHere = true;
				}
				return decision.verdict != DamageHold::Verdict::kHold;
			});
			for (const auto& gone : heldDamage.Expire(a_now)) {
				++damageDropped;
				if (droppedDamageLog.Due(a_now)) {
					REX::INFO("WorldSync: player {}'s damage on {:08X} ({:.0f}% of its health) refused: {} ({}; {} refused since the last line)", gone.from, gone.id, gone.fraction * 100.0f,
						DamageHold::Name(DamageHold::Why::kExpired), DamageHold::Name(gone.why), droppedDamageLog.Since());
				}
				AnswerDamage(gone.id, gone.seq, gone.from, Protocol::DamageAnswer::Why::kHeldTooLong, gone.fraction);
			}
		}

		// ScriptDoors::DOORS by the IDs this game has them under, once its data is loaded. A door whose plugin
		// isn't loaded keeps 0 and is never looked at.
		void ResolveScriptDoors()
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler || !scriptDoorQuests.empty()) {
				return;
			}
			for (const auto& door : ScriptDoors::DOORS) {
				const auto quest = handler->LookupForm<RE::TESQuest>(door.quest, door.file);
				scriptDoorQuests.push_back(quest ? quest->GetFormID() : 0);
				scriptDoorRefs.push_back(quest ? handler->LookupFormID(door.door, door.file) : 0);
				scriptDoorEffects.push_back(quest && door.effect != 0 ? handler->LookupFormID(door.effect, door.file) : 0);
			}
			const auto arrival = handler->LookupForm<RE::TESQuest>(ScriptDoors::ARRIVAL.quest, ScriptDoors::ARRIVAL.file);
			arrivalQuest = arrival ? arrival->GetFormID() : 0;
			constexpr auto& POWER = ScriptDoors::POWER;
			powerRefs = { handler->LookupFormID(POWER.lightsOn, POWER.file), handler->LookupFormID(POWER.lightsOff, POWER.file), handler->LookupFormID(POWER.panel, POWER.file) };
			for (std::size_t i = 0; i < ScriptDoors::STORY_GATES.size(); ++i) {
				storyGateQuests[i] = handler->LookupFormID(ScriptDoors::STORY_GATES[i].quest, ScriptDoors::STORY_GATES[i].file);
			}
			for (std::size_t i = 0; i < ScriptDoors::STORY_LOCKS.size(); ++i) {
				const auto& row = ScriptDoors::STORY_LOCKS[i];
				const auto  quest = handler->LookupForm<RE::TESQuest>(row.quest, row.file);
				storyLockQuests[i] = quest ? quest->GetFormID() : 0;
				storyLockRefs[i] = quest ? handler->LookupFormID(row.door, row.file) : 0;
			}
		}

		// LoadElevators::ELEVATORS by the IDs this game has them under.
		void ResolveElevators()
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return;
			}
			const auto here = [&](std::uint32_t a_id) { return a_id != 0 ? handler->LookupFormID(a_id, LoadElevators::PLUGIN) : 0; };
			for (std::size_t i = 0; i < elevatorIds.size(); ++i) {
				const auto& row = LoadElevators::ELEVATORS[i];
				std::ranges::transform(row.buttons, elevatorIds[i].buttons.begin(), here);
				elevatorIds[i].global = here(row.global);
				elevatorIds[i].enabler = here(row.enabler);
			}
		}

		// The elevator a state's reference stands for (the row's first button), or nullopt.
		std::optional<std::size_t> ElevatorOf(std::uint32_t a_refId)
		{
			const auto it = std::ranges::find_if(elevatorIds, [&](const ElevatorIds& a_ids) { return a_refId != 0 && a_ids.buttons[0] == a_refId; });
			return it != elevatorIds.end() ? std::optional{ static_cast<std::size_t>(it - elevatorIds.begin()) } : std::nullopt;
		}

		// Whether a load elevator's button is switched off, as its script has it; nullopt: no script to read yet. Until the
		// plugin's values are all in the script, a False is only the default: the object is made with the count of those left
		// (+20E9F00, ID 2314439), and it goes down as each is set (+2125580, ID 2315232).
		std::optional<bool> ElevatorOff(RE::TESObjectREFR* a_button)
		{
			const auto object = Papyrus::BoundObject(a_button, LoadElevators::SCRIPT, false);
			if (!object || !object->IsConstructed() || object->remainingPropsToInit != 0) {
				return std::nullopt;
			}
			const auto off = object->GetProperty(RE::BSFixedString{ LoadElevators::OFF.data() });
			return off && off->is<bool>() ? std::optional{ RE::BSScript::get<bool>(*off) } : std::nullopt;
		}

		// The load elevators a terminal switches on (LoadElevators): one that works here is said to the others, and one that
		// works in another player's game is switched on here, by the calls the terminal's own script makes.
		void LookAtElevators(Clock::time_point a_now, bool a_canApply)
		{
			for (std::size_t i = 0; i < elevatorIds.size(); ++i) {
				const auto& ids = elevatorIds[i];
				const auto& row = LoadElevators::ELEVATORS[i];
				if (ids.buttons[0] == 0) {
					continue;
				}
				std::array<RE::TESObjectREFR*, LoadElevators::MAX_BUTTONS> buttons{};
				LoadElevators::Place::Look                                 look;
				look.count = LoadElevators::ButtonsOf(row);
				for (std::size_t b = 0; b < look.count; ++b) {
					const auto button = SaveGuard::LookUp<RE::TESObjectREFR>(ids.buttons[b]);
					if (button && !button->IsDeleted()) {
						buttons[b] = button;
						look.buttons[b] = { !button->IsDisabled() && button->Get3D() && button->GetParentCell(), ElevatorOff(button) };
					}
				}
				const auto enabler = ids.enabler != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(ids.enabler) : nullptr;
				const auto global = ids.global != 0 ? RE::TESForm::GetFormByID<RE::TESGlobal>(ids.global) : nullptr;
				look.canApply = a_canApply;
				look.enablerOff = enabler && !enabler->IsDeleted() && enabler->IsDisabled();
				look.globalUnset = global && global->value != 1.0f;

				const auto act = elevators[i].See(look, a_now);
				if (act.say) {
					Protocol::RefState told{ ids.buttons[0] };
					told.open = Protocol::RefState::kYes;
					Queue(Protocol::Encode(told, Protocol::MessageType::kReportRefState));
					REX::INFO("WorldSync: {} ({:08X}) works here; said to the others", row.what, ids.buttons[0]);
				}
				for (std::size_t b = 0; b < look.count; ++b) {
					if (act.switchOn[b]) {
						const bool called = Papyrus::CallMethod(buttons[b], LoadElevators::SCRIPT, LoadElevators::SWITCH_ON, false);
						REX::INFO("WorldSync: {} ({:08X}) works in another player's game; {}", row.what, ids.buttons[b], called ? "switching it on here" : "its script took no call, asked again later");
					}
				}
				if (act.enable) {
					ConsoleQueue::Run(std::format("{:08X}.enable", ids.enabler));
					REX::INFO("WorldSync: {}: the way in ({:08X}) is brought here too", row.what, ids.enabler);
				}
				if (act.setGlobal) {
					global->value = 1.0f;
					REX::INFO("WorldSync: {}: the terminal's own note of it ({:08X}) is set", row.what, ids.global);
				}
			}
		}

		// Starts the quest whose stage opens a door, for a friend's stage, where it never ran (ScriptDoors::Door::starts).
		void StartDoorQuest(std::size_t a_door, RE::TESQuest* a_quest)
		{
			const auto& door = ScriptDoors::DOORS[a_door];
			const auto  result = QuestStart::Start(a_quest);
			if (result.wait) {
				scriptDoors.StartAgain(a_door);
				return;
			}
			if (!result.started) {
				REX::WARN("WorldSync: {:08X} isn't started for {}: {}", a_quest->GetFormID(), door.what, result.why);
				return;
			}
			REX::INFO("WorldSync: {:08X} never ran here; started for {}, {} in another player's game", a_quest->GetFormID(), door.what, door.state);
		}

		// The doors a quest's start locks until its scene opens them (ScriptDoors::STORY_LOCKS): one open here is told, and our
		// own lock comes off one that is open in another player's game.
		void LookAtStoryLocks(Clock::time_point a_now)
		{
			for (std::size_t i = 0; i < storyLockRefs.size(); ++i) {
				const auto  id = storyLockRefs[i];
				const auto& row = ScriptDoors::STORY_LOCKS[i];
				const auto  ref = id != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(id) : nullptr;
				const auto  quest = id != 0 ? RE::TESForm::GetFormByID<RE::TESQuest>(storyLockQuests[i]) : nullptr;
				const auto  lock = ref && !ref->IsDeleted() ? ref->GetLock() : nullptr;
				if (!lock || !quest) {
					continue;
				}
				const auto              state = ReadRefState(ref, false);
				ScriptDoors::StoryDoor::Look look;
				look.loaded = state.has_value() && ref->GetParentCell() && !pendingRefStates.contains(id);
				look.locked = (lock->flags & std::to_underlying(RE::REFR_LOCK::Flags::kLocked)) != 0;
				look.open = state && state->open == Protocol::RefState::kYes;
				look.passed = std::ranges::any_of(row.opened, [&](std::uint16_t a_stage) { return QuestStageLayout::IsStageDone(quest, a_stage); });
				look.sessionUnlocked = SessionHasUnlocked(id);
				switch (TellGate::Held(storyDoors[i].See(look, a_now), MaySay(a_now))) {
				case ScriptDoors::StoryDoor::Do::kTell: {
					Protocol::RefState told = *state;
					told.locked = Protocol::RefState::kNo;
					refBook.Sent(told);
					refusedStates.Settled(id);
					if (const auto it = watched.find(id); it != watched.end()) {
						it->second.lastSent = told;
						it->second.held = false;
					}
					Queue(Protocol::Encode(told, Protocol::MessageType::kReportRefState));
					REX::INFO("WorldSync: {} ({:08X}) is unlocked here; said to the others", row.what, id);
					break;
				}
				case ScriptDoors::StoryDoor::Do::kUnlock:
					lock->SetLocked(false);
					ref->AddLockChange();
					++refStatesApplied;
					REX::INFO("WorldSync: {} ({:08X}) was locked here by its quest; unlocked, as it is in another player's game", row.what, id);
					break;
				case ScriptDoors::StoryDoor::Do::kNothing:
					break;
				}
			}
		}

		// The Prydwen's arrival, in a game whose player didn't use the terminal: the friend's stage came without the flight
		// (ScriptDoors::Flight), so the effect is enabled here, as the terminal's script does. It plays once its 3D loads.
		void LookAtFlight(bool a_canApply)
		{
			constexpr auto PRYDWEN = ScriptDoors::PRYDWEN;
			const auto     told = RE::TESForm::GetFormByID<RE::TESQuest>(arrivalQuest);
			const auto     moors = RE::TESForm::GetFormByID<RE::TESQuest>(scriptDoorQuests[PRYDWEN]);
			const auto     effect = scriptDoorEffects[PRYDWEN] != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(scriptDoorEffects[PRYDWEN]) : nullptr;
			if (!told || !moors) {
				return;
			}
			ScriptDoors::Flight::Look look;
			look.told = QuestStageLayout::IsStageDone(told, ScriptDoors::ARRIVAL.stage);
			look.effectOff = effect && !effect->IsDeleted() && effect->IsDisabled();
			look.over = scriptDoors.Pending(PRYDWEN) || QuestStageLayout::IsStageDone(moors, ScriptDoors::DOORS[PRYDWEN].stage);
			look.canApply = a_canApply;
			if (flight.See(look)) {
				ConsoleQueue::Run(std::format("{:08X}.enable", scriptDoorEffects[PRYDWEN]));
				REX::INFO("WorldSync: the Prydwen is on its way in another player's game ({:08X} stage {}); its flight ({:08X}) enabled here too",
					arrivalQuest, ScriptDoors::ARRIVAL.stage, scriptDoorEffects[PRYDWEN]);
			}
		}

		// Whether our own story is where the door's stage may come (ScriptDoors::STORY_GATES); one without a row always is.
		bool StoryAllows(std::size_t a_door)
		{
			const auto gate = ScriptDoors::GateOf(a_door);
			if (!gate) {
				return true;
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(storyGateQuests[static_cast<std::size_t>(gate - ScriptDoors::STORY_GATES.data())]);
			return quest && std::ranges::any_of(gate->stages, [&](std::uint16_t a_stage) { return QuestStageLayout::IsStageDone(quest, a_stage); });
		}

		// The elevator outside ArcJet, off in a game whose power isn't on yet: the way to where the power's stage can be set.
		void LookAtPowerLift(Clock::time_point a_now, bool a_canApply)
		{
			const auto panel = SaveGuard::LookUp<RE::TESObjectREFR>(powerRefs[2]);
			const bool loaded = panel && !panel->IsDeleted() && !panel->IsDisabled() && panel->Get3D() && panel->GetParentCell();
			const bool wanted = scriptDoors.Pending(ScriptDoors::ARCJET) && StoryAllows(ScriptDoors::ARCJET);
			if (powerLift.See(wanted, loaded, a_canApply, a_now)) {
				ConsoleQueue::Run(std::format("{:08X}.cf \"{}\"", powerRefs[2], ScriptDoors::POWER.call));
				REX::INFO("WorldSync: the elevator outside ArcJet ({:08X}) works here now: the power is on in another player's game", powerRefs[2]);
			}
		}

		// Looks at the doors only a quest stage opens, and the Prydwen (ScriptDoors), twice a second: one our player
		// opened (or our game's flyover moored) is reported (a stage of a quest QuestSync doesn't share), and the
		// session's are set here once their door is loaded (the Prydwen's at once). The host's game reports those open
		// in its world once its server welcomes it.
		void LookAtScriptDoors(Clock::time_point a_now, bool a_hosting)
		{
			if (a_now < nextDoorLook || scriptDoorQuests.empty()) {
				return;
			}
			nextDoorLook = a_now + DOOR_LOOK_INTERVAL;
			// Not at the main menu or behind a loading screen: the first look after a load must see the save's stages.
			if (!InWorld()) {
				return;
			}
			if (a_hosting && !std::exchange(scriptDoorsReported, true)) {
				scriptDoors.ReportOpen();
			}
			const bool canApply = CanApply() && !GameStop::Now();  // a menu pauses scripts
			if (canApply) {
				LookAtStoryLocks(a_now);
			}
			LookAtFlight(canApply);
			LookAtPowerLift(a_now, canApply);
			LookAtElevators(a_now, canApply);
			for (std::size_t i = 0; i < scriptDoorQuests.size(); ++i) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(scriptDoorQuests[i]);
				if (!quest) {
					continue;
				}
				const auto& door = ScriptDoors::DOORS[i];
				const auto  ref = SaveGuard::LookUp<RE::TESObjectREFR>(scriptDoorRefs[i]);
				ScriptDoors::Look look;
				look.running = (quest->data.flags & StageLog::QUEST_RUNNING) != 0 && StoryAllows(i);
				look.done = QuestStageLayout::IsStageDone(quest, door.stage);
				if (door.starts && !look.done && scriptDoors.Pending(i)) {
					// One just started runs once its scripts are ready (QuestStart::InitPending). Never one that ran before.
					look.running = look.running && !QuestStart::InitPending(quest);
					look.canStart = QuestStageLayout::DigestOf(quest).count == 0 && QuestStart::Judge(quest) == QuestStartRules::Verdict::kStart;
				}
				look.doorLoaded = ref && !ref->IsDeleted() && !ref->IsDisabled() && ref->Get3D() && ref->GetParentCell();
				look.canApply = canApply;
				// Our own game on its way to the stage (the flyover effect enabled: its script plays the flight once its 3D loads, indoors too, and sets the stage itself).
				const auto effect = scriptDoorEffects[i] != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(scriptDoorEffects[i]) : nullptr;
				look.busy = effect && !effect->IsDeleted() && !effect->IsDisabled();
				switch (scriptDoors.See(i, look, a_now)) {
				case ScriptDoors::Act::kReport:
					Queue(Protocol::Encode(Protocol::QuestStage{ quest->GetFormID(), door.stage }, Protocol::MessageType::kReportQuestStage));
					++scriptDoorsSent;
					REX::INFO("WorldSync: {} is {} here ({:08X} stage {}); shared", door.what, door.state, quest->GetFormID(), door.stage);
					break;
				case ScriptDoors::Act::kStart:
					StartDoorQuest(i, quest);
					break;
				case ScriptDoors::Act::kSet:
					// Through the console, as QuestSync sets a friend's stage: the stage's script runs as it did for them.
					ConsoleQueue::Run(std::format("setstage {:08X} {}", quest->GetFormID(), door.stage));
					if (i == ScriptDoors::ARCJET) {  // the generator room's lights, which the stage before this one switches
						ConsoleQueue::Run(std::format("{:08X}.enable", powerRefs[0]));
						ConsoleQueue::Run(std::format("{:08X}.disable", powerRefs[1]));
					}
					++scriptDoorsSet;
					REX::INFO("WorldSync: {} {} here now (setting {:08X} stage {}, done in another player's game)", door.what, door.state, quest->GetFormID(), door.stage);
					break;
				case ScriptDoors::Act::kHold:
					REX::INFO("WorldSync: {} is {} in another player's game, and ours is on its way ({:08X} enabled): waiting for it to set {:08X} stage {}",
						door.what, door.state, scriptDoorEffects[i], quest->GetFormID(), door.stage);
					break;
				case ScriptDoors::Act::kGiveUp:
					++scriptDoorsGaveUp;
					REX::WARN("WorldSync: {:08X} stage {} still not done {} s after setting it; {} left as it is", quest->GetFormID(), door.stage,
						std::chrono::duration_cast<std::chrono::seconds>(ScriptDoors::Book::TIMEOUT).count(), door.what);
					break;
				case ScriptDoors::Act::kNone:
					break;
				}
			}
		}

		// Applies whatever waits for reference a_id (an actor's death or health, changes to a container, a
		// pickup, a door's state). A lookup in each queue; the game is asked only about what waits. Returns
		// how many were applied.
		std::size_t ApplyWaiting(std::uint32_t a_id, bool a_inWorld)
		{
			std::size_t done = 0;
			if (reports.RetryOne(a_id, [&](std::uint32_t a_ref, const DeathReports::Report& a_death) { return TryKill(a_ref, a_death, a_inWorld); })) {
				++done;
			}
			if (const auto it = pendingHealth.find(a_id); it != pendingHealth.end() && (dead.Contains(a_id) || TrySetHealth(a_id, it->second, a_inWorld))) {
				pendingHealth.erase(it);
				++done;
			}
			done += RetryContainer(a_id, a_inWorld);
			if (pendingPickups.contains(a_id) && TryApplyPickup(a_id, a_inWorld)) {
				pendingPickups.erase(a_id);
				catchUpPickups.erase(a_id);
				++done;
			}
			if (const auto it = pendingRefStates.find(a_id); it != pendingRefStates.end() && TryApplyRefState(it->second, a_inWorld)) {
				pendingRefStates.erase(it);
				++done;
			}
			if (a_inWorld && Destructibles::ApplyWaiting(a_id)) {
				++done;
			}
			if (a_inWorld && MovedObjects::ApplyWaiting(a_id)) {
				++done;
			}
			return done;
		}

		// The ones held for a quest's start (StartHold.h): judged, and let go or killed as it ends.
		void LookAtStartHolds(Clock::time_point a_now)
		{
			const auto since = a_now - std::exchange(startHoldsLooked, a_now);
			if (startHolds.Empty()) {
				return;
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto place = player ? player->GetCurrentLocation() : nullptr;
			for (const auto id : startHolds.Ids()) {
				const auto       questId = startHolds.QuestOf(id);
				const auto       quest = RE::TESForm::GetFormByID<RE::TESQuest>(questId);
				const auto       actor = LoadedActor(id);
				StartHold::Facts facts{ .here = actor && !actor->IsDisabled() && !actor->IsDead(false), .wanted = quest && dead.Contains(id) && reports.Holds(id) };
				if (quest) {
					facts.started = (quest->data.flags & StageLog::QUEST_RUNNING) != 0 || (quest->data.flags & StageLog::QUEST_COMPLETED) != 0 ||
					                !QuestStageLayout::Done(quest).empty();
				}
				facts.taken = facts.here && facts.started && TakenBy(actor, questId);
				facts.inPlace = StartHolds::StartsAt(questId, place);
				const auto verdict = startHolds.Judge(id, facts, since);
				if (verdict == StartHold::Verdict::kHold) {
					StartHolds::Still(actor);  // a save put it back
					continue;
				}
				StartHolds::PutBack(id);
				startHoldsStarted += verdict == StartHold::Verdict::kStarted ? 1 : 0;
				REX::INFO("WorldSync: {:08X} is held still no more ({})", id,
					verdict == StartHold::Verdict::kStarted    ? std::format("quest {:08X} has it: killed now", questId) :
					verdict == StartHold::Verdict::kNotStarted ? std::format("quest {:08X} didn't start with it: killed now", questId) :
																 std::string{ "gone from here, or not to die here" });
				if (verdict != StartHold::Verdict::kLetGo) {
					ApplyWaiting(id, true);
				}
			}
		}

		// The locks the session went back to, twice a second.
		void LookAtWentBack(Clock::time_point a_now)
		{
			if (wentBackLocks.Empty() || a_now < nextWentBackLook) {
				return;
			}
			nextWentBackLook = a_now + DoorShare::POLL_INTERVAL;
			const auto due = wentBackLocks.Due([&](std::uint32_t a_id) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
				const auto cell = ref ? ref->GetParentCell() : nullptr;
				const auto base = ref ? ref->GetObjectReference() : nullptr;
				const auto state = ReadRefState(ref, false);
				return WentBack::Locks::Look{ .here = state && cell && cell->IsAttached(),
					.door = base && base->Is(RE::ENUM_FORM_ID::kDOOR),
					.open = state && state->open == Protocol::RefState::kYes,
					.settled = a_now - applyingSince >= DoorShare::LOAD_SETTLE };
			});
			for (const auto& state : due) {
				(void)TryApplyRefState(state, true);  // (here: nothing to wait for)
				const auto now = ReadRefState(SaveGuard::LookUp<RE::TESObjectREFR>(state.refId), false);
				// What it reads now is where it stands, no change of ours to tell.
				if (const auto it = watched.find(state.refId); it != watched.end() && now) {
					it->second.lastSent = *now;
					it->second.held = false;
					it->second.used = false;
				}
				const bool on = now && now->locked == Protocol::RefState::kYes;
				wentBackLocked += on;
				REX::INFO("WorldSync: {:08X} {} (the session went back to before it was opened)", state.refId, on ? "is locked again" : "stays unlocked: our player couldn't open it again, or it has no lock here");
			}
		}

		// Every reference something waits for.
		std::vector<std::uint32_t> WaitingIds()
		{
			auto ids = loot.Containers();
			const auto held = reports.Refs();
			ids.reserve(ids.size() + held.size() + pendingHealth.size() + pendingPickups.size() + pendingRefStates.size());
			ids.insert(ids.end(), held.begin(), held.end());
			for (const auto& [id, health] : pendingHealth) {
				ids.push_back(id);
			}
			ids.insert(ids.end(), pendingPickups.begin(), pendingPickups.end());
			for (const auto& [id, state] : pendingRefStates) {
				ids.push_back(id);
			}
			const auto wrecks = Destructibles::WaitingRefs();
			ids.insert(ids.end(), wrecks.begin(), wrecks.end());
			const auto places = MovedObjects::WaitingRefs();
			ids.insert(ids.end(), places.begin(), places.end());
			return ids;
		}

		// Once a session, when what our game was told of its shared history nears what a session can hold:
		// past that, kills, pickups and loot stop being shared, and the player should know why.
		void NoticeHistory()
		{
			const auto percent = SharedHistoryPercent(dead.Size(), pickedUpKnown.size(), loot.Point().containerFrom);
			if (percent < 80 || historyNoticedIn == loot.Point().sessionId) {
				return;
			}
			historyNoticedIn = loot.Point().sessionId;
			REX::WARN("WorldSync: the session's shared history is {}% full", percent);
			Hud::Notify(Text::Format("world.history_full", { { "percent", (std::min)(percent, std::size_t{ 100 }) } }));
		}
	}

	bool InWorld()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell()) {
			return false;
		}
		return !Hud::LoadingScreenUp();
	}

	void Install()
	{
		if (const auto source = RE::TESDeathEvent::GetEventSource()) {
			source->RegisterSink(&deathWatcher);
			REX::INFO("WorldSync: watching deaths");
		} else {
			REX::ERROR("WorldSync: death event source unavailable");
		}
		if (const auto source = RE::TESObjectLoadedEvent::GetEventSource()) {
			source->RegisterSink(&loadWatcher);
		}
		if (const auto source = RE::TESHitEvent::GetEventSource()) {
			source->RegisterSink(&hitWatcher);
			// First in the source's list: a sink ahead of ours that stops hits no longer stops them for us. The tap's send hook
			// handles any that still never reach it (EventTap.h).
			EventTap::PutHitSinkFirst(&hitWatcher);
		}
		EventTap::SetHitHandler(&HandleStoppedHit);
		if (const auto source = RE::TESContainerChangedEvent::GetEventSource()) {
			source->RegisterSink(&containerWatcher);
		}
		if (const auto source = RE::TESActivateEvent::GetEventSource()) {
			source->RegisterSink(&activateWatcher);
		}
		EffectWatch::Install();  // our player's touches and effects on NPCs, for NpcSync's effect hold
		if (const auto source = RE::TESHarvestEvent::ItemHarvested::GetEventSource()) {
			source->RegisterSink(&harvestWatcher);
		} else {
			REX::ERROR("WorldSync: harvest event source unavailable; picked plants are not shared");
		}
		if (const auto source = RE::TESEquipEvent::GetEventSource()) {
			source->RegisterSink(&equipWatcher);
		}
		if (const auto ui = RE::UI::GetSingleton()) {
			ui->RegisterSink<RE::MenuOpenCloseEvent>(&menuWatcher);
		}
		Gifts::Install();    // a gift's copy leaves its container before the cell goes
		Storage::Install();  // workshop mode and the scripts' item changes, for the host's workbench
		FindVendorChests();
		ResolveScriptDoors();
		ResolveElevators();
		ResolveGateLists();
		ResolveLairDoors();
	}

	void OnWelcome(bool a_friendlyFire, bool a_perPlayerLoot, std::uint32_t a_hostId, bool a_sameSession)
	{
		friendlyFire = a_friendlyFire;
		lootRule.OnWelcome(a_perPlayerLoot);
		EventTap::OnWelcome();  // our hit sink is first again if a plugin moved it, and the other sinks on the sources are listed once
		reports.Host(a_hostId);     // with a shared story, the host's game speaks for the story (DeathReports::Book::Live)
		dead.Expect(Clock::now());  // the session's world state follows the welcome
		if (tellGate.Welcome(a_sameSession, Clock::now())) {
			watched.clear();  // what waits to be said is of a world of our own, or another session's
			refBook.Clear();
		}
		// This server knows none of our raids yet: told ahead of all that waits, or a death in one from the last moments of a broken
		// link would come before its raid, and be everybody's.
		raidsTold = RaidSettlements::Told();
		if (!raidsTold->empty()) {
			std::scoped_lock l{ outgoingLock };
			outgoing.insert(outgoing.begin(), RaidsPacket(*raidsTold));
		}
		lairBook.OnWelcome();       // this session's server may lack what we said before it
		for (auto& elevator : elevators) {
			elevator.OnWelcome();  // nor what elevators work here
		}
		heldDamage.Clear();         // what was held was for the session we were in before (its server answers those hits for us as we leave it)
	}

	void OnRules(bool a_perPlayerLoot)
	{
		lootRule.OnWelcome(a_perPlayerLoot);
	}

	void OnSessionLeft()
	{
		lootRule.OnSessionLeft();
	}

	bool OnFriendlyFire(bool a_on)
	{
		return friendlyFire.exchange(a_on) != a_on;
	}

	bool FriendlyFire()
	{
		return friendlyFire.load(std::memory_order_relaxed);
	}

	LootSync::Loot& Loot()
	{
		return loot;
	}

	LootScope::HolderFacts HolderFactsOf(std::uint32_t a_ref)
	{
		return ReadHolderFacts(a_ref);
	}

	std::map<std::uint32_t, std::int64_t> SharedIn(std::uint32_t a_container)
	{
		return LootSync::SharedIn(engine, a_container);
	}

	std::optional<std::map<std::uint32_t, std::int64_t>> GearIn(std::uint32_t a_container)
	{
		return engine.Gear(a_container);
	}

	std::set<std::uint32_t> AliasedIn(std::uint32_t a_container)
	{
		return LootSync::Aliased(engine, a_container);
	}

	bool Shares(std::uint32_t a_container, std::uint32_t a_item)
	{
		return LootScope::Of(ReadHolderFacts(a_container), ReadItemFacts(RE::TESForm::GetFormByID(a_item)), LootScope::Direction::kTake) == LootScope::Scope::kShared;
	}

	std::optional<Protocol::StorageListing> StorageListing(std::uint32_t a_container)
	{
		return loot.Listing(a_container, engine);
	}

	void CorrectStorage(const Protocol::ContainerChange& a_change)
	{
		loot.Correct(a_change, engine);
	}

	Protocol::PileDone StorageDone()
	{
		return loot.PileDone(engine);
	}

	void QueueEvent(std::vector<std::uint8_t> a_packet)
	{
		Queue(std::move(a_packet));
	}

	namespace
	{
		// The Apply* entry points, with CanApply() worked out by the caller (once for a whole world state).
		// a_catchUp: named by a world state, not a live report (catchUpPickups). One still waiting from a live report stays live.
		void OfferPickup(std::uint32_t a_refId, bool a_inWorld, bool a_catchUp = false)
		{
			if (!IsShareableRef(a_refId)) {
				return;
			}
			pickedUpKnown.insert(a_refId);
			if (!a_catchUp) {
				catchUpPickups.erase(a_refId);
			} else if (!pendingPickups.contains(a_refId)) {
				catchUpPickups.insert(a_refId);
			}
			if (!TryApplyPickup(a_refId, a_inWorld)) {
				pendingPickups.insert(a_refId);
			} else {
				catchUpPickups.erase(a_refId);
			}
		}

		// a_retry: a report refused before, offered again (DoorShare::Refused): a refusal again is neither logged nor counted.
		void OfferRefState(const Protocol::RefState& a_state, bool a_inWorld, bool a_retry = false)
		{
			if (!IsShareableRef(a_state.refId)) {
				return;
			}
			// A load elevator's button stands for the elevator: it works for one, so for all, wherever they are (LoadElevators).
			if (const auto elevator = ElevatorOf(a_state.refId)) {
				if (a_state.open == Protocol::RefState::kYes) {
					elevators[*elevator].Heard();
				}
				return;
			}
			const bool storyLock = StoryLockOf(a_state.refId).has_value();
			if (storyLock && !ScriptDoors::TakesStoryLock(a_state)) {
				return;  // a lock their own quest put there, or an older game's word: ours is our quest's
			}
			// A live report (one that names its reporter) counts only when they are near the thing, if the
			// thing is here to measure against: a lock changed from across the map is a mistake or mischief.
			// A world state names nobody and is taken as it is. A refused report is kept and offered again for a
			// while (DoorShare::Refused): the server kept it, so nothing else would bring it here before a world state.
			// (A story's door that is open for one is open for all, wherever they went since.)
			if (a_state.playerId != 0 && !storyLock) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_state.refId);
				if (ref && ref->Get3D()) {
					// Near the thing means in its own cell (a multi-room interior's doors are in the cell the thing is in, which
					// is not always the one our player stands in): their position is read against the thing's cell, ours only
					// when the thing has none.
					std::string why;
					const auto  thingCell = ref->GetParentCell();
					const auto  senderAt = thingCell ? RemotePlayers::PositionIn(a_state.playerId, thingCell, &why) : RemotePlayers::PositionOf(a_state.playerId);
					// A gate's terminal can be down the corridor. An ambush's creature runs in their game wherever they stand
					// in its loaded cells (AmbushShare::REACH).
					const auto  reach = IsSharedGate(ref) ? SharedGates::REACH : IsAmbush(ref) ? AmbushShare::REACH : IsLairControl(ref) ? LairDoors::REACH : ACTIVATION_REACH;
					// A door on a lift's car rides with it (LiftRules::Apart).
					const auto  at = [](const RE::NiPoint3& a_point) { return LiftRules::At{ a_point.x, a_point.y, a_point.z }; };
					const float apart = senderAt ? LiftRules::Apart(at(*senderAt), at(ref->data.location), at(ref->Get3D()->world.translate)) : 0.0f;
					if (!senderAt || apart > reach) {
						refusedStates.Keep(a_state, Clock::now());
						if (!a_retry) {
							++refStatesRefused;
							REX::INFO("WorldSync: {:08X} (cell {:08X}) state from player {} refused: they are {} away; offered again for {} s", a_state.refId,
								thingCell ? thingCell->GetFormID() : 0, a_state.playerId,
								senderAt ? std::format("{:.0f}", apart) : std::format("nowhere known ({})", why.empty() ? "no cell to compare with" : why),
								std::chrono::duration_cast<std::chrono::seconds>(DoorShare::Refused::KEEP).count());
						}
						return;
					}
				}
			}
			// Taken (or a world state, the session's latest word): whatever was refused of this door before is older.
			if (a_retry) {
				++refStatesRetaken;
				REX::INFO("WorldSync: {:08X} state from player {} refused before, taken now: their stand-in is near", a_state.refId, a_state.playerId);
			}
			refusedStates.Settled(a_state.refId);
			// Unlocked here and not said yet: their older lock doesn't undo it (a state of theirs still to be applied is no unlock of ours).
			if (const auto it = watched.find(a_state.refId); it != watched.end() && !pendingRefStates.contains(a_state.refId)) {
				const auto ours = ReadRefState(SaveGuard::LookUp<RE::TESObjectREFR>(a_state.refId), !it->second.quiet);
				if (ours && DoorShare::KeepsOurUnlock(it->second.lastSent, *ours, a_state)) {
					++unlocksKept;
					if (unlocksKeptLogged.size() < 64 && unlocksKeptLogged.insert(a_state.refId).second) {
						REX::INFO("WorldSync: {:08X} not locked by {}'s word: it was unlocked here since, which is said once our player is near it", a_state.refId,
							a_state.playerId != 0 ? std::format("player {}", a_state.playerId) : "the session");
					}
					return;
				}
			}
			// A world state repeats what we know each time it comes: only news is applied (DoorShare::Book).
			if (!refBook.Take(a_state)) {
				return;
			}
			// The session went back to before this lock was opened: put on by its own rules (LookAtWentBack), as a door could shut
			// our player in. Our watcher's book of it stays until then, so its being open is no news of ours.
			if (a_state.mark == Protocol::RefState::kWentBack) {
				pendingRefStates.erase(a_state.refId);
				wentBackLocks.Told(a_state);
				return;
			}
			wentBackLocks.Drop(a_state.refId);
			// So our own watcher doesn't report this change back, nor what the state leaves out (DoorShare::Heard).
			if (const auto it = watched.find(a_state.refId); it != watched.end()) {
				const auto                ours = ReadRefState(SaveGuard::LookUp<RE::TESObjectREFR>(a_state.refId), !it->second.quiet);
				const Protocol::RefState had = it->second.lastSent.refId != 0 ? it->second.lastSent : ours.value_or(Protocol::RefState{});
				it->second.lastSent = DoorShare::Heard(a_state, had, !ours || ours->open != Protocol::RefState::kUnknown);
			}
			if (TryApplyRefState(a_state, a_inWorld)) {
				pendingRefStates.erase(a_state.refId);
			} else {
				pendingRefStates[a_state.refId] = a_state;
			}
		}
	}

	bool IsAmbushFurniture(RE::TESObjectREFR* a_ref)
	{
		return a_ref && !a_ref->IsDeleted() && IsAmbush(a_ref) && HasOwnGraph(a_ref);
	}

	std::optional<bool> AmbushSaid(std::uint32_t a_furniture)
	{
		const auto known = refBook.Known(a_furniture);
		if (!known || known->open == Protocol::RefState::kUnknown) {
			return std::nullopt;
		}
		return known->open == Protocol::RefState::kYes;
	}

	void ReportAmbush(std::uint32_t a_furniture, bool a_open)
	{
		if (!IsShareableRef(a_furniture)) {
			return;
		}
		AmbushShare::Said said{ a_open ? AmbushShare::Say::kOpened : AmbushShare::Say::kClosed, a_furniture };
		const auto        state = AmbushShare::Report(said);
		// What the session hears back (its world state) is then no news here, and a friend's later word is.
		refBook.Sent(state);
		pendingRefStates.erase(a_furniture);
		refusedStates.Settled(a_furniture);
		Queue(Protocol::Encode(state, Protocol::MessageType::kReportRefState));
		++(a_open ? ambushOpensSent : ambushClosesSent);
		const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_furniture);
		const auto base = ref ? ref->GetObjectReference() : nullptr;
		REX::INFO("WorldSync: ambush furniture {:08X} (base {:08X}) {} here and said to the others", a_furniture, base ? base->GetFormID() : 0,
			a_open ? "opened (the creature our game runs came out of it)" : "closed again (a creature our game runs lies in it)");
	}

	void ApplyRemoteDeath(const Protocol::ActorDeath& a_death)
	{
		// One that died in another player's raid lives on in our world (RaidWard), but for a copy placed for one our game has no
		// reference of (below), which is in no save.
		const bool ours = Protocol::IsSpawnRef(a_death.refId) || RaidWard::Died(a_death.refId, a_death.raiders);
		if (!ours && !Spawns::IsAbsent(a_death.refId)) {
			return;
		}
		NpcSync::OnRemoteDeath(a_death.refId);  // what our copy was given goes with its life (RolledGear::Given)
		if (Protocol::IsSpawnRef(a_death.refId)) {
			spawnHealths.Forget(a_death.refId);  // a health still waiting is the dead one's, never a later spawn's under its id
			Spawns::ApplyDeath(a_death);  // a spawn's: its death is the session's for no longer than it lives
			return;
		}
		// A plugin's NPC our game has no reference of: our copy of it dies (Spawns::Absent). Its death is the session's
		// all the same, below, for our own reference once our game has it.
		if (Spawns::IsAbsent(a_death.refId)) {
			spawnHealths.Forget(a_death.refId);
			Spawns::ApplyDeath(a_death);
		}
		if (!ours) {
			return;
		}
		// The same death again from the player we heard it from: where the corpse came to rest in their game
		// (Protocol::CORPSE_REST_WINDOW). A report still held kills it there; one done moves our corpse.
		if (dead.RestsFrom(a_death.refId, a_death.playerId, Clock::now())) {
			++restsApplied;
			if (reports.Rests(a_death.refId, a_death.x, a_death.y, a_death.z) || !CanApply()) {
				return;
			}
			if (const auto actor = LoadedActor(a_death.refId); actor && DeadHere(actor)) {
				PlaceCorpse(actor, RE::NiPoint3{ a_death.x, a_death.y, a_death.z });
			}
			return;
		}
		TakeDeath(a_death.refId, reports.Received(a_death, Clock::now()), CanApply());
	}

	FoundDead::Npc DescribeStory(RE::Actor* a_actor)
	{
		return DescribeDead(a_actor);
	}

	RE::TESQuest* QuestWaitingToStart(RE::Actor* a_actor)
	{
		return a_actor ? StartWaitingFor(a_actor) : nullptr;
	}

	void ApplyRemoteActivation(std::uint32_t a_refId, std::uint32_t a_playerId, Protocol::LiftFloor a_floor)
	{
		if (!InWorld() || Story::InOpening() || !IsShareableRef(a_refId)) {
			return;
		}
		const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_refId);
		if (!ref || ref->IsDeleted() || !ref->Get3D() || !ref->GetParentCell()) {
			return;  // not where we are: whatever it drives reaches us as a door state, or not at all
		}
		const auto base = ref->GetObjectReference();
		if (!base || (!base->Is(RE::ENUM_FORM_ID::kACTI) && (!base->Is(RE::ENUM_FORM_ID::kDOOR) || a_floor == Protocol::LiftFloor::kNone))) {
			return;  // a door only as what calls a lift
		}
		// A shared gate pressed by hand: its state follows (SharedGates), where a replayed press would toggle it, the
		// wrong way if ours and theirs disagree.
		if (IsSharedGate(ref)) {
			++gatePressesLeft;
			return;
		}
		// A trap: its state is shared (Traps). A press replayed by the stand-in would disarm ours, and the disarm's XP
		// and reward go to our player.
		if (Traps::IsTrap(ref)) {
			++activationsRefused;
			return;
		}
		// Only a press by someone standing at the thing: a report naming a far-away activator (or
		// from a player we know nothing about) would run its script here on their say-so.
		const auto senderAt = RemotePlayers::PositionOf(a_playerId);
		const auto at = [](const RE::NiPoint3& a_point) { return LiftRules::At{ a_point.x, a_point.y, a_point.z }; };
		if (!senderAt || !LiftRules::PressedBeside(at(*senderAt), at(ref->data.location), at(ref->Get3D()->world.translate), a_floor != Protocol::LiftFloor::kNone, ACTIVATION_REACH)) {
			++activationsRefused;
			return;
		}
		// A lift goes to the floor theirs went to (Lifts), and a load elevator's own panel never takes our player along from afar.
		if (Lifts::TakePress(*ref, a_playerId, a_floor)) {
			++activationsApplied;
			return;
		}
		if (base->Is(RE::ENUM_FORM_ID::kDOOR) || Lifts::TakesUsAway(*ref)) {
			++activationsRefused;
			return;
		}
		// The friend's stand-in presses it, not our player: an activator's script acts on whoever pressed it
		// (a sink's drink gave our player rads, a teleport marker moved them). Without a stand-in here (not
		// spawned yet, or gone) it isn't pressed: the door or lock it drives is on the friend's watch and
		// arrives as its state.
		const auto standIn = SaveGuard::LookUp<RE::Actor>(RemotePlayers::ActorIdOf(a_playerId));
		if (!standIn || standIn->IsDeleted() || !standIn->Get3D() || !standIn->GetParentCell()) {
			++activationsRefused;
			return;
		}
		ref->ActivateRef(standIn, nullptr, 0, false, false, false);
		++activationsApplied;
	}

	bool ApplyScriptDoor(const Protocol::QuestStage& a_stage)
	{
		MainThread::Assert("WorldSync::ApplyScriptDoor");
		const auto door = ScriptDoors::Find(scriptDoorQuests, a_stage.quest, a_stage.stage);
		if (!door) {
			return false;
		}
		const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_stage.quest);
		if (quest && !scriptDoors.Pending(*door) && !QuestStageLayout::IsStageDone(quest, a_stage.stage)) {
			const auto& known = ScriptDoors::DOORS[*door];
			REX::INFO("WorldSync: {} is {} in another player's game ({:08X} stage {}); {}", known.what, known.state, a_stage.quest, a_stage.stage,
				known.loaded ? "set here once it is loaded" : "set here at once");
		}
		scriptDoors.Take(*door);
		return true;
	}

	void ApplyWorldState(const Protocol::WorldState& a_state)
	{
		MainThread::Assert("WorldSync::ApplyWorldState");
		const bool inWorld = CanApply();
		for (const auto& one : a_state.raidDead) {
			(void)RaidWard::Died(one.settler, one.raiders);  // never killed for it: hidden, or, in a raid of ours, as our world has it
		}
		for (const auto id : a_state.deadActors) {
			TakeDeath(id, DeathReports::Book::Replayed(Clock::now()), inWorld);
		}
		dead.Settle();
		tellGate.StateTaken();
		// The server sends the changes our world doesn't have: those made since our save. Our own
		// are skipped (see ContainerLedger::Receiver).
		engine.inWorld = inWorld;
		const auto strays = loot.Numbers().Numbers().Stats().strays;
		const auto lost = loot.CatchUp(a_state.containerFirstIndex, a_state.containerChanges, Clock::now(), engine);
		engine.inWorld.reset();
		if (lost) {
			REX::WARN("WorldSync: the server's log is shorter than our save (lost {} changes); counting again from #{}", lost, a_state.containerFirstIndex);
		}
		if (const auto letGo = loot.Numbers().Numbers().Stats().strays - strays) {
			REX::WARN("WorldSync: the server's log ends at #{}; let go of {} waiting container changes numbered past it", a_state.containerFirstIndex, letGo);
		}
		for (const auto id : a_state.pickedUp) {
			OfferPickup(id, inWorld, true);
		}
		for (const auto& state : a_state.refStates) {
			OfferRefState(state, inWorld);
		}
		for (const auto& stage : a_state.questStages) {
			if (!ApplyScriptDoor(stage)) {
				QuestSync::Apply(stage, false);
			}
		}
		QuestSync::OnSessionList(a_state.questStages);
		// Now, not as the link comes up: what a game tells before the server's welcome is lost.
		scriptDoors.ReportOwned();
		REX::INFO("WorldSync: session state: {} dead, {} in raids, {} container changes from #{}, {} pickups, {} doors, {} quest stages",
			a_state.deadActors.size(), a_state.raidDead.size(), a_state.containerChanges.size(), a_state.containerFirstIndex, a_state.pickedUp.size(),
			a_state.refStates.size(), std::ranges::count_if(a_state.questStages, [](const Protocol::QuestStage& a_stage) { return !QuestTally::IsMarkNumber(a_stage.stage); }));
		NoticeHistory();
	}

	void ApplyRemoteHealth(std::uint32_t a_refId, float a_health, float a_maximum)
	{
		// The maximum the report's share is of, in the NPC's own game: kept beside our copy's, loaded or not, so a copy
		// whose maximum is another is found and said (CopyWatch::RunnersMaximum). a_refId is the session's id for the NPC,
		// which is what CopyWatch knows a copy by. Nothing is set from it.
		if (Protocol::IsSpawnRef(a_refId) || Spawns::IsAbsent(a_refId) || IsShareableRef(a_refId)) {
			CopyWatch::RunnersMaximum(a_refId, a_maximum);
		}
		// A spawn's: our own NPC, or our copy of a friend's. The same for our copy of a plugin's NPC our game has no
		// reference of (Spawns::Absent). One whose copy is not placed or not loaded yet, or a spawn not heard of yet (a
		// joiner hears of a hurt one's health just before the spawn itself), takes it once its copy stands loaded
		// (SpawnHealths). Not our own spawn's: our game's reading is the truth there.
		if (Protocol::IsSpawnRef(a_refId) || Spawns::IsAbsent(a_refId)) {
			const auto local = Spawns::LocalOf(a_refId);
			if (local != 0 && TrySetHealth(local, a_health, CanApply())) {
				spawnHealths.Forget(a_refId);
			} else if (Spawns::Expects(a_refId) || local == 0) {
				spawnHealths.Heard(a_refId, a_health, Clock::now());
			}
			return;
		}
		if (!IsShareableRef(a_refId)) {
			return;
		}
		// One our game runs: the word of the game our hit took it over from (the server passes on no other report to a
		// runner). What it dealt beyond our reading is taken off; nothing is set, nor kept for a raise.
		if (const auto local = NpcSync::LocalPlayer(); local != 0 && NpcSync::Owner(a_refId) == local) {
			TakeOldRunnersWord(a_refId, a_health);
			return;
		}
		// Kept whatever our copy is: one lying dead here and raised later (RaiseCopies) takes it then.
		if (heardHealth.size() >= MAX_PENDING_HEALTH && !heardHealth.contains(a_refId)) {
			heardHealth.clear();
		}
		heardHealth.insert_or_assign(a_refId, a_health);
		if (dead.Contains(a_refId)) {
			DropHealth(a_refId, "a friend's report of its health", a_health);
			return;
		}
		if (TrySetHealth(a_refId, a_health, CanApply())) {
			pendingHealth.erase(a_refId);
		} else {
			if (pendingHealth.size() >= MAX_PENDING_HEALTH && !pendingHealth.contains(a_refId)) {
				pendingHealth.clear();  // a flood of reports for actors we never load: start over rather than grow
			}
			pendingHealth[a_refId] = a_health;
		}
	}

	void ApplyRemoteDamage(std::uint32_t a_refId, float a_damage, std::uint32_t a_seq, std::uint32_t a_from, Protocol::BlowBy a_byKind, std::uint32_t a_by)
	{
		if (!(a_damage > 0.0f && a_damage <= 1.0f)) {
			return;
		}
		TakeDamage(a_refId, a_damage, Clock::now(), false, a_seq, a_from, FactsOf(a_refId), a_byKind, a_by);
	}

	void OnDamageAnswer(const Protocol::DamageAnswer& a_answer)
	{
		// Taken off by the game that ran it: an NPC our hit took over since has that hit in its old runner's word.
		if (a_answer.why == Protocol::DamageAnswer::Why::kApplied) {
			handOverWords.Applied(a_answer.refId, a_answer.health, Clock::now());
		}
		CopyWatch::Answered(a_answer.refId, a_answer.seq, a_answer.playerId, a_answer.why);
	}

	void BeforeOwners(const std::vector<Protocol::ActorOwner>& a_owners)
	{
		const auto local = NpcSync::LocalPlayer();
		if (local == 0) {
			return;
		}
		const auto now = Clock::now();
		handOverWords.Expire(now);
		for (const auto& owner : a_owners) {
			if (Protocol::IsSpawnRef(owner.refId) || !IsShareableRef(owner.refId)) {
				continue;
			}
			const auto was = NpcSync::Owner(owner.refId);
			if (was == owner.playerId) {
				continue;
			}
			if (was == local && owner.playerId != 0) {
				// Ours until now, another game's hit took it over: what it lost here since our last report goes at once. The
				// server sends it to the new runner alone (TakeoverWord), whose game takes off what its copy didn't have.
				if (auto packet = LastWord(owner.refId, std::format("player {}'s hit took it over", owner.playerId).c_str())) {
					Queue(std::move(*packet));
				}
			} else if (owner.playerId == local && was != 0) {
				// Ours from now, taken over from player `was`'s game: its last word on it is taken (TakeOldRunnersWord) against
				// our health now and our hits it never took off (on their way: CopyWatch). A throw's blow of ours that came
				// after our hit's claim went out never reached that game: then its last report here is the base, if higher.
				const auto actor = LoadedActor(owner.refId);
				const auto health = actor && !actor->IsDead(false) && !dead.Contains(owner.refId) ? HealthFractionOf(actor) : std::nullopt;
				const float maximum = actor ? MaximumOf(actor) : 0.0f;
				if (health && maximum > 0.0f) {
					const auto heard = CopyWatch::WordBeforeLateBlow(owner.refId);
					handOverWords.TookOver(owner.refId, was, *health, CopyWatch::OnWay(owner.refId) / maximum, now,
						heard ? std::optional<float>{ *heard / maximum } : std::nullopt);
				}
			} else {
				handOverWords.Forget(owner.refId);
			}
		}
	}

	std::vector<std::vector<std::uint8_t>> LastWords(const std::vector<std::uint32_t>& a_ids)
	{
		std::vector<std::vector<std::uint8_t>> out;
		for (const auto id : a_ids) {
			handOverWords.Forget(id);
			if (auto packet = LastWord(id, "our game lets it go")) {
				out.push_back(std::move(*packet));
			}
		}
		return out;
	}

	bool MayClaim(std::uint32_t a_refId, bool a_essential)
	{
		return dead.MayClaim(a_refId, Clock::now(), a_essential);
	}

	bool HealthWithoutEnd(RE::Actor* a_actor)
	{
		const auto info = HealthInfo();
		return a_actor && info && !std::isfinite(static_cast<RE::ActorValueOwner&>(*a_actor).GetPermanentActorValue(*info));
	}

	bool IsEssential(RE::Actor* a_actor)
	{
		const auto npc = a_actor->GetNPC();
		if ((npc && npc->IsEssential()) || a_actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kEssential)) {
			return true;
		}
		// A quest's alias that holds it can make it essential (a companion's).
		const auto aliases = a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
		if (!aliases) {
			return false;
		}
		const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
		return std::ranges::any_of(aliases->aliasArray, [](const RE::BGSRefAliasInstanceData& a_entry) { return a_entry.alias && a_entry.alias->flags.all(RE::BGSBaseAlias::FLAGS::kEssential); });
	}

	namespace
	{
		// ExtraEssentialProtected's override byte (KillNamingNoKiller), and Actor::CalculateEssentialProtected.
		constexpr std::size_t PROTECTED_OVERRIDE = 0x19;

		void CalculateProtection(RE::Actor* a_actor)
		{
			static REL::Relocation<void (*)(RE::Actor*)> calculate{ REL::ID(2229621) };  // Actor::CalculateEssentialProtected +C5B2B0
			calculate(a_actor);
		}

		// Protections lifted for a kill and not yet put back: held until the kill lands (CopyKill::Lifts). Main thread only.
		CopyKill::Lifts protectionLifts;

		// The override put back as it was before the lift, and the flags worked out again from it.
		void PutBackProtection(const CopyKill::Lifts::Due& a_due)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_due.id);
			const auto extra = actor ? actor->extraList.get() : nullptr;
			if (!extra) {
				return;
			}
			if (const auto data = extra->GetByType(RE::EXTRA_DATA_TYPE::kEssentialProtected)) {
				reinterpret_cast<std::uint8_t*>(data)[PROTECTED_OVERRIDE] = a_due.before;
			}
			CalculateProtection(actor);
			const auto lifeState = static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState);
			switch (a_due.why) {
			case CopyKill::PutBack::kLanded:
				REX::INFO("WorldSync: {:08X}'s protection put back after its kill landed (life state {})", a_due.id, lifeState);
				break;
			case CopyKill::PutBack::kTimedOut:
				REX::WARN("WorldSync: {:08X}'s protection put back {} s after its last kill, which never landed (life state {})", a_due.id,
					std::chrono::duration_cast<std::chrono::seconds>(CopyKill::LIFT_HOLD).count(), lifeState);
				break;
			case CopyKill::PutBack::kNow:
				REX::INFO("WorldSync: {:08X}'s protection put back before a save, a load or the session's end (life state {})", a_due.id, lifeState);
				break;
			}
		}

		// Each frame: the lifts whose kill has landed (our reference dying or dead), or that waited CopyKill::LIFT_HOLD.
		void PutBackLandedProtections(Clock::time_point a_now)
		{
			if (protectionLifts.Size() == 0) {
				return;
			}
			const auto due = protectionLifts.Take(a_now, [](std::uint32_t a_id) {
				const auto actor = SaveGuard::LookUp<RE::Actor>(a_id);
				if (!actor || actor->IsDeleted()) {
					return CopyKill::Landing::kGone;
				}
				const auto lifeState = static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState);
				return lifeState == SessionDeaths::LIFE_DYING || lifeState == SessionDeaths::LIFE_DEAD ? CopyKill::Landing::kLanded : CopyKill::Landing::kStanding;
			});
			for (const auto& lift : due) {
				PutBackProtection(lift);
			}
		}
	}

	void PutBackHeldForStart()
	{
		StartHolds::PutBackAll();
	}

	void PutBackProtections()
	{
		MainThread::Assert("WorldSync::PutBackProtections");
		for (const auto& lift : protectionLifts.TakeAll()) {
			PutBackProtection(lift);
		}
	}

	bool KillNamingNoKiller(RE::Actor* a_actor, bool a_mayLift)
	{
		// The engine's own override of a reference's protection (ExtraEssentialProtected, extra data 0x17, as a script's
		// SetProtected sets it): its byte +0x19 is 0 (none), 1 (protected) or 2 (not). The kill (Actor::KillImpl, 1.11.240
		// +CA00C0) works the actor's flags out again (CalculateEssentialProtected +C5B2B0, called at +CA0297: the override,
		// else its base's flag, else its aliases') before it asks whether the killer may kill it (CanKillMe +C5B410), so
		// clearing Actor::boolFlags kProtected alone is undone there; the override is what that keeps.
		static REL::Relocation<void (*)(RE::ExtraDataList*, bool)> overrideProtected{ REL::ID(2190654) };  // ExtraDataList::OverrideProtected +292AA0
		if (KillBlasts::Refused(a_actor)) {
			return false;  // the command would crash the game on this one and the hook that mends it is not in (KillBlast.h): it stands here
		}
		const auto                                                 extra = a_actor->extraList.get();
		const bool lift = a_mayLift && extra && CopyKill::LiftsProtection(a_actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kProtected), IsEssential(a_actor));
		const auto id = a_actor->GetFormID();
		if (lift) {
			// Held until the kill lands, then put back as it was (PutBackLandedProtections): a reference's override is kept in
			// the save, and one brought back to life later (a death undone, a quest's resurrect) is protected as before. Not
			// sooner: the console's kill reaches Actor::KillImpl through the task queue, emptied after the console's walk, and
			// a put-back before it left the copy protected for the kill, every try (CopyKill::Lifts says where). A kill tried
			// again while the lift waits keeps the first value read. The command stays the console's: its death path, with
			// the blast KillBlasts mends, is the one the rest of the mod is built on.
			std::uint8_t current = 0;  // none
			if (const auto data = extra->GetByType(RE::EXTRA_DATA_TYPE::kEssentialProtected)) {
				current = reinterpret_cast<const std::uint8_t*>(data)[PROTECTED_OVERRIDE];
			}
			protectionLifts.Lift(id, current, Clock::now());
			overrideProtected(extra, false);
		}
		OurActs::Note(id, OurActs::By::kWorldSync, OurActs::Act::kKilled);
		ConsoleQueue::Run(std::format("{:08X}.kill", id));
		NpcSync::CountCommands(1);
		return lift;
	}

	bool ToldDead(std::uint32_t a_refId)
	{
		return dead.ToldDead(a_refId);
	}

	void OnActorOwners(const std::vector<Protocol::ActorOwner>& a_owners)
	{
		// Another player's game runs these, so they live there. A persistent NPC (or one of a cell we left
		// lately) is in our memory even where we aren't, and when we host, ours is checked (CheckFoundDead).
		const auto local = NpcSync::LocalPlayer();
		for (const auto& owner : a_owners) {
			// Our player's hits while nobody ran it, real here only: what it lost since goes to the game named now, as damage
			// (not numbered: no answer). Read before our copy is mirrored (NpcSync registers it in its next frame).
			if (owner.playerId != 0 && unrunBlows.Size() != 0) {
				const auto actor = SaveGuard::LookUp<RE::Actor>(NpcSync::LocalRef(owner.refId));
				const auto health = actor && !actor->IsDead(false) && !dead.Contains(actor->GetFormID()) ? HealthFractionOf(actor) : std::nullopt;
				if (const auto drop = unrunBlows.Named(owner.refId, owner.playerId, local, health)) {
					Queue(Protocol::Encode(Protocol::ActorHealth{ .refId = owner.refId, .health = *drop, .seq = 0, .byKind = Protocol::BlowBy::kPlayer }, Protocol::MessageType::kReportDamage));
					++unrunBlowsSent;
					REX::INFO("WorldSync: our player's hits on {:08X} while nobody ran it ({:.3f} of its health) go to player {}, whose game runs it now", owner.refId, *drop, owner.playerId);
				}
			}
			if (owner.playerId != 0 && !loot.Ours(owner.playerId) && IsShareableRef(owner.refId)) {
				toCheck.insert(owner.refId);
			}
			// A game runs one we have dead: it is alive there, so alive for the session (the host's game brought it back
			// with a cell reset, or its death was undone, or what we knew was from another world: the server gives
			// nobody a dead NPC). No longer dead here, whether our copy lives (its death was held: essential here, or
			// not loaded yet) or lies dead (RaiseCopies raises it once that game's states say it lives; meanwhile its hits on
			// our stand-in in the runner's game count all the same: PlayerHits). Before, only a held death was forgotten: a joiner whose
			// copy had died kept the NPC dead, and could neither hurt it nor be hurt by it once the host's game had it
			// back. Not a death our own game reported a moment ago (SessionDeaths::OWNED_CROSSING).
			if (owner.playerId != 0 && IsShareableRef(owner.refId) && dead.OnOwned(owner.refId, Clock::now())) {
				const bool held = reports.Holds(owner.refId);
				reports.Forget(owner.refId);
				killsLanding.Forget(owner.refId);  // no longer dead here: not killed again (LandKill)
				killsLandingFor.erase(owner.refId);
				essentialHeld.erase(owner.refId);
				const auto actor = LoadedActor(owner.refId);
				REX::INFO("WorldSync: {:08X} lives after all (player {} runs it); its death is forgotten here{}", owner.refId, owner.playerId,
					held ? " (it was held)" : actor && DeadHere(actor) ? "; our copy lies dead, and is raised once that game is heard to have it alive (RaiseCopies)" : "");
			}
		}
	}

	void ApplyContainerChange(const Protocol::IndexedContainerChange& a_change)
	{
		MainThread::Assert("WorldSync::ApplyContainerChange");
		// Our player moved something at that container since the frame's report (the move waits in the inbox): it is
		// reported now, so the change, numbered before it, goes in ahead of it (LootSync::TryApply). Two players who take its
		// last item at once: without this, our take was made and not yet ours to put after, and both kept it.
		bool ownThere = false;
		{
			std::scoped_lock l{ inboxLock };
			ownThere = std::ranges::any_of(lootInbox, [&](const Move& a_move) { return a_move.holder == a_change.change.container; });
		}
		ownThere = ownThere || StorageGuard::MovedAt(a_change.change.container);
		if (ownThere) {
			FlushLoot();
		}
		loot.Live(a_change, Clock::now(), engine);
	}

	void ApplyBuiltContents(const Protocol::BuiltContents& a_contents)
	{
		MainThread::Assert("WorldSync::ApplyBuiltContents");
		// As for a change (above): our player's move at our copy since the frame's report goes into the book first.
		const auto copy = WorkshopSync::LiveCopyOf(a_contents.builder, a_contents.refId);
		bool       ownThere = false;
		if (copy != 0) {
			std::scoped_lock l{ inboxLock };
			ownThere = std::ranges::any_of(lootInbox, [&](const Move& a_move) { return a_move.holder == copy; });
		}
		if (ownThere) {
			FlushLoot();
		}
		loot.Contents(a_contents, engine);
	}

	void OnMenuShown(RE::ObjectRefHandle a_container)
	{
		// Only the handle is taken here (off the main thread). The menu may have drawn its list by the time this runs (a
		// frame or so): a take that goes in now shows at once anyway, as a friend's change to a chest our player has open
		// does (the console's removeitem, which the open menu follows).
		MainThread::Post([a_container] {
			const auto ref = a_container.get();
			if (ref && OpenMenus::Open(OpenMenus::Menu::kContainer)) {
				containerOpenOn = ref->GetFormID();  // not raised while looted (RaiseCopies)
			}
			if (!ref || !CanApply()) {
				return;
			}
			engine.inWorld = true;
			loot.Opened(ref->GetFormID(), engine);
			engine.inWorld.reset();
		});
	}

	bool ContainerMenuOn(std::uint32_t a_refId)
	{
		return MenuOn(a_refId);
	}

	void ApplyRemotePickup(const Protocol::RefPickedUp& a_pickup)
	{
		// A live pickup names its picker (the server's id for the sender): taken as live only with their stand-in near the
		// item, by our copy of it if we have one, or by where their game said it lay (RemoteEdits::PickupNear). Otherwise
		// it is taken as a catch-up's (no weapon or armor), as the session's record of it would be at our next load.
		bool live = true;
		if (a_pickup.playerId != 0 && IsShareableRef(a_pickup.refId)) {
			const auto state = RemotePlayers::LastStateOf(a_pickup.playerId);
			const auto picker = state ? std::optional{ RemoteEdits::SpotOf(*state) } : std::nullopt;
			const auto ours = PlaceOf(SaveGuard::LookUp<RE::TESObjectREFR>(a_pickup.refId));
			const auto said = RemoteEdits::SpotOf(a_pickup);
			live = RemoteEdits::PickupNear(picker, ours, said);
			if (!live) {
				if (farPickupLog.Due(Clock::now())) {
					const auto& item = ours ? ours : said;
					REX::INFO("WorldSync: {:08X} pickup by player {} taken as a catch-up's (no weapon or armor): {} ({} such since the last line)", a_pickup.refId,
						a_pickup.playerId,
						!picker ? std::string{ "no state of theirs here" } :
						!item   ? std::string{ "no place for the item" } :
						!RemoteEdits::SameSpace(*picker, *item) ? std::format("they are in another cell or worldspace than {} copy", ours ? "our" : "their game's") :
						          std::format("they are {:.0f} from {} copy", RemoteEdits::Distance(*picker, *item), ours ? "our" : "their game's"),
						farPickupLog.Since());
				}
			}
		}
		OfferPickup(a_pickup.refId, CanApply(), !live);
	}

	void ApplyRemoteRefState(const Protocol::RefState& a_state)
	{
		OfferRefState(a_state, CanApply());
	}

	void Frame(bool a_hosting)
	{
		MainThread::Assert("WorldSync::Frame");
		PutBackLandedProtections(Clock::now());  // first: a kill the last frame's task queue landed
		if (const auto at = Clock::now(); at >= nextRaidsLook) {
			nextRaidsLook = at + RAIDS_EVERY;
			TellRaids();
		}
		Lifts::Frame();
		CopyWatch::Frame();
		std::vector<std::uint32_t> newDeaths;
		std::vector<std::pair<std::uint32_t, bool>> newLoads;
		std::vector<std::uint32_t>                  newRefLoads;
		Killers                    killers;
		std::vector<std::uint32_t> newDying;
		Killers                    dyingBy;
		std::vector<Hit>           newHits;
		std::vector<std::uint32_t> newPickups;
		std::vector<std::uint32_t> newHarvests;
		std::vector<StandInHit> newStandInHits;
		std::vector<Activation>    newActivations;
		std::uint32_t              newPress = 0;
		std::vector<Activation>    newNpcDoors;
		std::vector<Move>          newMoves;
		std::vector<Move>          newScripted;
		std::vector<RuntimeDeath>  newRuntimeDeaths;
		std::vector<RuntimeDying>                   newRuntimeDying;
		{
			std::scoped_lock l{ inboxLock };
			newDeaths.swap(deathInbox);
			newRuntimeDeaths.swap(runtimeDeathInbox);
			newRuntimeDying.swap(runtimeDyingInbox);
			newLoads.swap(loadInbox);
			newRefLoads.swap(refLoadInbox);
			killers.swap(killInbox);
			killInbox.clear();
			newDying.swap(dyingInbox);
			dyingBy.swap(dyingKillers);
			newHits.swap(hitInbox);
			newPickups.swap(pickupInbox);
			newHarvests.swap(harvestInbox);
			newStandInHits.swap(standInHits);
			newActivations.swap(activateInbox);
			newPress = std::exchange(pressedInbox, 0);
			newNpcDoors.swap(npcDoorInbox);
			newMoves.swap(lootInbox);
			newScripted.swap(scriptedInbox);
		}

		ReportDeaths(newDeaths, killers);
		ReportFalling(newDying, dyingBy);
		ReportRuntimeFalling(newRuntimeDying);  // before the death events: one with no fall comes in the same frame
		ReportRuntimeDeaths(newRuntimeDeaths);
		// After the deaths: a corpse looted the frame it died goes out dead first.
		ShareScripted(newScripted, newMoves, false);
		ReportWithGear(std::move(newMoves));

		TrackLoads(newLoads);
		CheckFoundDead(a_hosting);
		if (CanApply()) {
			RaiseCopies(Clock::now());
		}

		// Report the health of actors we hit last frame (damage has been applied by now).
		if (const auto info = HealthInfo(); info && !hitLastFrame.empty()) {
			for (const auto id : hitLastFrame) {
				const auto wire = WireId(id);
				const auto actor = wire ? LoadedActor(id) : nullptr;
				if (!actor || actor->IsDead(false)) {
					continue;
				}
				if (dead.Contains(id)) {
					DropHealth(id, "our hit on it");  // the session would drop it too: ours fights a copy alive only here
					continue;
				}
				const auto& values = static_cast<RE::ActorValueOwner&>(*actor);
				const float maximum = values.GetPermanentActorValue(*info);
				// None when the maximum is not a finite number above 0 or the health is no number (ShareHealth).
				if (const auto fraction = Protocol::HealthFraction(values.GetActorValue(*info), maximum)) {
					Queue(Protocol::Encode(Protocol::ActorHealth{ wire, *fraction, 0, 0, maximum }, Protocol::MessageType::kReportHealth));
					healthShare.Sent(wire, *fraction, Clock::now(), maximum);
				}
			}
		}
		hitLastFrame.clear();
		// Friends' damage held for NPCs we run (DamageHold): taken off now if it can be, before their health is shared,
		// so what we share has it.
		RetryHeldDamage(Clock::now());
		// Reported deaths' kills that left our copy standing: killed again (LandKill).
		LandKills(Clock::now());
		// The NPCs we run: what they lost (or got back) since, by anything but our hits.
		if (const auto info = HealthInfo()) {
			ShareHealth(*info, Clock::now());
		}
		// What our hits took off copies of NPCs other games run: theirs to take off (their health comes back shared).
		for (const auto& damage : CopyWatch::TakeDamage()) {
			// Whose blow it was: the game that runs the NPC credits a felling blow to them (ActorHealth::byKind).
			const auto byKind = damage.by.player ? Protocol::BlowBy::kPlayer : damage.by.companion ? Protocol::BlowBy::kCompanion : Protocol::BlowBy::kNpc;
			Queue(Protocol::Encode(Protocol::ActorHealth{ .refId = damage.id, .health = damage.fraction, .seq = damage.seq, .byKind = byKind, .by = !damage.by.player && Protocol::IsActorRef(damage.by.npc) ? damage.by.npc : 0u },
				Protocol::MessageType::kReportDamage));
			++damageReported;
		}
		// Our hits (CopyHealth::Judge): our player's, and on a copy of an NPC another game runs, those of the actors our
		// game runs (our companion, a settler, a raider of ours). Fighting or talking to an NPC another player's game runs
		// brings it over to ours; another actor of ours claims it only with the blow that killed it (CopyHealth::After).
		const auto local = NpcSync::LocalPlayer();
		for (const auto& hit : newHits) {
			// The id the session knows it by (a runtime NPC's spawn id); one not shared is nothing to report.
			const auto wire = WireId(hit.target);
			if (wire == 0) {
				continue;
			}
			const auto owner = NpcSync::Owner(wire);
			// Another actor's hit on an NPC our game runs, or nobody does, is nothing to report: not looked into.
			const bool copy = owner != 0 && local != 0 && owner != local;
			const auto hitter = hit.cause == Protocol::PLAYER_REF_ID ? CopyHealth::Hitter::kOurPlayer :
			                    copy                                 ? CopyHealth::Judge(CopyWatch::CauseOf(hit.cause), local) :
			                                                           CopyHealth::Hitter::kNotOurs;
			const auto target = hitter != CopyHealth::Hitter::kNotOurs ? SaveGuard::LookUp<RE::Actor>(hit.target) : nullptr;
			// Killed: dead here, not just down (DeadHere). A blow of our NPC's that only knocked a copy down (a protected NPC,
			// one essential here) is no kill to make the server believe, and its claim took the NPC over: Scribe Haylen, down
			// in the host's game, was taken over by the joiner's ghoul's blow that took the joiner's copy down too (rig,
			// 2026-12-04). The server keeps one down with its runner anyway (Server.cpp, handleClaims).
			const bool killed = dead.Contains(hit.target) || (target && DeadHere(target));
			const auto after = CopyHealth::After(hitter, owner, local, killed, copy && hitter != CopyHealth::Hitter::kNotOurs && CopyWatch::OwnersToDeal(hit.blow, hit.target, owner, hit.sourceRef));
			// On a copy what the hit took goes as damage (CopyWatch books it: TakeDamage below), not as the copy's health.
			if (after.report && !copy) {
				hitLastFrame.insert(hit.target);
			}
			if (after.claim) {
				NpcSync::OnLocalInteraction(wire);
			}
			// Our player's hit on one nobody runs as we know, that it lived through: booked, so it reaches whichever game the
			// server names its runner (its claim may lose to an offer there: UnrunBlows).
			if (owner == 0 && hitter == CopyHealth::Hitter::kOurPlayer && target && !killed) {
				if (const auto health = HealthFractionOf(target)) {
					const float maximum = MaximumOf(target);
					unrunBlows.OurHit(wire, *health, maximum > 0.0f ? hit.damage / maximum : 0.0f, Clock::now());
				}
			}
		}
		unrunBlows.Expire(Clock::now());
		if (newPress != 0) {
			Dialogue::OnActivated(newPress);
		}
		for (const auto& activation : newActivations) {
			NpcSync::OnLocalInteraction(activation.ref);
			NpcSync::OnActivated(activation.ref);
			Traps::OnPlayerActivated(activation.ref);  // a mine gone a moment later was picked up
			// A button, switch or lever: the others press it too, so what it drives happens in their games. Not a trap: its
			// state is shared (Traps), and a press replayed by our stand-in would disarm theirs and give their player the XP.
			const auto base = RE::TESForm::GetFormByID(activation.base);
			// A lift's button says which floor its lift goes to, and so does a lift's outer door, the only door that goes this way.
			const auto ref = base && (base->Is(RE::ENUM_FORM_ID::kACTI) || base->Is(RE::ENUM_FORM_ID::kDOOR)) ? SaveGuard::LookUp<RE::TESObjectREFR>(activation.ref) : nullptr;
			const auto floor = ref ? Lifts::OurPress(*ref) : Protocol::LiftFloor::kNone;
			if (base && (base->Is(RE::ENUM_FORM_ID::kACTI) ? !Traps::IsTrap(ref) : floor != Protocol::LiftFloor::kNone)) {
				Queue(Protocol::Encode(Protocol::Activation{ .refId = activation.ref, .floor = floor }, Protocol::MessageType::kReportActivation));
				++activationsSent;
			}
		}
		for (const auto& hit : newStandInHits) {
			// One made at runtime hits under the spawn id our game shares it as: only our own (a copy of a friend's
			// hits in its owner's game; one not shared is in no other game).
			const bool ownSpawn = !hit.byPlayer && !IsShareableRef(hit.attacker);
			const auto attacker = hit.byPlayer || !ownSpawn ? hit.attacker : Spawns::OwnIdOf(hit.attacker);
			if (!hit.byPlayer && attacker == 0) {
				continue;
			}
			// Only the blows of an NPC our game runs: one another game runs, or nobody does, hurts them in their own game
			// with their copy of it (PlayerHits::Forward; specs/tla/NpcAttack.tla). Passed on, they took it twice.
			if (!PlayerHits::Forward(hit.byPlayer, ownSpawn, NpcSync::Owner(attacker), NpcSync::LocalPlayer())) {
				++standInHitsNotOurs;
				continue;
			}
			// An explosion that goes off in their game too, and the fire a throw leaves there, hurt them there
			// (CopyHealth::PassedToStandIn).
			auto          blow = hit.blow;
			std::uint32_t keptBlast = 0;  // the explosion, known to have gone off here alone (Protocol::PlayerHit::blast)
			if (blow.explosion) {
				const auto standIn = SaveGuard::LookUp<RE::TESObjectREFR>(hit.actor);
				const auto seen = standIn ? WeaponFire::BlastAt(standIn, hit.sourceRef) : std::nullopt;
				blow.blastThere = seen && RemoteEdits::DealtThere(*seen);
				keptBlast = RemoteEdits::KeptAlone(seen, hit.sourceRef) ? hit.sourceRef : 0;
			}
			if (!CopyHealth::PassedToStandIn(blow)) {
				++standInBlowsThere;
				continue;
			}
			if (const auto playerId = RemotePlayers::PlayerIdFor(hit.actor)) {
				// Their game has sent nothing past STALE_AFTER and the stand-in is kept frozen through it (StandInSilence): the hit
				// is not passed on, as their game takes none while paused (Session's ApplyDamageToPlayer). Passed on, every blow of
				// the silence reached them at once as their game came back.
				if (RemotePlayers::Silent(playerId)) {
					++standInHitsSilent;
					continue;
				}
				// Our own hit on their stand-in comes to the hit event before the shooter's difficulty multipliers (the
				// ones group difficulty divides, GroupHits): sent as it is, friendly fire is as the game makes it
				// whatever the rule (seen on the rig, 2026-11-10: a back-multiplier here made it three times stronger).
				Protocol::PlayerHit out{ playerId, hit.damage, hit.byPlayer, attacker };
				out.kind = hit.kind;
				out.weapon = hit.weapon;
				out.explosion = hit.explosionBase;
				out.rawDamage = hit.rawDamage;
				out.attack = hit.attack;
				out.flags = hit.flags;
				out.blast = hit.kind == Protocol::HitKind::kExplosion ? keptBlast : 0;
				Queue(Protocol::Encode(out, Protocol::MessageType::kPlayerHit));
			}
		}

		const auto now = Clock::now();
		MatchPickups(now, newActivations, newPickups);
		for (const auto id : newHarvests) {
			if (lootRule.PerPlayerLoot()) {
				continue;  // per-player loot (the session's rule): the plant stays unpicked in friends' worlds
			}
			Queue(PickupReport(id, PlaceOf(SaveGuard::LookUp<RE::TESObjectREFR>(id))));  // a plant stays where it grows
			++harvestsSent;
		}
		WatchNpcDoors(now, newNpcDoors);
		for (const auto& state : refusedStates.Due(now)) {
			OfferRefState(state, CanApply(), true);  // a friend's door refused as it came: their stand-in may be near now
		}
		WatchRefStates(now, newActivations);
		LookAtLairControls(now);
		LookAtScriptDoors(now, a_hosting);
		// Container changes that came before one we still lack, with nothing arriving for a while: the
		// server is asked again (the answer to the last request may have been refused, or never come), and
		// after asking long enough the gap is skipped (ContainerLedger::Ledger::Skip).
		const auto& numbers = loot.Numbers().Numbers();
		const auto  skippedBefore = numbers.Stats().skipped;
		const auto  nextBefore = numbers.Next();
		if (const auto request = loot.Due(now, engine)) {
			if (Story::InOpening()) {
				loot.Unasked();  // never sent from the opening (Session::SendWorldEvents): no world state answers it
			} else {
				Queue(Protocol::Encode(*request));
				// Our world hasn't changed, so the server keeps our storage listings fresh and nothing is settled again (a gap request).
				REX::INFO("WorldSync: still missing container change #{} ({} waiting); asking again", request->containerFrom, numbers.Waiting());
			}
		}
		if (const auto skipped = numbers.Stats().skipped - skippedBefore) {
			REX::WARN("WorldSync: gave up on container changes #{} to #{} after asking {} times; the {} after them went in ({} still waiting)", nextBefore,
				nextBefore + skipped - 1, ContainerLedger::Ledger::SKIP_AFTER, numbers.Next() - nextBefore - skipped, numbers.Waiting());
		}
		WarnIfLootFull();
		// Remote changes waiting for their reference: tried as it loads; all of them when the player comes out
		// of a loading screen (or the opening) or into another cell; otherwise a few at a time, slowly.
		const bool inWorld = CanApply();
		std::uint32_t cell = 0;
		if (inWorld) {
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto parent = player ? player->GetParentCell() : nullptr;
			cell = parent ? parent->GetFormID() : 0;
		}
		// A gate just loaded, or just come back to after a loading screen, runs its OnLoad first (SharedGates::Settled).
		if (inWorld && !wasApplying) {
			applyingSince = now;
		}
		wasApplying = inWorld;
		std::erase_if(gateLoads, [&](const auto& a_entry) { return now - a_entry.second > SharedGates::LOAD_SETTLE; });
		std::erase_if(ambushLoads, [&](const auto& a_entry) { return now - a_entry.second > AmbushShare::LOAD_SETTLE; });
		for (const auto id : newRefLoads) {
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(id);
			const auto base = ref ? ref->GetObjectReference() : nullptr;
			if (base && base->Is(RE::ENUM_FORM_ID::kACTI)) {
				gateLoads[id] = now;
				if (IsLairControl(ref)) {
					lairControls.insert(id);
				}
			} else if (base && base->Is(RE::ENUM_FORM_ID::kFURN)) {
				if (IsAmbush(ref)) {
					ambushLoads[id] = now;
				}
			} else if (base && (base->Is(RE::ENUM_FORM_ID::kDOOR) || (BlockerShare::IsBlockerBase(base->GetFormID()) && IsBlocker(ref) && !ref->IsDisabled()))) {
				// Read while it stays loaded (PollDoor), from DoorShare::LOAD_SETTLE on. Loaded again (its cell came back, a
				// reset relocked it), it is where it stands once more: the poll's look at it starts afresh.
				loadedDoors.insert_or_assign(id, now);
				if (const auto it = watched.find(id); it != watched.end() && it->second.quiet && !DoorShare::KeptWhenGone(it->second.held)) {
					watched.erase(it);
				}
			}
		}
		if (!spawnHealths.Empty() && now >= nextSpawnHealthTry) {
			nextSpawnHealthTry = now + SPAWN_HEALTH_RETRY;
			spawnHealthsLate += static_cast<std::uint32_t>(spawnHealths.Retry(now, [](std::uint32_t a_id) { return Spawns::Expects(a_id); }, [&](std::uint32_t a_id, float a_fraction) {
				const auto local = Spawns::LocalOf(a_id);
				return local != 0 && TrySetHealth(local, a_fraction, inWorld);
			}));
		}
		const bool anyWaiting = !reports.Empty() || !pendingHealth.empty() || !loot.Waiting().empty() || !pendingPickups.empty() || !pendingRefStates.empty() || Destructibles::AnyWaiting() ||
		                       MovedObjects::AnyWaiting();
		const auto started = Clock::now();
		const auto plan = retrySchedule.Frame(now, inWorld, cell, std::move(newRefLoads), anyWaiting, [] { return WaitingIds(); });
		for (const auto id : plan.loaded) {
			loadApplied += static_cast<std::uint32_t>(ApplyWaiting(id, true));
		}
		for (const auto id : plan.others) {
			ApplyWaiting(id, true);
		}
		if (inWorld) {
			LookAtStartHolds(now);
			LookAtWentBack(now);
		}
		if (inWorld && anyWaiting) {
			retryUs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count();
			retryUsMax = (std::max)(retryUsMax, retryUs);
		}
		AgeLoot(now, inWorld);
		// A copy of a container another player built that our game made again (a rejoin, a load, its cell loaded again) holds
		// none of the session's loot in its piece until shown it, nor one that was away as a change came (LootSync's ShowCopies).
		if (inWorld && now - copiesShownAt >= COPIES_SHOWN) {
			copiesShownAt = now;
			if (const auto brought = loot.ShowCopies(engine)) {
				REX::INFO("WorldSync: {} copies of containers other players built shown what the session put in them (made again, or away as it changed)", brought);
			}
		}
	}

	void ReportBenchMove(std::uint32_t a_bench, std::uint32_t a_item, std::int32_t a_count)
	{
		if (a_bench == 0 || a_item == 0 || a_count == 0 || a_count > Protocol::MAX_ITEM_COUNT || a_count < -Protocol::MAX_ITEM_COUNT) {
			return;
		}
		std::scoped_lock l{ inboxLock };
		lootInbox.push_back(Move{ a_bench, a_item, a_count });
	}

	void OwnPieceScrapped(std::uint32_t a_piece, std::uint32_t a_bench)
	{
		MainThread::Assert("WorldSync::OwnPieceScrapped");
		loot.Scrapped(a_piece, a_bench);
	}

	OwnContainerWork::OwnContainerWork() { ++ownContainerWork; }
	OwnContainerWork::~OwnContainerWork() { --ownContainerWork; }

	bool CopyGoing(std::uint32_t a_local)
	{
		MainThread::Assert("WorldSync::CopyGoing");
		Gifts::ContainerGoing(a_local);  // our copies of the gifts in it leave it first: none comes to our player as theirs
		const auto going = loot.CopyGoing(a_local, engine);
		if (going.taken != 0) {
			REX::INFO("WorldSync: copy {:08X} goes: {} stacks of the session's loot in it stay its builder's", a_local, going.taken);
		}
		if (!going.known) {
			REX::WARN("WorldSync: copy {:08X} goes, and what in it is our player's can't be known (the save's record of built containers didn't read): it goes with what it holds", a_local);
		}
		return going.known;
	}

	namespace
	{
		// A move of ours at a container a player built that the session never numbered, undone (LootSync's BuiltRefused).
		void BuiltUndo(const Protocol::ContainerChange& a_move, std::string_view a_why)
		{
			if (loot.BuiltRefused(a_move, engine)) {
				REX::INFO("WorldSync: our move at built container {:08X} ({} of {:08X}, builder {:08X}) {}: undone", a_move.container, a_move.count, a_move.item, a_move.builder, a_why);
			}
		}
	}

	void OnBuiltRefused(const Protocol::StorageRefusal& a_refusal)
	{
		MainThread::Assert("WorldSync::OnBuiltRefused");
		const Protocol::ContainerChange move{ a_refusal.container, a_refusal.item, a_refusal.count, a_refusal.builder };
		BuiltUndo(move, "was refused");
	}

	void Unsent(std::span<const std::uint8_t> a_packet)
	{
		if (Protocol::PeekType(a_packet) != Protocol::MessageType::kReportContainer) {
			return;
		}
		if (const auto change = Protocol::DecodeContainerChange(a_packet); change && Protocol::IsBuiltHolder(*change)) {
			MainThread::Assert("WorldSync::Unsent");
			BuiltUndo(*change, "couldn't be sent (the session can't name its item)");
		}
	}

	void Sent(std::span<const std::uint8_t> a_packet)
	{
		if (Protocol::PeekType(a_packet) != Protocol::MessageType::kReportContainer) {
			return;
		}
		if (const auto change = Protocol::DecodeContainerChange(a_packet)) {
			MainThread::Assert("WorldSync::Sent");
			loot.Sent(*change);
		}
	}

	void AllSent()
	{
		MainThread::Assert("WorldSync::AllSent");
		loot.AllSent();
	}

	bool MovedSince(std::uint32_t a_container)
	{
		if (StorageGuard::MovedAt(a_container)) {
			return true;
		}
		std::scoped_lock l{ inboxLock };
		return std::ranges::any_of(lootInbox, [&](const Move& a_move) { return a_move.holder == a_container; });
	}

	void FlushLoot()
	{
		MainThread::Assert("WorldSync::FlushLoot");
		std::vector<std::uint32_t> deaths;
		Killers                    killers;
		std::vector<Move>          moves;
		std::vector<Move>          scripted;
		std::vector<RuntimeDeath>  runtimeDeaths;
		{
			std::scoped_lock l{ inboxLock };
			deaths.swap(deathInbox);
			killers.swap(killInbox);
			moves.swap(lootInbox);
			scripted.swap(scriptedInbox);
			runtimeDeaths.swap(runtimeDeathInbox);
		}
		// The deaths first, as in a frame: a corpse looted in the last moments goes out dead, so the others
		// put its loot in (after a load Reset would forget the death, and they would hold the loot as a
		// living NPC's until they gave up on it).
		ReportDeaths(deaths, killers);
		ReportRuntimeDeaths(runtimeDeaths);
		ShareScripted(scripted, moves, true);
		ReportWithGear(std::move(moves));
	}

	std::uint32_t TakePlayerKills()
	{
		return playerKills.exchange(0);
	}

	void NoteKillXp(float a_xp)
	{
		++playerKills;
		if (a_xp > 0.0f) {
			const std::scoped_lock l{ killXpLock };
			killXp += a_xp;
		}
	}

	float TakeKillXp()
	{
		const std::scoped_lock l{ killXpLock };
		return std::exchange(killXp, 0.0f);
	}

	void NoteKillMove(std::uint32_t a_local, std::uint32_t a_playerId, bool a_theirKill)
	{
		friendsBlows.KillMove(a_local, a_playerId, Clock::now(), a_theirKill);
	}

	bool RaidTold(std::uint32_t a_bench)
	{
		return raidsTold && std::ranges::any_of(*raidsTold, [&](const Protocol::SettlementRaid& a_raid) { return a_raid.bench == a_bench && !a_raid.over; });
	}

	void Say(std::vector<std::uint8_t> a_packet)
	{
		Queue(std::move(a_packet));
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		std::scoped_lock l{ outgoingLock };
		return std::exchange(outgoing, {});
	}

	bool TakeStoryBodyLeft()
	{
		return std::exchange(storyBodyLeft, false);
	}

	void Reset(bool a_loaded)
	{
		Lifts::Reset();
		EventTap::OnSessionEnd();  // the sinks on the sources are listed again in the next session
		// No lift waits past the session (KillNamingNoKiller). After a load (its thread) none is left: Session put them back
		// before it, in the world they name.
		if (MainThread::IsMain()) {
			PutBackProtections();
			PutBackHeldForStart();
		} else {
			StartHolds::Forget();
			(void)protectionLifts.TakeAll();
		}
		if (dead.Size() != 0) {
			deadBefore = dead.All();
		}
		storyBodyLeft = false;
		dead.Reset(Clock::now());
		raises.Clear();
		standUps.Clear();
		raisesHeldLogged.clear();
		nextRaiseLook = {};
		reports.Clear();
		killsLanding.Clear();
		killsLandingFor.clear();
		storyKillsLogged.clear();
		protectedKept.clear();
		essentialHeld.clear();
		switchOnTried.clear();
		waitForStartLogged.clear();
		startHolds.Clear();
		heardHealth.clear();
		pendingHealth.clear();
		friendsBlows.Clear();
		ownersLastWord.clear();
		spawnFalls.Clear();
		spawnHealths.Clear();
		nextSpawnHealthTry = {};
		pendingPickups.clear();
		catchUpPickups.clear();
		pickupUnplacedSince.clear();
		pickedUpKnown.clear();
		hitLastFrame.clear();
		healthShare.Clear();
		unrunBlows.Clear();
		handOverWords.Clear();
		recentActivations.clear();
		if (a_loaded) {
			tellGate.Loaded(Clock::now());
		}
		if (a_loaded || tellGate.Lost(Clock::now())) {
			watched.clear();
			refBook.Clear();
		}
		pendingRefStates.clear();
		wentBackLocks.Clear();
		nextWentBackLook = {};
		refusedStates.Clear();
		opensShared.clear();
		opensUnlogged.clear();
		gates.clear();
		gateScripts.clear();
		gatesApplied.Clear();
		lairBook.Clear();  // lairControls is kept, as loadedDoors is
		nextLairLook = {};
		scriptDoors.Clear();
		flight.Clear();
		for (auto& door : storyDoors) {
			door.Clear();
		}
		scriptDoorsReported = false;
		powerLift.Clear();
		for (auto& elevator : elevators) {
			elevator.Clear();
		}
		nextDoorLook = {};
		nextDoorPoll = {};  // loadedDoors is kept: the doors still loaded fire no new load event, and the rest are dropped when read
		doorSweep.clear();
		doorSweepAt = 0;
		unmatchedPickups.clear();
		// What is loaded is kept (a save's actors can load before the game says the save has loaded), and
		// all of it is checked again when we host: what we knew to be dead is forgotten.
		falling.Clear();
		checkAllLoaded = true;
		CopyWatch::Reset();
		std::scoped_lock l{ inboxLock };
		pickupInbox.clear();
		harvestInbox.clear();
		standInHits.clear();
		activateInbox.clear();
		pressedInbox = 0;
		npcDoorInbox.clear();
		deathInbox.clear();
		killInbox.clear();
		dyingInbox.clear();
		dyingKillers.clear();
		runtimeDeathInbox.clear();
		runtimeDyingInbox.clear();
		hitInbox.clear();
		lootInbox.clear();
		scriptedInbox.clear();
		scriptedMoves.Clear();
		std::scoped_lock o{ outgoingLock };
		outgoing.clear();
		raidsTold.reset();
	}

	std::pair<std::vector<std::uint8_t>, std::uint32_t> SaveResyncPoint()
	{
		const auto point = loot.Point();
		// With no session, still written while our copies of built containers hold the session's loot (BuiltHolders::Book):
		// a save made after a session keeps them, and their share must be known when they go.
		if (point.sessionId == 0 && loot.Built().Empty()) {
			return {};
		}
		// Version 1 while nothing in it needs 2 (ResyncRecord.h): a save from this build still loads in one from before.
		const auto waiting = GearRecord::Split(loot.Waiting(), nullptr);  // (weapons and armor: Storage::SaveGear)
		const auto version = ResyncRecord::VersionFor(waiting, loot.Built());
		return { ResyncRecord::Encode(point, waiting, loot.Built(), version), version };
	}

	void ResyncPointUnread()
	{
		RevertResyncPoint();
		loot.BuiltUnsure();  // our copies of built containers may hold the session's loot: none of it is our player's
	}

	void LoadResyncPoint(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs)
	{
		RevertResyncPoint();
		auto record = ResyncRecord::Decode(a_version, a_bytes);
		if (!record) {
			REX::WARN("WorldSync: ignoring an unreadable session record (version {}, {} bytes)", a_version, a_bytes.size());
			ResyncPointUnread();
			return;
		}
		if (!record->bookRead) {
			REX::WARN("WorldSync: the session record's book of built containers doesn't read; copies of them show what the session puts in from now on, and give nothing to our player as they go");
		}
		if (const auto gone = ResyncRecord::ToOurs(*record, a_toOurs); gone != 0) {
			REX::INFO("WorldSync: {} entries of the session record name a mod that is gone; left out", gone);
		}
		const auto waiting = record->waiting.size();
		const auto pieces = record->book.Pieces();
		loot.LoadRecord(record->session, record->next, std::move(record->waiting), std::move(record->book));
		REX::INFO("WorldSync: save has session {:016X} container changes up to #{} ({} waiting, {} built containers in the book, version {})", record->session, record->next, waiting,
			pieces, a_version);
	}

	void RevertResyncPoint()
	{
		loot.LoadRecord(0, 0, {});
	}

	std::vector<std::uint8_t> SaveShares()
	{
		return loot.Point().sessionId != 0 ? ShareRecord::Encode(loot.SharesWaiting()) : std::vector<std::uint8_t>{};
	}

	void LoadShares(std::span<const std::uint8_t> a_bytes)
	{
		auto waiting = ShareRecord::Decode(a_bytes);
		if (!waiting) {
			REX::WARN("WorldSync: ignoring an unreadable record of our player's shares ({} bytes)", a_bytes.size());
			return;
		}
		REX::INFO("WorldSync: {} of our player's own shares wait in the save for their containers", waiting->size());
		loot.LoadShares(std::move(*waiting));
	}

	void RevertShares()
	{
		loot.LoadShares({});
	}

	void AddWaiting(std::uint64_t a_session, const std::vector<LootSync::Pending>& a_waiting)
	{
		loot.AddWaiting(a_session, a_waiting);
	}

	std::string Describe()
	{
		using LootScope::Scope;
		const auto  kept = [](Scope a_scope) { return loot.KeptSent(a_scope) + loot.KeptApplied(a_scope); };
		const auto& receiver = loot.Numbers();
		const auto& numbers = receiver.Numbers();
		const auto& counts = numbers.Stats();
		const auto& stats = loot.Stats();
		// personal= means what it did in 0.8.5: other players' personal items left alone (pickups and loot).
		// The player's own moves kept here are personalSent= and, by what held the item, holderDropped=.
		const auto  holderDropped = loot.KeptSent(Scope::kPerPlayer) + loot.KeptSent(Scope::kVendor) + loot.KeptSent(Scope::kNotYetDead) + loot.KeptSent(Scope::kUnsupported);
		return std::format("dead={} pending={} reported={} applied={} containerNext={} gap={} gaps={} rerequests={} rewound={} dupChanges={} pendingLoot={} pendingDropped={} pendingFull={} lootSent={} weaponArmor={} vendor={} barter={} perPlayer={} notYetDead={} unsupported={} holderDropped={} pendingPickups={} catchUpGearKept={} pickupsFar={} watched={} linked={} acts={}/{}/{} states={}/{} locksRefused={} corpses={} pendingDoors={} personal={} personalSent={} ownSkipped={} dupRisk={} offThread={} foundDead={} ownStoryDead={} leftToEvent={} loadedActors={} flora={}/{} emptied={}/{}/{} emptiedKept={}",
			dead.Size(), reports.Size(), reported, applied, numbers.Next(), numbers.Waiting(), counts.gaps, counts.asked, counts.rewinds, counts.duplicates, loot.Waiting().size(), stats.pendingDropped, stats.pendingFull, stats.sent, kept(Scope::kWeaponArmor), kept(Scope::kVendor), barterMoves.load(),
			kept(Scope::kPerPlayer), kept(Scope::kNotYetDead), kept(Scope::kUnsupported), holderDropped, pendingPickups.size(), catchUpGearKept, farPickupLog.Count(), watched.size(), linkedWatched, activationsSent, activationsApplied, activationsRefused, refStatesApplied, refStatesRefused, friendsLocksRefused, corpsesMoved, pendingRefStates.size(),
			personalSkipped + loot.KeptApplied(Scope::kPersonal), loot.KeptSent(Scope::kPersonal), receiver.OwnSkipped(), receiver.DupRisk(), MainThread::OffThread(), foundDead, ownStoryDead, leftToEvent, loadedActors.size(), harvestsSent, harvestsApplied, stats.emptiedSent, stats.emptiedApplied, stats.emptiedStacks, stats.emptiedKept) +
		       std::format(" storyKillKept={} switchedOnToKill={} killsWaitingForStart={} heldForStart={}/{}/{} loadApplied={} retryUs={}/{} revived={} corrected={} killsRetried={} killsAgain={}/{}/{} protectedKills={}/{} settled={} strayChanges={} gapsSkipped={}/{} downNotDead={} essentialHolds={} healthShared={}/{} healthDropped={} damage={}/{}/{} damageHeld={}/{}/{}/{} damageAnswered={}/{}/{} scriptDoors={}/{}/{}/{} gates={}/{}/{}/{} npcDoors={}", storyKillsKept, switchedOnToKill, killsWaitingForStart, startHolds.Size(), startHoldsMade, startHoldsStarted, loadApplied, retryUs, retryUsMax,
			   dead.Revived(), dead.Corrected(), killsRetried, killsAgain, killsGivenUp, killGhostWaits, protectionsLifted, protectionsKept, dead.Settled(Clock::now()), counts.strays, counts.skips, counts.skipped, downNotDead, essentialHolds, healthShare.Shared(), healthShare.Firsts(), healthDropped, damageReported, damageApplied, damageIgnored,
			   heldDamage.Size(), damageLate, heldDamage.Expired(), damageDropped, damageAnswered, damageRefusedHere, damageAnsweredInPause, scriptDoorsSent, scriptDoorsSet, scriptDoorsGaveUp,
			   scriptDoors.PendingCount(), gatesSet, gateReportsHeld, gatePressesLeft, gatesApplied.Size(), npcDoorsWatched) +
		       std::format(" polledDoors={}/{} doorsFound={}/{} reportsHeld={} reportsPaced={} unlocksKept={} pressesUnsaid={} wentBackLocks={}/{} doorPollUs={}/{} doorBudgetHits={}", doorsPolled, loadedDoors.size(), doorsFound, doorWalk.Passes(), reportsHeld, reportsPaced, unlocksKept, pressesUnsaid, wentBackLocked, wentBackLocks.Size(), doorPollUs, doorPollUsMax, doorBudgetHits) +
		       std::format(" deathsNotTaken={} copiesRaised={}/{}/{} raisesHeld={}/{} ashRaised={} healthRestored={}", dead.NotTaken(), raises.Raised(), raises.GaveUp(), raisesLeft, raises.HeldUnheard(), raises.HeldInMenu(), ashRaised, healthRestored) +
		       std::format(" friendsKills={} refusedDoors={}/{}/{}", friendsKills, refusedStates.Size(), refStatesRetaken, refusedStates.Expired()) +
		       std::format(" ambush={}/{}/{}/{}/{}", ambushOpensSent, ambushClosesSent, ambushOpened, ambushReset, ambushRefused) +
		       std::format(" lairDoors={}/{}/{}/{}", lairControls.size(), lairSaid, lairAsked, lairOpened) +
		       std::format(" npcBlowsOnUs={}/{:.1f} puppetHitsOnUs={} puppetHits={} standInBlowsThere={} standInHitsNotOurs={} standInHitsSilent={} unrunBlows={}/{} rests={}/{} openApplied={} fromAfar={}", npcBlowsOnUs.load(), static_cast<float>(npcBlowDamageOnUs.load()) / 10.0f, hitsOnUsByPuppets.load(), hitsByPuppets.load(), standInBlowsThere, standInHitsNotOurs, standInHitsSilent, unrunBlows.Booked(), unrunBlowsSent, restsReported, restsApplied, stats.openApplied,
			   stats.fromAfar) +
		       std::format(" spawnHealths={}/{} copyDeathsLeft={} stashKept={}", spawnHealths.Size(), spawnHealthsLate, copyDeathsLeft, stats.stashKept) +
		       std::format(" lastWords={} oldRunnerWords={}/{}/{}/{}", lastWordsSent, handOverWords.TookOvers(), handOverWords.LateBlows(), handOverWords.Lowered(), wordsNotTakenLog.Count()) +
		       std::format(" built={}/{}/{}/{}/{}/{}/{}/{}/{}/{}/{} builtBook={}/{} builtCaughtUp={} reordered={}/{}/{}/{}/{} machines=sent:{},held:{},told:{},short:{},full:{} companionTakes={}/{} npcTakes={} builtLate={}", stats.builtSent, stats.builtApplied, stats.builtShown, stats.builtOurs, stats.builtGone, stats.builtElsewhere,
			   stats.builtRescued, stats.builtUnknown, stats.builtRefused, stats.builtRefusedOld, stats.builtStale, loot.Built().Pieces(), loot.Built().Copies(), stats.builtCaughtUp, stats.reordered, stats.tookFirst, stats.tookFirstItems, stats.tookFromPut, stats.tookFromPutShort, stats.machineSent, scriptedMoves.Size(),
			   stats.builtContents, stats.machineShort, scriptedInboxFull, stats.companionSent, takenInboxFull, stats.othersTook, stats.builtLate);
	}
}
