#include "game/Spawns.h"
#include "game/ConsoleQueue.h"
#include "game/EffectTasks.h"
#include "trace/Mark.h"

#include "game/CopyKill.h"
#include "game/CopyRevive.h"
#include "game/CopyWatch.h"
#include "game/KilledHere.h"
#include "game/KillMoveSync.h"
#include "game/Dialogue.h"
#include "game/EncounterRunBook.h"
#include "game/EncounterRuns.h"
#include "game/Encounters.h"
#include "game/EngineRefs.h"
#include "game/Equipment.h"
#include "game/FrameLoan.h"
#include "game/FrameKit.h"
#include "game/FrameLoans.h"
#include "game/FrameShare.h"
#include "game/LedCreatures.h"
#include "game/LinkedTargets.h"
#include "game/MadeCompanions.h"
#include "game/NpcNaming.h"
#include "game/NpcPlace.h"
#include "game/NpcSync.h"
#include "game/Official.h"
#include "game/OurActs.h"
#include "game/OpenMenus.h"
#include "game/Papyrus.h"
#include "game/ParkedSuits.h"
#include "game/Perf.h"
#include "game/PlacedScenes.h"
#include "game/Puppets.h"
#include "game/PutAway.h"
#include "game/QuestActors.h"
#include "game/QuestAliasDeaths.h"
#include "game/QuestFilter.h"
#include "game/QuestStartRules.h"
#include "game/QuestSync.h"
#include "game/RadiantSync.h"
#include "game/RefTag.h"
#include "game/RemoteEdits.h"
#include "game/RemotePlayers.h"
#include "game/RollHook.h"
#include "game/Rolls.h"
#include "game/Rides.h"
#include "game/SaveGuard.h"
#include "game/Seats.h"
#include "game/SessionDeaths.h"
#include "game/SettlerSpawns.h"
#include "game/SpawnBook.h"
#include "game/PlannedQuests.h"
#include "game/StoryShare.h"
#include "game/StageRules.h"
#include "game/StoreLinks.h"
#include "game/Story.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"

#include "AttackBook.h"

#include <mutex>

namespace Spawns
{
	namespace
	{
		using Clock = SpawnBook::Clock;

		// Copies placed in one frame at most: a fight's worth arriving at once is placed over a few frames.
		constexpr int           PLACE_PER_FRAME = 2;
		// Looks for one of our own standing where a copy is to go (OwnMadeNpcAt walks the references there), in one frame at
		// most: a wave of 80 heard of at once had all its looks in one frame.
		constexpr int           OURS_LOOKS_PER_FRAME = 4;
		constexpr std::uint32_t LOGGED = 20;  // lines about single spawns (the counters go on)

		SpawnBook::Ours   ours;
		SpawnBook::Theirs theirs;

		// Our copies of friends' spawns, by spawn id: the handle (its id alone may name something else once it is gone).
		// The id and base it was placed under go with it (see HeldCopy): the engine unloads a copy with its cell, its handle
		// stops resolving and the cell keeps its record, which brought it back beside the next copy placed (Refresh).
		struct Placed
		{
			RE::ObjectRefHandle handle;
			Clock::time_point   placedAt{};
			HeldCopy::Ids       ids;
			// A frame's copy: since when where its owner's game has it has read out of our sight (SpawnBook::FrameFacts::outOfView).
			std::optional<Clock::time_point> outOfViewSince;
			// An NPC's copy that lay dead here of a death the session has, when last seen (Frame): a corpse, which is handed to
			// our game where a living copy would be deleted (LeaveCorpse), also once the engine unloaded it with its cell.
			bool corpse = false;
		};
		std::unordered_map<std::uint32_t, Placed> placed;

		// Friends' spawns our game's own creature from the same quest alias stands for (QuestActors.h), by spawn id: ours,
		// paired with theirs (Theirs::Placed names it as our copy, so NpcSync mirrors it and deaths and hits go by the spawn
		// id). Never in placed: never deleted, never kept out of a save. Unpaired, it is our game's alone again.
		std::unordered_map<std::uint32_t, RE::ObjectRefHandle> paired;
		// When each friend's spawn named with an alias was last looked at for ours to pair (once a PAIR_LOOK at most), and
		// whether ours was there (alive in that alias) though not to be paired yet: no copy beside it meanwhile.
		struct PairLook
		{
			Clock::time_point at{};
			bool              oursThere = false;
			std::uint32_t     holder = 0;                       // ours it is held back for
			QuestActors::Held held = QuestActors::Held::kNot;   // ... and why they do not pair yet
			Clock::time_point heldSince{};
			bool              heldSaid = false;                 // once for each spawn (NoteHeld)
		};
		std::unordered_map<std::uint32_t, PairLook> pairLooked;
		std::uint32_t                               heldLogged = 0;
		constexpr auto                              PAIR_LOOK = std::chrono::seconds(1);
		std::uint32_t                               pairs = 0, unpairs = 0, keyedReported = 0, twinsHeld = 0, rollsRestored = 0;
		std::uint32_t                               yields = 0, spotPairs = 0, keyTakenPlain = 0;
		std::unordered_map<std::uint32_t, Protocol::NpcIdentity> pairedOwn;  // by spawn id: ours as our game made it, before pairing
		std::unordered_set<std::uint32_t>           twinsNoted;  // our NPCs held back as twins, each counted once
		// Where our game first saw each of its own runtime NPCs standing (QuestActors::SpotTwin), by its id, with its handle
		// (the id alone could name another NPC later). Pruned of those gone as it fills.
		struct FirstSeen
		{
			RE::ObjectRefHandle handle;
			RemoteEdits::Spot   at;
			bool                atMarker = false;  // at a marker a script places at (QuestActors::IsPlacingMarker)
		};
		constexpr std::size_t                         MAX_FIRST_SEEN = 512;
		std::unordered_map<std::uint32_t, FirstSeen> firstSeen;
		// Our NPCs our game shares that let go of their spawn for a friend's twin (QuestActors::Yields), by id: the friend's
		// spawn id and since when. Share gives no spawn id for them, so NpcSync releases it; once the server has dropped it
		// they pair. Given up after YIELD_WAIT.
		struct Yield
		{
			std::uint32_t     theirs = 0;
			Clock::time_point since{};
		};
		std::unordered_map<std::uint32_t, Yield> yielding;
		constexpr auto                           YIELD_WAIT = std::chrono::seconds(10);
		// Our NPCs reported keyed (kQuestActor), by id: a twin's rank (QuestActors::Yields). Pruned of those no longer shared.
		std::unordered_set<std::uint32_t> reportedKeyed;

		// Random encounters (Encounters.h): our runs and their actors, friends' encounter spawns in the server's order, and
		// the runs of ours we stopped for a friend's. By spawn id, the number each friend's spawn arrived as (Book::Next);
		// by spawn id, the encounter quest each of our offered actors is of, so its grant can take its number.
		Encounters::Book                                 encounters;
		std::unordered_map<std::uint32_t, std::uint64_t> theirSeq;
		std::unordered_map<std::uint32_t, Clock::time_point> theirHeard;  // ... and when it came (Encounters::RIVAL_SETTLE)
		std::unordered_map<std::uint32_t, std::uint32_t> offeredEncounter;
		// Of those, the ones offered calm (neither fighting nor hostile), by spawn id: at most Encounters::MAX_CALM at once,
		// so a fight's spawns are never refused for a crowd of bystanders; our calm actors held back for it, each noted once.
		std::unordered_set<std::uint32_t> calmOffered;
		std::unordered_set<std::uint32_t> calmHeldNoted;
		// Runs of ours to stop for a friend's (StopEncounter, StopQuestRun): stopped from Frame, never from inside the actor
		// scan, each once its start is done (Encounters::StopDue): kept across frames until then.
		struct PendingStop
		{
			std::uint32_t     quest = 0;
			Clock::time_point since{};         // when the stop was booked
			bool              waited = false;  // it had to wait (logged and counted once)
		};
		std::vector<PendingStop> pendingStops;
		std::uint32_t            stopsWaited = 0;
		// Runs whose actors go and whose quest keeps running (StopQuestRun's a_actorsOnly): done with the stops.
		std::vector<std::uint32_t> pendingSweeps;
		// Our encounter actors as seen in the scan, by their ids, with their handles: the book names a stopped run's
		// actors by id, and the id alone could name another NPC by the time the stop is done (RemoveDoomed). Pruned as
		// their handles stop resolving (CheckRuns); never many (Encounters::MAX_ACTORS a run).
		constexpr std::size_t                                   MAX_ENCOUNTER_ACTORS = 256;
		std::unordered_map<std::uint32_t, RE::ObjectRefHandle> encounterActors;
		// Actors of stopped runs seen in the scan after the stop, with their quest (for the log): removed from Frame.
		struct Removal
		{
			RE::ObjectRefHandle handle;
			std::uint32_t       quest = 0;
		};
		std::vector<Removal> pendingRemovals;
		// The encounter quests running on the first in-world frame of a session, or after a load, are settled in the book
		// (never stopped): the book can't tell when they began. Set until that frame has been.
		bool                       settleRuns = true;
		Clock::time_point          runsChecked{};  // when our runs' quests were last checked to be running still
		constexpr auto             RUNS_CHECK = std::chrono::seconds(1);
		std::uint32_t              encountersShared = 0, encountersReceived = 0, encountersPlaced = 0, encountersStopped = 0, calmHeld = 0, kindsVetoed = 0;
		// Our encounter actors not offered yet while they stand out Encounters::SHARE_SETTLE (a corpse the run makes dies meanwhile).
		Encounters::ShareSettle    shareSettle;
		std::uint32_t              radiantActorsShared = 0;  // actors of our own shared radiants' runs, made by their start (OwnedRadiantOf)
		// The settlers the host's game made at run time (SettlerSpawns.h): ours shared as settlers; our calm ones that found
		// no settler's place (each noted once); friends' taken as settlers; friends' taken as plain (their workbench is none
		// of our game's files').
		std::uint32_t                     settlersShared = 0, settlersHeld = 0, settlersReceived = 0, settlersPlaced = 0, settlersVetoed = 0;
		std::unordered_set<std::uint32_t> settlersHeldNoted;
		std::uint32_t                     awaitingKept = 0;  // a friend's game: our own settlers never offered while they wait to be put away (WorkshopSync::AwaitsPutAway)
		std::uint32_t                     awaitingLogged = 0;
		PutAway::Awaiting                 awaitingNoted;  // ... each noted once, and once more as it gets into a fight
		// Our runtime actors that are workshop pieces (a turret, a robot: ours, or our copy of a friend's), never offered as
		// spawns (BuiltWalk::PieceActor): each noted once.
		std::uint32_t                     piecesKept = 0;
		std::unordered_set<std::uint32_t> piecesNoted;
		// Our creatures that walk with an NPC our game runs (LedCreatures.h: a supply line's pack brahmin), shared calm: the
		// ones shared now, by our ids (pruned of those no longer shared as each is looked at); those shared so far; and those
		// that found MAX_SHARED shared already, each noted once.
		std::unordered_set<std::uint32_t> ledOffered;
		std::unordered_set<std::uint32_t> ledHeldNoted;
		std::unordered_set<std::uint32_t> ledMissNoted;  // linked to a living actor and calm, not led: said once each (ledMissLogged in all)
		std::uint32_t                     ledMissLogged = 0;
		std::uint32_t                     ledShared = 0, ledHeld = 0;
		// Our companions made at run time (MadeCompanions.h: a robot built at the robot workbench), kept as the led ones are.
		std::unordered_set<std::uint32_t> madeOffered;
		std::unordered_set<std::uint32_t> madeHeldNoted;
		std::uint32_t                     madeShared = 0, madeHeld = 0;
		// Our copies of friends' ones, by spawn id: the copy, and whether its activation is blocked (KeepCompanionCopies).
		struct CompanionCopy
		{
			std::uint32_t local = 0;
			bool          blocked = false;
		};
		std::unordered_map<std::uint32_t, CompanionCopy> companionCopies;
		Clock::time_point                                nextCompanionLook{};
		std::uint32_t                                    companionCopiesBlocked = 0;
		// Runs of ours that ended (their quest stopped) and their actors shared on plain; actors of runs we stopped that we
		// removed; friends' encounters heard to be over.
		std::uint32_t encountersOver = 0, sharedOn = 0, actorsRemoved = 0, theirsOver = 0;
		// Runtime NPCs that hit our player (WorldSync's hit watch, any thread), for Frame to find their encounter runs
		// (Encounters::Book::OursHurt); runs that stood so; our own actors of a friend's run we follow, removed
		// (EncounterRuns.h: the owner's actors, our copies, are what stand there).
		std::mutex                 hitsLock;
		std::vector<std::uint32_t> hitsOnUs;
		constexpr std::size_t      MAX_HITS_ON_US = 64;
		// Each waits until our start of the run is done with it and it has stood loaded a moment (Encounters::JudgeFollowRemoval),
		// asked once (the scan asks again each look, the refill once): kept across frames, one an actor.
		struct FollowRemoval
		{
			RE::ObjectRefHandle handle;
			std::uint32_t       local = 0;
			std::uint32_t       quest = 0;
			Clock::time_point   since{};
			bool                told = false;    // its removal logged already (RemoveFollowedActor's line)
			bool                waited = false;  // it had to wait (counted once)
		};
		std::vector<FollowRemoval> followRemovals;
		constexpr std::size_t      MAX_FOLLOW_REMOVALS = 64;  // a run is three to sixteen; past it, asked again by the next look
		Encounters::ShareSettle    followSettle;              // how long each has stood loaded, as the removal waits
		// Our own actors of followed runs we disabled, not loaded (DisableFollowed), by their handles: ready to go once the
		// removal is asked (their alias forced onto our copy), with no wait to stand loaded, which would never come.
		std::unordered_map<std::uint32_t, RE::ObjectRefHandle> followDisabled;
		constexpr std::size_t                                  MAX_FOLLOW_DISABLED = 64;
		std::uint32_t              runsMarked = 0;   // our runs whose trigger and markers were read (EncounterMarks)
		std::uint32_t              corpsesKept = 0;  // corpses of stopped runs' actors that died in the run, left standing (StopPending)
		std::uint32_t              rejoinStops = 0;  // our runs kept through a link failure stopped by the book's own look (CheckRuns)
		std::uint32_t              runsHurt = 0, followRemoved = 0, followKept = 0, followWaited = 0, followDisabledCount = 0;

		// When each friend's spawn was first seen here: its copy waits a moment for their roll of it (NpcRoll::IDENTITY_WAIT).
		std::unordered_map<std::uint32_t, Clock::time_point> seenAt;

		// What our copy of a friend's spawn is placed from: the NPC their game placed it as, which ours rolls and their
		// roll then makes theirs, when their roll of it came and that is a leveled NPC here; else the spawn's base.
		std::uint32_t PlaceBase(std::uint32_t a_id, std::uint32_t a_base)
		{
			const auto roll = NpcSync::RollOf(a_id);
			return NpcRoll::PlaceFrom(roll, a_base, roll && Rolls::IsLeveledNpc(roll->originalBase));
		}

		// Our NPCs killed for another game's report (a friend's kill of ours, or our copy's death in its owner's game):
		// their deaths here are not reported back.
		KilledHereBook killedHere;

		// Our copies on their way out (in the stand-ins' graveyard until it is safe to delete them): a runtime NPC our
		// game has, hostile to our player, but never ours to share. Forgotten once the handle no longer finds it (its id
		// may then name a new NPC).
		constexpr std::size_t                                   MAX_LEAVING = 512;
		std::unordered_map<std::uint32_t, RE::ObjectRefHandle> leaving;

		bool Leaving(std::uint32_t a_local)
		{
			const auto it = leaving.find(a_local);
			if (it == leaving.end()) {
				return false;
			}
			if (const auto ref = it->second.get(); ref && ref->GetFormID() == a_local) {
				return true;
			}
			leaving.erase(it);
			return false;
		}

		std::vector<std::vector<std::uint8_t>> outgoing;

		// Power armor frames our game made that it reports or shares (answered or not), by their ids here.
		std::unordered_set<std::uint32_t> ownFrames;

		// The pieces on frames (FrameKit.h, 0.33.0). For ours, the last kit sent under each spawn id of ours, and when our
		// frames were read last. For a friend's, the latest kit heard for each spawn of theirs (numbered as it came), and which
		// copy of ours shows which of those, by spawn id.
		std::unordered_map<std::uint32_t, FrameKit::Kit> kitsSent;
		Clock::time_point                                kitsReadAt{};
		struct KitHeard
		{
			FrameKit::Kit kit;
			std::uint32_t number = 0;
		};
		std::unordered_map<std::uint32_t, KitHeard> kitsHeard;
		struct KitShown
		{
			std::uint32_t local = 0;
			std::uint32_t number = 0;
		};
		std::unordered_map<std::uint32_t, KitShown> kitsShown;
		std::uint32_t                               kitsNumbered = 0;
		std::uint32_t                               kitsSentCount = 0, kitsHeardCount = 0, kitsFilled = 0, kitsAlreadyOn = 0;

		std::uint32_t reported = 0, granted = 0, refused = 0, received = 0;
		std::uint32_t copiesPlaced = 0, placeFailed = 0, copiesDiscarded = 0, copiesLost = 0, copiesKilled = 0, oursKilled = 0;
		std::uint32_t keptThroughSaves = 0;        // living copies kept in the world through a save (DiscardCopies), all saves together
		std::uint32_t framesKeptThroughSaves = 0;  // frame copies kept so
		std::uint32_t framesReported = 0, framesVetoed = 0, frameCopiesPlaced = 0, frameCopiesMoved = 0, frameCopiesTaken = 0;
		std::uint32_t copiesUnloaded = 0, copiesBack = 0;      // copies the engine unloaded with their cell: forgotten, or held again (Refresh)
		std::uint32_t corpsesLeft = 0;                         // dead copies handed to our game as corpses, never deleted (LeaveCorpse)
		std::uint32_t corpsesHeld = 0;                         // ... and not handed over: a quest's alias that makes its actor held them
		std::uint32_t copiesRolled = 0, copiesNotRolled = 0;  // copies of leveled spawns built from their owner's roll as placed (RollHook), or not
		// Friends' frames a frame of our own stands for (SpawnBook::FrameFacts::oursThere), by spawn id while it does: no copy.
		std::unordered_set<std::uint32_t> oursThere;
		std::uint32_t                     frameCopiesWithheld = 0;
		// Friends' NPC spawns not placed yet: when we last looked for one of our own of the same encounter where their game
		// has it (OwnMadeNpcAt, at most every OURS_THERE_LOOK while the copy would be placed), and what we found (0: none).
		// Not kept past that: ours gone (dead, or off fighting elsewhere), the copy is placed. How many times one was found.
		struct OursLook
		{
			Clock::time_point at{};
			std::uint32_t     own = 0;
		};
		std::unordered_map<std::uint32_t, OursLook> oursThereLooked;
		std::uint32_t                               npcCopiesWithheld = 0;
		constexpr auto                              OURS_THERE_LOOK = std::chrono::seconds(1);
		// What was last seen around each friend's vehicle (SpawnBook::VehicleFacts, looked at every OURS_THERE_LOOK), and the
		// copies of vehicles these rules withheld or took away: by our ride (GitHub #692), or beside another vehicle (#693).
		struct VehicleLook
		{
			Clock::time_point       at{};
			SpawnBook::VehicleFacts facts;
			SpawnBook::VehicleKeep  said = SpawnBook::VehicleKeep::kFree;  // the last reason logged for it
			SpawnBook::VehicleKind  kind;                                    // a vehicle once anything showed it (kept while the spawn lasts)
		};
		std::unordered_map<std::uint32_t, VehicleLook> vehicleLooked;
		std::uint32_t                                  vehicleCopiesWithheld = 0, vehicleCopiesGone = 0;
		// Friends' frames whose copy would stand in our player's way out of the frame a loaded save had them in
		// (SpawnBook::FrameFacts::keptClear), by spawn id while it would: no copy.
		std::unordered_set<std::uint32_t> keptClear;
		std::uint32_t                     frameCopiesKeptClear = 0;
		std::uint32_t logged = 0;

		std::uint32_t LocalPlayer()
		{
			return NpcSync::LocalPlayer();
		}

		// Our copy of spawn a_id, kept true once its handle stops resolving (see HeldCopy): the same copy back under its id
		// with its cell is held again; one gone is forgotten (SaveGuard drops the record its cell keeps, so the cell never
		// brings it back beside a new copy), and the book then finds no copy there (kLost).
		void Refresh(std::uint32_t a_id, Placed& a_placed)
		{
			// A corpse the engine unloaded with its cell is not forgotten: its record would be dropped, and the corpse gone with
			// what lies on it when its cell loads again. It stays as it is until Frame hands it to our game (LeaveCorpse).
			if (a_placed.corpse && !a_placed.handle.get() && theirs.LeavesCorpse(a_id)) {
				return;
			}
			const auto local = a_placed.ids.id;
			switch (SaveGuard::Refresh(a_placed.handle, a_placed.ids)) {
			case HeldCopy::Lost::kNone:
				break;
			case HeldCopy::Lost::kBack:
				++copiesBack;
				REX::INFO("Spawns: {:08X}, our copy of spawn {:08X}, came back with its cell; held again, no second one placed", local, a_id);
				break;
			case HeldCopy::Lost::kForget:
				++copiesUnloaded;
				REX::INFO("Spawns: {:08X}, our copy of spawn {:08X}, is gone from under us (unloaded with its cell); forgotten, its record dropped", local, a_id);
				break;
			}
		}

		// Our copy of spawn a_id, if one is placed and still there (see Refresh).
		RE::NiPointer<RE::TESObjectREFR> CopyOf(std::uint32_t a_id)
		{
			const auto it = placed.find(a_id);
			if (it == placed.end()) {
				return {};
			}
			Refresh(a_id, it->second);
			return it->second.handle.get();
		}

		RemoteEdits::Spot SpotOf(const RE::TESObjectREFR* a_ref)
		{
			const auto  cell = a_ref->GetParentCell();
			const auto& at = a_ref->data.location;
			if (cell && cell->IsInterior()) {
				return { cell->GetFormID(), 0, at.x, at.y, at.z };
			}
			return { 0, cell && cell->worldSpace ? cell->worldSpace->GetFormID() : 0, at.x, at.y, at.z };
		}

		// A spot a spawn report can carry: in a cell or a worldspace, at a position inside the world. The server refuses
		// any other (a position the engine hands us as no number), and the spawn would be offered again and again.
		bool Placeable(const RemoteEdits::Spot& a_at)
		{
			return (a_at.cell == 0) != (a_at.worldspace == 0) && Protocol::InWorld(a_at.x) && Protocol::InWorld(a_at.y) && Protocol::InWorld(a_at.z);
		}

		SpawnBook::Base BaseOf(RE::TESForm* a_form)
		{
			const auto npc = a_form ? a_form->As<RE::TESNPC>() : nullptr;
			if (!npc) {
				return { a_form ? a_form->GetFormID() : 0, false, false };
			}
			return { npc->GetFormID(), true, npc->UsesTemplate() };
		}

		// What every game places a copy of this NPC from (SpawnBook::PickBase), 0 if nothing.
		std::uint32_t BaseToPlace(RE::Actor* a_actor)
		{
			std::array<SpawnBook::Base, 13> templates{};
			std::size_t                     count = 0;
			SpawnBook::Base                 original{};
			if (a_actor->extraList) {
				if (const auto leveled = a_actor->extraList->GetByType<RE::ExtraLeveledCreature>()) {
					original = BaseOf(leveled->originalBase);
					for (const auto base : leveled->templates) {
						if (base) {
							templates[count++] = BaseOf(base);
						}
					}
				}
			}
			return SpawnBook::PickBase(BaseOf(a_actor->GetNPC()), std::span{ templates.data(), count }, original);
		}

		// Ours to share: an NPC our game made that is fighting, or hostile to our player (a random encounter's raiders,
		// an ambush), or the vertibird our player rides (friends see us in their copy of it: Rides), and alive. Never our companion (nor a stand-in, a copy of ours or the player: Share).
		bool OursToShare(RE::Actor* a_actor, RE::PlayerCharacter* a_player)
		{
			return !a_actor->IsDead(false) && !NpcSync::IsOurCompanion(a_actor) && (a_actor->IsInCombat() || a_actor->GetHostileToActor(a_player) || Rides::OurPlayerRides(a_actor));
		}

		// Whether an NPC's record lists the companions' faction, at any rank (-1: one that can be recruited).
		bool ListsCompanions(RE::TESForm* a_form)
		{
			const auto npc = a_form ? a_form->As<RE::TESNPC>() : nullptr;
			return npc && std::ranges::any_of(npc->factions, [](const RE::FACTION_RANK& a_entry) {
				return a_entry.faction && a_entry.faction->GetFormID() == NpcRoll::CURRENT_COMPANION_FACTION;
			});
		}

		// What our runtime NPC, or our copy of a friend's, is to the companions' rule (MadeCompanions.h). Its record: its own
		// base, what it was placed as, and what that rolled (the workbench's robot is placed as a leveled one).
		MadeCompanions::Facts MadeFactsOf(RE::Actor* a_actor, RE::PlayerCharacter* a_player)
		{
			static const auto     been = RE::TESForm::GetFormByID<RE::TESFaction>(StageRules::HAS_BEEN_COMPANION_FACTION);
			MadeCompanions::Facts facts;
			facts.alive = !a_actor->IsDead(false);
			facts.current = NpcSync::IsOurCompanion(a_actor);
			facts.been = been && a_actor->IsInFaction(been);
			facts.canBe = ListsCompanions(a_actor->GetNPC());
			if (const auto leveled = !facts.canBe && a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraLeveledCreature>() : nullptr) {
				facts.canBe = ListsCompanions(leveled->originalBase) || std::ranges::any_of(leveled->templates, [](RE::TESForm* a_base) { return ListsCompanions(a_base); });
			}
			facts.fights = a_player && (a_actor->IsInCombat() || a_actor->GetHostileToActor(a_player));
			return facts;
		}

		// What LedFactsOf read: the facts, the living actor it is linked to (the one our game runs beside it if any, else the
		// first; 0: none), and how many linked-ref entries it has (for the dev channel's readout).
		struct LedLook
		{
			LedCreatures::Facts facts;
			std::uint32_t       leader = 0;
			std::uint32_t       links = 0;
		};

		// Whether our runtime NPC walks with an NPC our game runs (LedCreatures.h). The leader is read from its linked
		// references (ExtraLinkedRef, through LinkedTargets): Papyrus's SetLinkedRef writes them with
		// TESObjectREFR::SetLinkedRef (+5648D0, ID 2202684, which also gives the target the child entry and makes the linked
		// reference persistent while linked), and a supply line's brahmin is linked so to its provisioner
		// (WorkshopParentScript.CaravanActorBrahminCheck, keyword WorkshopLinkFollow). Any keyword counts: what tells a lead
		// is a living actor our game runs, standing beside it.
		LedLook LedFactsOf(RE::Actor* a_actor, RE::PlayerCharacter* a_player)
		{
			LedLook look;
			auto&   facts = look.facts;
			const auto race = a_actor->race;
			facts.creature = race && (static_cast<std::uint32_t>(race->data.flags) & QuestActors::RACE_ALLOWS_DIALOGUE) == 0;
			facts.vertibird = race && race->GetFormID() == QuestActors::VERTIBIRD_RACE;
			facts.fights = a_player && OursToShare(a_actor, a_player);
			const auto linked = a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraLinkedRef>() : nullptr;
			if (!linked) {
				return look;
			}
			const auto at = SpotOf(a_actor);
			for (const auto& link : linked->linkedRefs) {
				++look.links;
				const auto target = LinkedTargets::Target(link);
				const auto leader = target ? target->As<RE::Actor>() : nullptr;
				if (!leader || leader == a_actor || leader->IsPlayerRef() || Puppets::IsPuppet(leader) || Puppets::IsRegistered(leader) || leader->IsDead(false) ||
					leader->IsDeleted() || leader->IsDisabled()) {
					continue;
				}
				const auto id = leader->GetFormID();
				// Ours to run: one of our own spawns (a host's recruit shared as a settler), or a plugin's NPC the session has
				// our game run now. Never one we only mirror, nor a runtime NPC of ours no friend's game has.
				const bool runs = Protocol::IsSpawnRef(id) ? ours.IdOf(id) != 0 : Protocol::IsShareableRef(id) && NpcSync::RunsLocally(id);
				const auto there = SpotOf(leader);
				const bool near = LedCreatures::Near(there.cell == at.cell && there.worldspace == at.worldspace, there.x - at.x, there.y - at.y, there.z - at.z);
				if (!facts.leader || (runs && near)) {
					facts.leader = true;
					facts.leaderRunHere = runs;
					facts.leaderNear = near;
					look.leader = id;
				}
				if (runs && near) {
					break;
				}
			}
			return look;
		}

		// Our runtime NPCs that are hostile or fighting but cannot be reported (SpawnBook::ShareBlock), by their ids here:
		// each is said once, for a few lines in all, and counted (`net status`: spawns notShared=). A friend does not see
		// these, which is how "the host could not see the Mr Gutsy" would show.
		constexpr std::size_t           MAX_BLOCKED_NOTED = 256;
		std::unordered_set<std::uint32_t> blockedNoted;
		std::uint32_t                   blocked = 0, blockedLogged = 0;

		// What the actor's base is put together from, for the log: its own base, the NPC it was placed as, and its templates.
		std::string DescribeBase(RE::Actor* a_actor)
		{
			const auto npc = a_actor->GetNPC();
			std::string out = std::format("own {:08X}{}", npc ? npc->GetFormID() : 0, npc && npc->UsesTemplate() ? " (uses a template)" : "");
			if (a_actor->extraList) {
				if (const auto leveled = a_actor->extraList->GetByType<RE::ExtraLeveledCreature>()) {
					out += std::format(", placed as {:08X}", leveled->originalBase ? leveled->originalBase->GetFormID() : 0);
					for (const auto base : leveled->templates) {
						if (base) {
							const auto templated = base->As<RE::TESNPC>();
							out += std::format(", template {:08X}{}", base->GetFormID(), templated ? (templated->UsesTemplate() ? " (has one of its own)" : "") : " (not an NPC)");
						}
					}
				} else {
					out += ", no leveled data";
				}
			}
			return out;
		}

		// Our runtime NPCs that would be shared but for want of a place (SpawnPlaces::Group::kFight), by their ids here, and
		// when a scan last saw each wait. Friends' games do not see these meanwhile.
		constexpr auto                                       PLACE_WAIT_FRESH = std::chrono::seconds(1);  // a scan comes every 250 ms
		std::unordered_map<std::uint32_t, Clock::time_point> placeWaits;
		std::uint32_t                                        placeWaitsLogged = 0;
		std::uint32_t                                        turnedAway = 0;  // friends' spawns our book had no room for (Add)
		std::uint32_t                                        unsent = 0;  // reports of ours the session had no name for (Unsent)

		std::size_t WaitingForPlace(Clock::time_point a_now)
		{
			std::erase_if(placeWaits, [&](const auto& a_entry) { return a_now - a_entry.second >= PLACE_WAIT_FRESH; });
			return placeWaits.size();
		}

		void NoteWaitsForPlace(std::uint32_t a_local, Clock::time_point a_now)
		{
			// Said once each time the places run out, not for each NPC.
			if (WaitingForPlace(a_now) == 0 && placeWaitsLogged < LOGGED) {
				++placeWaitsLogged;
				REX::INFO("Spawns: {:08X} waits for a place, and others may: our game shares {} fighting NPCs already, as many as it may at once; friends' games do not see those waiting (net status: waiting=)",
					a_local, ours.Count(SpawnPlaces::Group::kFight));
			}
			placeWaits.insert_or_assign(a_local, a_now);
		}

		void NoteBlocked(RE::Actor* a_actor, std::uint32_t a_local, SpawnBook::Block a_block, std::string_view a_why)
		{
			if (blockedNoted.size() >= MAX_BLOCKED_NOTED) {
				blockedNoted.clear();
			}
			if (!blockedNoted.insert(a_local).second) {
				return;
			}
			++blocked;
			if (blockedLogged >= LOGGED) {
				return;
			}
			++blockedLogged;
			REX::INFO("Spawns: {:08X} '{}' (race {:08X}) is {}, but not shared (so far): {}; friends' games do not see it ({})", a_local, NpcNaming::LogName(a_actor), a_actor->race ? a_actor->race->GetFormID() : 0, a_why,
				SpawnBook::BlockName(a_block), DescribeBase(a_actor));
		}

		// Friends' plugin NPCs our game has no reference of (Absent): booked (each time, a change of hands books one afresh),
		// and those nothing names a base for, by id, with their first such state: said once (a few lines in all) once it has
		// stayed so past the wait for its roll (NpcRoll::IDENTITY_WAIT, the roll follows the claim), as long as it stays so.
		struct NoBase
		{
			Clock::time_point since{};
			bool              said = false;
		};
		std::uint32_t                             absentBooked = 0, absentLogged = 0, absentHereNow = 0;
		// Copies of those that nobody ran for a moment (an owner of 0: SpawnBook::UNRUN_GRACE): kept, their owner's game
		// having taken them back, and ended, nobody having.
		std::uint32_t                             unrunKept = 0, unrunEnded = 0;
		std::unordered_map<std::uint32_t, NoBase> absentNoBase;

		// Friends' spawns that have no copy here and are not about to get one, by spawn id, with the reason last said
		// (SpawnBook::Theirs::Why): a reason is logged once, after the spawn has been known UNPLACED_AFTER, a few lines for
		// each reason in all (an owner's stand-in walking off from its spawns again and again must not use up the lines a
		// unique base or a failed placing needs), and counted in `net status` (unplaced=). A spawn merely far from our
		// player is the usual case and only counted.
		constexpr auto                                                    UNPLACED_AFTER = std::chrono::seconds(3);
		std::unordered_map<std::uint32_t, SpawnBook::Theirs::Why>        unplacedWhy;
		std::array<std::uint32_t, static_cast<std::size_t>(SpawnBook::Theirs::Why::kUnknown) + 1> unplacedLogged{};  // lines said, for each reason

		void NoteUnplaced(std::uint32_t a_id, const SpawnBook::Theirs::Copy& a_copy, SpawnBook::Theirs::Why a_why, const SpawnBook::Facts& a_facts, Clock::time_point a_now)
		{
			using Why = SpawnBook::Theirs::Why;
			if (a_why == Why::kRollWait || a_why == Why::kRetryWait || a_why == Why::kPlace || a_why == Why::kHasCopy) {
				unplacedWhy.erase(a_id);
				return;
			}
			const auto seen = seenAt.find(a_id);
			if (seen == seenAt.end() || a_now - seen->second < UNPLACED_AFTER) {
				return;
			}
			auto& last = unplacedWhy.try_emplace(a_id, Why::kPlace).first->second;  // kPlace: none said yet
			if (last == a_why) {
				return;
			}
			last = a_why;
			auto& said = unplacedLogged[static_cast<std::size_t>(a_why)];
			if (a_why == Why::kFarFromUs || said >= LOGGED) {
				return;
			}
			++said;
			const float fromUs = RemoteEdits::Distance(a_copy.at, a_facts.player);
			const float fromOwner = a_facts.owner ? RemoteEdits::Distance(*a_facts.owner, a_copy.at) : -1.0f;
			REX::INFO("Spawns: player {}'s {:08X} (base {:08X}) has no copy here: {} ({:.0f} units from our player, {:.0f} from its owner's stand-in, -1 if not heard)", a_copy.spawn.playerId, a_id, a_copy.spawn.base,
				SpawnBook::Theirs::WhyName(a_why), fromUs, fromOwner);
		}

		// Why each friend's spawn with no copy here had none as Frame last looked at it (CopyState).
		std::unordered_map<std::uint32_t, SpawnBook::Theirs::Why> whyNow;

		// One held back for our own game's twin of it that has not paired with it for UNPLACED_AFTER: said once. None other tells
		// of it, as no copy is asked for meanwhile (PairOrHold).
		void NoteHeld(std::uint32_t a_id, const SpawnBook::Theirs::Copy& a_copy, PairLook& a_look, Clock::time_point a_now)
		{
			whyNow[a_id] = SpawnBook::Theirs::Why::kTwinHeld;
			if (a_look.heldSince == Clock::time_point{}) {
				a_look.heldSince = a_now;
			}
			if (a_look.heldSaid || a_now - a_look.heldSince < UNPLACED_AFTER) {
				return;
			}
			a_look.heldSaid = true;
			if (++heldLogged <= LOGGED) {
				REX::INFO("Spawns: player {}'s {:08X} (base {:08X}) has no copy here: held back for {:08X}, our own game's twin of it, which does not pair with it yet: {}", a_copy.spawn.playerId, a_id,
					a_copy.spawn.base, a_look.holder, QuestActors::HeldName(a_look.held));
			}
		}

		// For `net status`: our runtime NPCs that are hostile but cannot be shared, and the spawns of friends with no copy here
		// for a lasting reason: their base is no NPC we place / it is far from our player / its owner's stand-in is unheard or far.
		std::string Unplaced()
		{
			using Why = SpawnBook::Theirs::Why;
			int base = 0, far = 0, owner = 0;
			for (const auto& [id, why] : unplacedWhy) {
				base += why == Why::kBaseNotOk || why == Why::kGaveUp;
				far += why == Why::kFarFromUs;
				owner += why == Why::kOwnerUnheard || why == Why::kOwnerFar;
			}
			return std::format(" notShared={} waiting={} unplaced={}/{}/{}", blocked, WaitingForPlace(Clock::now()), base, far, owner);
		}

		// Deaths reported by other games that wait to land on our reference (CopyKill.h): our copy of a friend's spawn, or our
		// own one a friend killed first. Kills made, protections lifted for them, and deaths that never landed.
		CopyKill::Book pendingKills;
		std::uint32_t  killsTried = 0, protectionsLifted = 0, killsGivenUp = 0;
		std::uint32_t  killsStoodUp = 0;  // kills of one lying down, stood up first (CopyKill::StandsUpForKill)
		std::uint32_t  endlessKept = 0;  // deaths of friends' copies of ours, whose health has no end here: it stands (ApplyDeath)
		std::uint32_t  ownKept = 0;      // ... and of ours a player didn't kill there, protected or essential here (CopyKill::ForOwnDeath)

		// The kill itself (the console's, the engine's death path: animation, ragdoll, the quests' and scripts' death
		// events). A protected one (only the player may kill it) has that lifted for this kill alone when a_mayLift: the
		// console's kill names no killer (WorldSync::KillNamingNoKiller). True when its protection was lifted.
		bool Kill(RE::Actor* a_actor, bool a_mayLift)
		{
			const auto local = a_actor->GetFormID();
			killedHere.Add({ local, a_actor->GetHandle().get_handle() });
			const bool lift = WorldSync::KillNamingNoKiller(a_actor, a_mayLift);
			protectionsLifted += lift;
			++killsTried;
			return lift;
		}

		// The deaths that wait (CopyKill::Book): each killed once it stands loaded in the world, tried again while it stands.
		void TryKill(std::uint32_t a_local, Clock::time_point a_now)
		{
			// A friend's kill move plays on our copy: its death lands as it ends (KillMoves.h). The replay's own limits bound
			// the wait (KillMoves::MAX_RUN), so no age of the death is needed here; tried again next frame (TryKills).
			if (KillMoveSync::HoldsDeath(a_local, Clock::duration::zero())) {
				return;
			}
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_local);
			const bool there = actor && !actor->IsDeleted();
			const bool essential = there && WorldSync::IsEssential(actor);
			// Knocked down is not dead (CopyKill::LiesDead): it is stood up and killed (CopyKill::StandsUpForKill).
			const auto life = there ? static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState) : 0;
			const bool down = there && SessionDeaths::GetsUp(life, essential);
			const CopyKill::Facts facts{ .there = there, .deadHere = there && CopyKill::LiesDead(actor->IsDead(false), down, essential), .inWorld = WorldSync::InWorld(),
				.loaded = there && actor->Get3D() != nullptr };
			const auto tries = pendingKills.Tries(a_local);
			const auto whose = pendingKills.WhoseOf(a_local);
			const auto verdict = pendingKills.Judge(a_local, facts, a_now);
			killedHere.Judged(a_local, verdict, there);
			switch (verdict) {
			case CopyKill::Verdict::kKill:
				{
					const auto id = theirs.IdOf(a_local) ? theirs.IdOf(a_local) : ours.IdOf(a_local);
					const auto rule = CopyKill::ForOwnDeath(actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kProtected), essential, whose);
					if (whose != CopyKill::Whose::kCopy && rule == CopyKill::Protection::kKept) {
						// Our own, which the game keeps (protected, and no player's kill; or essential): it lives on here.
						pendingKills.Forget(a_local);
						if (whose == CopyKill::Whose::kAliasDead) {
							REX::INFO("Spawns: {:08X}, our quest creature from an alias whose creature died in the session, is essential here: it stands, never shared", a_local);
						} else if (++ownKept <= LOGGED) {
							REX::INFO("Spawns: a friend's copy of our {:08X} (spawn {:08X}) fell to no player's kill there; {} here, it lives on", a_local, id,
								essential ? "essential" : "protected (only a player may kill it)");
						}
						break;
					}
					// Lying down (a protected one at the end of its health): the kill left one so as it was. Stood up first.
					const bool stood = CopyKill::StandsUpForKill(down, essential) && Puppets::StandUpOwnDown(actor);
					if (stood) {
						++killsStoodUp;
						NpcSync::CountCommands(1);
					}
					const bool lifted = Kill(actor, rule == CopyKill::Protection::kLift);
					const auto lift = lifted ? " (protected here: lifted for the kill, which names no killer)" : "";
					const auto stoodUp = stood ? std::format(" (it lay down here, life state {}: stood up for the kill)", life) : std::string{};
					const auto again = tries > 0 ? std::format(" (try {}: it stood after the last)", tries + 1) : std::string{};
					if (whose == CopyKill::Whose::kAliasDead) {
						REX::INFO("Spawns: killed {:08X}, our quest creature from an alias whose creature died in the session{}{}{}", a_local, lift, stoodUp, again);
					} else {
						REX::INFO("Spawns: killed {:08X}: spawn {:08X} died in another player's game{}{}{}", a_local, id, lift, stoodUp, again);
					}
					break;
				}
			case CopyKill::Verdict::kGiveUp:
				++killsGivenUp;
				REX::WARN("Spawns: {:08X} still stands after {} kills for its death in another player's game; left as it is (protected {}, essential {}, dead {}, life state {})", a_local, tries,
					actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kProtected), essential, actor->IsDead(false), life);
				break;
			default:
				break;
			}
		}

		void TryKills()
		{
			if (pendingKills.Size() == 0) {
				return;
			}
			const auto now = Clock::now();
			for (const auto local : pendingKills.Ids()) {
				TryKill(local, now);
			}
		}

		// Our copies of friends' spawns (and of plugin NPCs our game lacks: Absent) that died here first while their owner's
		// game runs them on (CopyRevive.h, as WorldSync's RaiseCopies does for plugin NPCs): the server drops the death of
		// one we were not fighting, so the NPC lives there and our corpse of it would lie for good. Raised once their
		// owner's states keep coming (Theirs::HeardAliveAfterDeath) past CopyRevive::DEAD_FOR, so it is mirrored again. A
		// death the session takes ends the spawn (an owner of 0: Gone), and one their game sends is theirs (Died): neither
		// is raised. Not a story character's: a spawn is in no save but its owner's. Looked at once a second.
		CopyRevive::Book  raises;
		Clock::time_point nextRaiseLook{};
		std::uint32_t     copiesRaised = 0;

		void RaiseCopies(Clock::time_point a_now)
		{
			if (a_now < nextRaiseLook) {
				return;
			}
			nextRaiseLook = a_now + std::chrono::seconds(1);
			const auto us = LocalPlayer();
			for (const auto id : theirs.Ids()) {
				const auto heard = theirs.HeardAliveAfterDeath(id);
				const auto local = theirs.LocalOf(id);
				const auto actor = heard && !paired.contains(id) ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
				if (!actor || actor->IsDeleted() || !actor->Get3D()) {
					continue;
				}
				// Dead and done falling: nothing is raised mid-fall.
				const auto life = static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState);
				const bool lies = actor->IsDead(false) && life != SessionDeaths::LIFE_DYING && !SessionDeaths::GetsUp(life, WorldSync::IsEssential(actor));
				const auto owner = NpcSync::Owner(id);
				const auto verdict = raises.Judge(id,
					{ .deadHere = lies,
						.runsElsewhere = owner != 0 && owner != us,
						.heardAlive = a_now - *heard <= NpcPlace::LOST_AFTER,
						.heardNow = a_now - *heard <= CopyRevive::HEARD_NOW,
						.inMenu = OpenMenus::Open(OpenMenus::Menu::kContainer) },  // our player may be looting it: raised once that closes
					a_now);
				if (verdict == CopyRevive::Verdict::kRaise) {
					// As WorldSync's raise: its inventory as it is, its 3D put back, and CopyWatch's book of it gone with the
					// raise (its fall's figure would take the engine's full health back down).
					actor->Resurrect(false, true);
					CopyWatch::Raised(local);
					NpcSync::CountCommands(1);
					const bool up = !actor->IsDead(false);
					if (up) {
						theirs.Raised(id);
						raises.Judge(id, {}, a_now);  // alive: should it die here again, its DEAD_FOR starts afresh (its tries go on)
					}
					if (++copiesRaised <= LOGGED) {
						REX::INFO("Spawns: our copy {:08X} of player {}'s {:08X} died here, and their game has it alive; raised ({}), so it is mirrored again", local, owner, id,
							up ? "up" : "still dead after it: tried again later");
					}
				} else if (verdict == CopyRevive::Verdict::kGiveUp) {
					REX::WARN("Spawns: our copy {:08X} of player {}'s {:08X} stays dead after {} tries to raise it, while their game has it alive", local, owner, id, CopyRevive::TRIES);
				}
			}
			raises.Prune(a_now - CopyRevive::FORGET_AFTER);
		}

		// Our copies of friends' companions made at run time (MadeCompanions.h), looked at once a second: while one lives its
		// activation is blocked (ObjectReference.BlockActivation), so our player can't talk to it and have it come with them.
		// A copy that became our companion is mirrored no more (NpcSync: ours to run), and their robot would walk in our game
		// twice as far from where its owner has it. Opened again once it lies dead, to be searched as any corpse.
		void KeepCompanionCopies(Clock::time_point a_now)
		{
			if (a_now < nextCompanionLook) {
				return;
			}
			nextCompanionLook = a_now + std::chrono::seconds(1);
			std::erase_if(companionCopies, [](const auto& a_entry) { return theirs.LocalOf(a_entry.first) != a_entry.second.local; });
			for (const auto id : theirs.Ids()) {
				const auto local = paired.contains(id) ? 0u : theirs.LocalOf(id);
				const auto actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
				if (!actor || actor->IsDeleted() || !actor->Get3D()) {
					continue;
				}
				const auto facts = MadeFactsOf(actor, nullptr);
				if (!MadeCompanions::Is(facts)) {
					continue;
				}
				auto&      copy = companionCopies.try_emplace(id, CompanionCopy{ .local = local }).first->second;
				const bool block = MadeCompanions::BlocksCopy(facts);
				if (copy.blocked == block || !Papyrus::CallMethod(actor, "ObjectReference", "BlockActivation", true, block, block)) {
					continue;  // as it should be, or the VM took no call: asked again at the next look
				}
				copy.blocked = block;
				if (block && ++companionCopiesBlocked <= LOGGED) {
					REX::INFO("Spawns: our copy {:08X} of player {}'s {:08X} is a companion of theirs: it can't be talked to here", local, NpcSync::Owner(id), id);
				}
			}
		}

		// Our copy of a friend's spawn, in our player's cell or worldspace (Theirs::Decide has them in the same space). The
		// engine rolls a leveled one as it places it (synchronously, in CreateReferenceAtLocation): it is built as its
		// owner's roll (RollHook::Placement), not rolled again at our player's level.
		RE::ObjectRefHandle PlaceCopy(std::uint32_t a_id, const SpawnBook::Theirs::Copy& a_copy, std::uint32_t a_base, RE::TESObjectCELL* a_cell)
		{
			const auto npc = RE::TESForm::GetFormByID<RE::TESNPC>(a_base);
			if (!npc) {
				return {};
			}
			RE::NEW_REFR_DATA data;
			data.location = { a_copy.at.x, a_copy.at.y, a_copy.at.z };
			data.direction = { 0.0f, 0.0f, a_copy.heading };
			data.object = npc;
			data.interior = a_cell->IsInterior() ? a_cell : nullptr;
			data.world = a_cell->IsInterior() ? nullptr : a_cell->worldSpace;
			data.clearStillLoadingFlag = true;
			const auto           roll = NpcSync::RollOf(a_id);
			RollHook::Placement  placement{ roll && roll->originalBase == a_base ? roll : nullptr };
			const auto           handle = EngineRefs::CreateReferenceAtLocation(data);
			const auto           ref = handle.get();
			if (placement.Armed()) {
				++(placement.Consumed() ? copiesRolled : copiesNotRolled);
				if (!placement.Consumed()) {
					REX::INFO("Spawns: our copy of {:08X} (base {:08X}) was not built from its owner's roll as it was placed; the report's check makes it so (NpcSync)", a_id, a_base);
				}
			}
			if (!ref || !ref->As<RE::Actor>()) {
				return {};
			}
			SaveGuard::Track(ref.get());
			return handle;
		}

		// ---- A quest alias's creatures, paired across games (QuestActors.h) --------------------------------------------

		QuestActors::Quest QuestFactsOf(const RE::TESQuest* a_quest)
		{
			const bool         own = Official::IsOfficialForm(a_quest);
			QuestActors::Quest facts{ .official = PlannedQuests::Counts(own, StoryShare::Shares(a_quest->GetFormID())), .flags = a_quest->data.flags, .type = a_quest->data.questType,
				.radiant = RadiantSync::IsRadiant(a_quest) };
			const auto file = own ? a_quest->GetFile(0) : nullptr;  // the hand rows are of the game's own quests
			const auto index = file ? StageRules::FileOf(file->GetFilename()) : std::nullopt;
			facts.perGame = index && QuestFilter::IsPerGame(static_cast<std::uint8_t>(*index), a_quest->GetFormID() & 0x00FFFFFF);
			facts.runsOnce = index && QuestFilter::IsRunsOnce(static_cast<std::uint8_t>(*index), a_quest->GetFormID() & 0x00FFFFFF);
			facts.shared = QuestSync::SharesHere(a_quest);
			return facts;
		}

		// Its race's flags; with no race, as if our player could talk to it (never taken for a creature).
		std::uint32_t RaceFlags(const RE::Actor* a_actor)
		{
			return a_actor->race ? static_cast<std::uint32_t>(a_actor->race->data.flags) : QuestActors::RACE_ALLOWS_DIALOGUE;
		}

		// Its race's form ID (0 with no race).
		std::uint32_t RaceForm(const RE::Actor* a_actor)
		{
			return a_actor->race ? a_actor->race->GetFormID() : 0;
		}

		struct AliasKey
		{
			std::uint32_t quest = 0;  // 0: none
			std::uint16_t alias = 0;
		};

		// Whether our NPC is an enemy of our player as our game has it (QuestActors: an enemy a quest's alias created is
		// paired whatever the quest's line and the NPC's race). Only one that is enabled, alive and has its 3D is asked.
		bool EnemyOfOurs(RE::Actor* a_actor)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && a_actor && !a_actor->IsDisabled() && !a_actor->IsDead(false) && a_actor->Get3D() && a_actor->GetHostileToActor(player);
		}

		// The game's quests, by address: an external alias's fillData names its quest by address, checked against these before
		// it is read. Made once the game's data has its quests.
		std::unordered_set<const void*> gameQuests;

		bool IsGameQuest(const void* a_address)
		{
			if (gameQuests.empty()) {
				if (const auto handler = RE::TESDataHandler::GetSingleton()) {
					for (const auto quest : handler->GetFormArray<RE::TESQuest>()) {
						if (quest) {
							gameQuests.insert(quest);
						}
					}
				}
			}
			return a_address && gameQuests.contains(a_address);
		}

		QuestActors::AliasKind KindOfAlias(const RE::BGSBaseAlias* a_alias)
		{
			const char* kind = a_alias ? a_alias->QType().c_str() : nullptr;
			return QuestActors::KindOf(kind ? std::string_view{ kind } : std::string_view{});
		}

		// The fill a reference alias or a collection is judged by (QuestActors::KeyFill): its own, or for an external alias
		// that of the alias its chain ends at (another quest's: Min00's wave raiders are DN092's created ones), FILL_NONE when
		// the chain breaks or for any other kind of alias.
		static_assert(QuestActors::REF_ALIAS == RE::BGSRefAlias::TYPE && QuestActors::COLLECTION_ALIAS == RE::BGSRefCollectionAlias::TYPE);
		std::uint16_t FillOf(const RE::BGSBaseAlias* a_alias)
		{
			const char* kind = a_alias->QType().c_str();
			if (QuestActors::AliasFill(kind ? std::string_view{ kind } : std::string_view{}, a_alias->fillType) == QuestActors::FILL_NONE) {
				return QuestActors::FILL_NONE;
			}
			const RE::BGSBaseAlias* at = a_alias;
			for (int hop = 0; at && hop <= QuestActors::EXTERNAL_HOPS; ++hop) {
				if (at->fillType != QuestActors::FILL_EXTERNAL) {
					return QuestActors::KeyFill(a_alias->fillType, at->fillType);
				}
				const char* type = at->QType().c_str();
				if (!type || std::string_view{ type } != RE::BGSRefAlias::TYPE) {
					break;
				}
				const auto& data = static_cast<const RE::BGSRefAlias*>(at)->fillData.data;
				if (!IsGameQuest(reinterpret_cast<const void*>(data[0])) || data[1] > 0xFFFFFFFF) {
					break;
				}
				const auto source = reinterpret_cast<RE::TESQuest*>(data[0]);
				const auto found = std::ranges::find_if(source->aliases, [&](const RE::BGSBaseAlias* a_other) { return a_other && a_other->aliasID == data[1]; });
				at = found != source->aliases.end() ? *found : nullptr;
			}
			return QuestActors::KeyFill(a_alias->fillType, QuestActors::FILL_NONE);
		}

		bool          IsEncounterQuest(const RE::TESQuest* a_quest);
		std::uint32_t LeveledOriginal(RE::Actor* a_actor);

		// Whether another system runs what a quest's aliases hold (QuestActors::Own::otherSystem): a radiant's (RadiantSync),
		// a random encounter's (Encounters), a settlement attack's (SettlementAttacks), or one each game runs alone.
		bool OtherSystem(const RE::TESQuest* a_quest, const QuestActors::Quest& a_facts)
		{
			if (a_facts.radiant || a_facts.perGame || IsEncounterQuest(a_quest)) {
				return true;
			}
			const auto file = a_quest->GetFile(0);
			return file && AttackBook::Find(file->GetFilename(), a_quest->GetFormID()) != nullptr;
		}

		// One alias that keys our NPC (QuestActors::Keyed), and how a friend's spawn of it is matched with ours
		// (QuestActors::MatchOf).
		struct HeldKey : QuestActors::Key
		{
			QuestActors::Match match = QuestActors::Match::kAlias;
			std::uint16_t      questFlags = 0;  // TESQuest::data.flags of its quest (QuestAliasDeaths::Judged reads its run-once bit)
		};

		struct HeldKeys
		{
			std::vector<HeldKey> keys;
			bool                 otherSystem = false;  // an alias of a quest another system runs holds it (OtherSystem)

			[[nodiscard]] const HeldKey* Find(std::uint32_t a_quest, std::uint16_t a_alias) const
			{
				const auto it = std::ranges::find_if(keys, [&](const HeldKey& a_key) { return a_key.quest == a_quest && a_key.alias == a_alias; });
				return it != keys.end() ? &*it : nullptr;
			}
		};

		// Every alias that keys our NPC (QuestActors::Keyed: a_enemy, hostile to our player), read afresh at each ask: an
		// NPC's aliases change as its quest goes on.
		HeldKeys KeysOf(RE::Actor* a_actor, bool a_enemy)
		{
			HeldKeys   out;
			const auto aliases = a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
			if (!aliases) {
				return out;
			}
			const auto               race = RaceFlags(a_actor);
			const auto               raceForm = RaceForm(a_actor);
			const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
			for (const auto& entry : aliases->aliasArray) {
				if (!entry.quest || !entry.alias || entry.alias->owningQuest != entry.quest) {
					continue;
				}
				const auto facts = QuestFactsOf(entry.quest);
				out.otherSystem = out.otherSystem || OtherSystem(entry.quest, facts);
				const auto kind = KindOfAlias(entry.alias);
				const auto fill = FillOf(entry.alias);
				if (kind != QuestActors::AliasKind::kOther && QuestActors::Keyed(facts, fill, race, raceForm, entry.alias->aliasID, a_enemy)) {
					HeldKey key;
					key.quest = entry.quest->GetFormID();
					key.alias = static_cast<std::uint16_t>(entry.alias->aliasID);
					key.match = QuestActors::MatchOf(kind, fill);
					key.questFlags = facts.flags;
					out.keys.push_back(key);
				}
			}
			return out;
		}

		// Where our game first saw our NPC standing (firstSeen), or where it stands when it was never seen before.
		RemoteEdits::Spot FirstSpotOf(RE::Actor* a_actor)
		{
			const auto it = firstSeen.find(a_actor->GetFormID());
			return it != firstSeen.end() && it->second.handle.get().get() == a_actor ? it->second.at : SpotOf(a_actor);
		}

		// Whether a plugin's marker stands within QuestActors::AT_MARKER of our NPC.
		bool AtMarker(RE::Actor* a_actor)
		{
			const auto tes = RE::TES::GetSingleton();
			bool       found = false;
			if (tes && a_actor->GetParentCell()) {
				tes->ForEachReferenceInRange(a_actor->data.location, QuestActors::AT_MARKER, [&](RE::TESObjectREFR* a_ref) {
					const auto base = a_ref && !a_ref->IsDeleted() ? a_ref->GetObjectReference() : nullptr;
					found = found || (base && QuestActors::IsPlacingMarker(a_ref->GetFormID(), base->GetFormID()));  // asked cell by cell: one found stays
					return found ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
				});
			}
			return found;
		}

		// Whether our NPC was only placed at a marker by a script, and is nobody's since (QuestActors::PlacedOnly).
		bool PlacedOnly(RE::Actor* a_actor)
		{
			const auto           it = firstSeen.find(a_actor->GetFormID());
			QuestActors::Placing placing{ .atMarker = it != firstSeen.end() && it->second.atMarker && it->second.handle.get().get() == a_actor };
			if (!placing.atMarker) {
				return false;
			}
			if (const auto extra = a_actor->extraList.get()) {
				if (const auto aliases = extra->GetByType<RE::ExtraAliasInstanceArray>()) {
					const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
					placing.alias = !aliases->aliasArray.empty();
				}
				const auto linked = extra->GetByType<RE::ExtraLinkedRef>();
				placing.linked = linked && !linked->linkedRefs.empty();
			}
			const auto middle = a_actor->currentProcess ? a_actor->currentProcess->middleHigh : nullptr;
			placing.vertibird = a_actor->race && a_actor->race->GetFormID() == QuestActors::VERTIBIRD_RACE;
			placing.seated = middle && middle->occupiedFurniture.get() != nullptr;
			placing.ours = NpcSync::IsOurCompanion(a_actor);
			return QuestActors::PlacedOnly(placing);
		}

		// Our NPC's first sight noted (FirstSpotOf): once, while it stands loaded (Share asks for each as it scans them).
		void NoteFirstSeen(RE::Actor* a_actor, const RemoteEdits::Spot& a_at)
		{
			const auto local = a_actor->GetFormID();
			if (const auto it = firstSeen.find(local); it != firstSeen.end()) {
				if (it->second.handle.get().get() == a_actor) {
					return;
				}
				firstSeen.erase(it);  // the id was another NPC's
			}
			if (firstSeen.size() >= MAX_FIRST_SEEN) {
				std::erase_if(firstSeen, [](const auto& a_entry) {
					const auto ref = a_entry.second.handle.get();
					return !ref || ref->IsDeleted() || ref->GetFormID() != a_entry.first;
				});
				if (firstSeen.size() >= MAX_FIRST_SEEN) {
					firstSeen.clear();
				}
			}
			firstSeen.emplace(local, FirstSeen{ a_actor->GetHandle(), a_at, AtMarker(a_actor) });
		}

		QuestActors::Own OwnFacts(RE::Actor* a_actor, bool a_enemy, bool a_otherSystem)
		{
			return { .enemy = a_enemy, .placed = PlacedOnly(a_actor), .otherSystem = a_otherSystem, .firstAt = FirstSpotOf(a_actor), .at = SpotOf(a_actor), .base = BaseToPlace(a_actor),
				.original = LeveledOriginal(a_actor), .race = RaceForm(a_actor) };
		}

		// A friend's spawn as matched (QuestActors::Theirs), but for keyResolves (KeyAliasHere, asked last: it reads quests).
		QuestActors::Theirs TheirFacts(std::uint32_t a_id, const SpawnBook::Theirs::Copy& a_copy)
		{
			const auto roll = NpcSync::RollOf(a_id);
			const auto npc = RE::TESForm::GetFormByID<RE::TESNPC>(a_copy.spawn.base);
			const auto race = npc ? npc->GetFormRace() : nullptr;
			return { .over = a_copy.dead || a_copy.gone, .sharedAt = { a_copy.spawn.cell, a_copy.spawn.worldspace, a_copy.spawn.x, a_copy.spawn.y, a_copy.spawn.z }, .at = a_copy.at,
				.base = a_copy.spawn.base, .original = roll ? roll->originalBase : 0, .race = race ? race->GetFormID() : 0 };
		}

		// The quest and alias a friend's keyed spawn names, when our game runs that quest as one whose enemies pair
		// (QuestActors::QuestPairs) and the alias holds NPCs (a reference alias or a collection). Nulls otherwise.
		struct AliasHere
		{
			RE::TESQuest*           quest = nullptr;
			const RE::BGSBaseAlias* alias = nullptr;
			QuestActors::AliasKind  kind = QuestActors::AliasKind::kOther;
		};

		AliasHere KeyAliasHere(const Protocol::Spawn& a_spawn)
		{
			if (a_spawn.kind != Protocol::SpawnKind::kQuestActor || a_spawn.quest == 0) {
				return {};
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_spawn.quest);
			if (!quest || !QuestActors::QuestPairs(QuestFactsOf(quest), true)) {
				return {};
			}
			const auto alias = std::ranges::find_if(quest->aliases, [&](const RE::BGSBaseAlias* a_alias) { return a_alias && a_alias->aliasID == a_spawn.alias; });
			const auto kind = alias != quest->aliases.end() ? KindOfAlias(*alias) : QuestActors::AliasKind::kOther;
			return kind != QuestActors::AliasKind::kOther ? AliasHere{ quest, *alias, kind } : AliasHere{};
		}

		// Whether a friend's spawn is our NPC's twin (QuestActors::KeyTwin or SpotTwin): the same quest enemy, made once in
		// each game. Only a friend's live spawn of an NPC (plain or a quest actor; never an encounter's actor, a settler or one
		// our game has no reference of).
		bool IsTwinOf(const QuestActors::Own& a_own, const HeldKeys& a_keys, std::uint32_t a_id, const SpawnBook::Theirs::Copy& a_copy)
		{
			const auto kind = a_copy.spawn.kind;
			if (a_copy.dead || a_copy.gone || !Protocol::IsSpawnRef(a_id) || (kind != Protocol::SpawnKind::kPlain && kind != Protocol::SpawnKind::kQuestActor)) {
				return false;
			}
			const auto facts = TheirFacts(a_id, a_copy);
			if (kind == Protocol::SpawnKind::kQuestActor && a_copy.spawn.quest != 0) {
				if (const auto held = a_keys.Find(a_copy.spawn.quest, a_copy.spawn.alias)) {
					return QuestActors::KeyTwin(a_own, facts, true, held->match);
				}
			}
			// A spawn whose alias keys NPCs here is that alias's to pair (it waits for ours there): never a spot twin.
			return QuestActors::SpotTwin(a_own, facts) && !KeyAliasHere(a_copy.spawn).quest;
		}

		// The key our NPC is reported under (QuestActors::Canonical), or none.
		AliasKey KeyOf(const HeldKeys& a_keys)
		{
			const auto key = QuestActors::Canonical(a_keys.keys);
			return { key.quest, key.alias };
		}

		// ---- Quest aliases whose creature died in the session (QuestAliasDeaths.h; GitHub #771) ---------------------------

		// The server's list, and the aliases whose creature died in our own world since the last load.
		QuestAliasDeaths::Book aliasDeaths;
		// Our creatures held for it: killed quietly (pendingKills, CopyKill::Whose::kAliasDead), never shared. Their deaths
		// are none of our world's own (OnLocalDeath). Forgotten at a load and at the session's end.
		KilledHereBook                    aliasHeld;  // by ID and handle: a freed ID goes to the next creature made (UsedIds.h)
		std::unordered_set<std::uint32_t> aliasWaitNoted;
		std::uint32_t                     aliasHolds = 0, aliasWaits = 0;
		// Our creatures' deaths the session may not have heard, around a lost link.
		QuestAliasDeaths::Kept keptDeaths;
		// Our living creatures, noted while not shared yet and kept once they are, by id and handle (a freed id goes to the next one made): the alias each would be reported dead under (QuestAliasDeaths::ToReport), read
		// at each scan. Whether one is an enemy, which a person's key needs (QuestActors::Keyed), is a question for the living.
		struct Unshared
		{
			std::uint32_t         handle = 0;
			QuestAliasDeaths::Key key;
		};
		constexpr std::size_t                       MAX_ALIAS_UNSHARED = 512;
		std::unordered_map<std::uint32_t, Unshared> aliasUnshared;
		bool                                        sharesHeld = false;  // the dev channel's sharehold (HoldNewShares)
		std::uint32_t                               aliasTold = 0, aliasToldLate = 0;

		std::vector<QuestAliasDeaths::Held> AliasHeldOf(const HeldKeys& a_keys)
		{
			std::vector<QuestAliasDeaths::Held> out;
			out.reserve(a_keys.keys.size());
			for (const auto& key : a_keys.keys) {
				out.push_back({ { key.quest, key.alias }, QuestAliasDeaths::Judged(key.match == QuestActors::Match::kAlias, key.questFlags) });
			}
			return out;
		}

		// The alias a_local would be reported dead under, for its death while it is not shared (OnLocalDeath).
		void NoteUnshared(UsedIds::Reference a_ref, const std::vector<QuestAliasDeaths::Held>& a_keys)
		{
			const auto key = QuestAliasDeaths::ToReport(a_keys);
			if (!key) {
				aliasUnshared.erase(a_ref.id);
				return;
			}
			if (aliasUnshared.size() >= MAX_ALIAS_UNSHARED && !aliasUnshared.contains(a_ref.id)) {
				aliasUnshared.clear();  // the living ones are noted again at the next scan
			}
			aliasUnshared[a_ref.id] = { a_ref.handle, *key };
			keptDeaths.Lives(*key);
		}

		// Whether our living creature, not shared yet, is held back for the session's list (Share): one from a single alias,
		// of a quest the engine runs once (QuestAliasDeaths::Judged), whose creature died in the session, and not in our world
		// since the last load, is killed now as a copy of a dead spawn is (the console's kill, no killer: no XP;
		// Actor::KillImpl +CA00C0, ID 2230339, rewards experience only to a killer that is the player, and it runs the quest's
		// own death events), and is never shared. One from any such alias waits while the list has not come since the welcome
		// or the load. One its quest makes after our kill, with no stage of it waiting here, is shared: the fight still goes on.
		bool HeldForAliasDeath(RE::Actor* a_actor, std::uint32_t a_local, Clock::time_point a_now)
		{
			const UsedIds::Reference self{ a_local, a_actor->GetHandle().get_handle() };
			if (aliasHeld.Is(self)) {
				return true;
			}
			if (a_actor->IsDead(false)) {
				return false;
			}
			const auto keys = AliasHeldOf(KeysOf(a_actor, EnemyOfOurs(a_actor)));
			NoteUnshared(self, keys);
			if (aliasDeaths.Current() && aliasDeaths.Size() == 0) {
				return false;
			}
			const bool stagesWait = std::ranges::any_of(keys, [](const auto& a_held) { return a_held.judged && !QuestSync::Waiting(a_held.key.quest).empty(); });
			switch (aliasDeaths.Judge(keys, stagesWait)) {
			case QuestAliasDeaths::Verdict::kShare:
				return false;
			case QuestAliasDeaths::Verdict::kWait:
				if (aliasWaitNoted.size() >= MAX_BLOCKED_NOTED) {
					aliasWaitNoted.clear();
				}
				if (aliasWaitNoted.insert(a_local).second && ++aliasWaits <= LOGGED) {
					REX::INFO("Spawns: {:08X}, a quest alias's creature, waits for {}", a_local,
						aliasDeaths.Current() ? "its quest's stages still to be set here: one of its alias was killed before it" : "the session's list of the aliases whose creature died");
				}
				return true;
			case QuestAliasDeaths::Verdict::kHold:
				break;
			}
			aliasHeld.Add(self);
			++aliasHolds;
			aliasDeaths.KilledFor(keys, stagesWait);
			const auto dead = aliasDeaths.DeadOf(keys).value_or(QuestAliasDeaths::Key{});
			REX::INFO("Spawns: {:08X} (base {:08X}), our quest {:08X}'s creature from alias {}, is one the session saw die: killed here, not shared", a_local,
				a_actor->GetNPC() ? a_actor->GetNPC()->GetFormID() : 0u, dead.quest, dead.alias);
			pendingKills.Add(a_local, CopyKill::Whose::kAliasDead);
			TryKill(a_local, a_now);
			return true;
		}

		// Our creature died here: when nothing else tells the session so, its alias goes to the server
		// (kReportQuestAliasDeath), so the fight stays won for a game that comes to it later. a_actor may be null (gone).
		void TellUnsharedDeath(std::uint32_t a_local, RE::Actor* a_actor, const QuestAliasDeaths::Fallen& a_fallen)
		{
			std::optional<QuestAliasDeaths::Key> key;
			if (const auto it = aliasUnshared.find(a_local); it != aliasUnshared.end()) {
				if (!a_actor || it->second.handle == a_actor->GetHandle().get_handle()) {
					key = it->second.key;
				}
				aliasUnshared.erase(it);
			}
			// Told by its spawn's own death, maybe into a link the server had dropped; or, with the link down, to nobody. Only one
			// noted in the session: out of it our game can't tell which quests the session shares.
			if (key && !a_fallen.held && !a_fallen.killedForReport && !a_fallen.friends && (!a_fallen.inSession || a_fallen.shared || a_fallen.reported)) {
				keptDeaths.Died(*key, Clock::now());
			}
			if (!QuestAliasDeaths::Reports(a_fallen)) {
				return;
			}
			if (!key && a_actor) {
				// Dead before a scan met it: only a creature's key can still be told (no enemy is asked of the dead).
				const auto keys = KeysOf(a_actor, false);
				key = keys.otherSystem ? std::nullopt : QuestAliasDeaths::ToReport(AliasHeldOf(keys));
			}
			if (!key) {
				return;
			}
			const auto at = a_actor && a_actor->Get3D() ? a_actor->data.location : RE::NiPoint3{};
			outgoing.push_back(Protocol::Encode(Protocol::QuestAliasDeath{ .key = *key, .spawnId = ours.UnansweredIdOf(a_local), .x = at.x, .y = at.y, .z = at.z }));
			keptDeaths.Died(*key, Clock::now());
			if (++aliasTold <= LOGGED) {
				REX::INFO("Spawns: {:08X}, our quest {:08X}'s creature from alias {}, died without being shared: told to the server", a_local, key->quest, key->alias);
			}
		}

		// Whether our game has a living creature in that alias now.
		bool AliasAlive(const QuestAliasDeaths::Key& a_key)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_key.quest);
			const auto ref = quest ? quest->GetAliasedRef(a_key.alias).get() : nullptr;
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			return actor && !actor->IsDead(false);
		}

		// Back in the session, its list heard: the deaths it may not have heard go now. With no place, as our player may have
		// moved on since (the server judges a place by where they are). A live spawn of a friend's stands over each.
		void TellKeptDeaths()
		{
			if (!aliasDeaths.Current()) {
				return;
			}
			for (const auto& key : keptDeaths.Take(Clock::now(), AliasAlive)) {
				outgoing.push_back(Protocol::Encode(Protocol::QuestAliasDeath{ .key = key }));
				if (++aliasToldLate <= LOGGED) {
					REX::INFO("Spawns: our quest {:08X}'s creature from alias {} died around the lost link: told to the server now", key.quest, key.alias);
				}
			}
		}

		// ---- Random encounters (Encounters.h) ----------------------------------------------------------------------------

		// The quests a story manager quest node lists (BGSStoryManagerQuestNode::children): the ones the story manager
		// starts on an event, every random encounter among them. Gathered once from the data handler, as first asked;
		// empty when it could not be (the nodes not loaded yet), and then no test.
		std::unordered_set<std::uint32_t> storyQuests;
		bool                              storyQuestsGathered = false;

		void GatherStoryQuests()
		{
			if (storyQuestsGathered) {
				return;
			}
			if (const auto handler = RE::TESDataHandler::GetSingleton()) {
				for (const auto node : handler->GetFormArray<RE::BGSStoryManagerQuestNode>()) {
					if (!node) {
						continue;
					}
					for (const auto quest : node->children) {
						if (quest) {
							storyQuests.insert(quest->GetFormID());
						}
					}
				}
				storyQuestsGathered = !storyQuests.empty();
			}
		}

		// Whether the story manager starts a_quest: a quest node lists it, which decides. Nothing when no node could be
		// read: the quest's event decides then (Encounters::IsStoryEvent).
		std::optional<bool> StoryStarts(const RE::TESQuest* a_quest)
		{
			GatherStoryQuests();
			if (storyQuests.empty()) {
				return std::nullopt;
			}
			return storyQuests.contains(a_quest->GetFormID());
		}

		// Whether a quest is a random encounter here (Encounters::IsEncounter: misc, named so, and the story manager starts it).
		bool IsEncounterQuest(const RE::TESQuest* a_quest)
		{
			const char* name = a_quest->formEditorID.c_str();
			return name && Encounters::IsEncounter(a_quest->data.questType, StoryStarts(a_quest), a_quest->eventID, name);
		}

		// The encounter quest whose alias created our NPC (IsEncounterQuest), running here or not (the caller asks:
		// QuestRunningHere), and that alias. Quest 0 when it is no encounter's: an alias that found an NPC of ours rather
		// than making it (a settler) names nothing.
		AliasKey EncounterOf(RE::Actor* a_actor)
		{
			const auto aliases = a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
			if (!aliases) {
				return {};
			}
			const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
			for (const auto& entry : aliases->aliasArray) {
				if (!entry.quest || !entry.alias || entry.alias->owningQuest != entry.quest || static_cast<std::uint16_t>(entry.alias->fillType) != QuestActors::FILL_CREATED ||
					entry.alias->aliasID > 0xFFFF) {
					continue;
				}
				if (IsEncounterQuest(entry.quest)) {
					return { entry.quest->GetFormID(), static_cast<std::uint16_t>(entry.alias->aliasID) };
				}
			}
			return {};
		}

		// Where our run of the encounter a_quest is, by its references (Encounters::MarksOf, for Book::OursMarked): the
		// reference its alias filled from the story event holds (RETriggerScript sends the trigger itself: REAssaultSC02's
		// TRIGGER), then what its other aliases hold that is no actor and no reference its own start made (the markers
		// found near the trigger: CenterMarker, Attacker01Marker, Defender01Marker...). None without a trigger.
		std::vector<RemoteEdits::Spot> EncounterMarks(std::uint32_t a_quest)
		{
			const auto quest = a_quest != 0 ? RE::TESForm::GetFormByID<RE::TESQuest>(a_quest) : nullptr;
			if (!quest) {
				return {};
			}
			std::optional<RemoteEdits::Spot> trigger;
			std::vector<RemoteEdits::Spot>   markers;
			for (const auto alias : quest->aliases) {
				if (!alias || alias->fillType == QuestActors::FILL_CREATED) {
					continue;
				}
				const char* type = alias->QType().c_str();
				if (!type || std::string_view{ type } != RE::BGSRefAlias::TYPE) {
					continue;
				}
				const auto ref = quest->GetAliasedRef(alias->aliasID).get();
				if (!ref || ref->IsDeleted() || ref->As<RE::Actor>() || !ref->GetParentCell()) {
					continue;
				}
				const auto at = SpotOf(ref.get());
				if (!trigger && static_cast<std::uint16_t>(alias->fillType) == QuestStartRules::FILL_FROM_EVENT) {
					trigger = at;
				} else {
					markers.push_back(at);
				}
			}
			return Encounters::MarksOf(trigger, markers);
		}

		// Whether an alias of a_quest holding a_ref made it: one that creates its reference, or any alias of a radiant whose
		// script places its actors (RadiantSync::PlacesByScript: Nuka-World's cache jobs) holding an actor made at runtime.
		bool MadeByAlias(std::uint16_t a_fillType, std::uint32_t a_quest, std::uint32_t a_ref)
		{
			const bool created = a_fillType == QuestActors::FILL_CREATED;
			return RadiantRules::MadeByQuest(created, !created && RadiantSync::PlacesByScript(a_quest), Protocol::IsSpawnRef(a_ref));
		}

		// The quests whose own start made our NPC (an alias of theirs that creates its reference holds it, or a radiant's
		// that places its actors by script: MadeByAlias), to a_fn(quest id). An alias the quest's script forced onto it, or
		// that its conditions filled with it, doesn't count otherwise: the NPC is some other quest's, or a settler's, and
		// that quest's stop never deletes it.
		template <class Fn>
		void ForCreators(RE::Actor* a_actor, Fn&& a_fn)
		{
			const auto aliases = a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
			if (!aliases) {
				return;
			}
			const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
			for (const auto& entry : aliases->aliasArray) {
				if (entry.quest && entry.alias && entry.alias->owningQuest == entry.quest &&
					MadeByAlias(static_cast<std::uint16_t>(entry.alias->fillType), entry.quest->GetFormID(), a_actor->GetFormID())) {
					a_fn(entry.quest->GetFormID());
				}
			}
		}

		// Whether the quest's own start made our NPC (ForCreators): an alias of a_quest that makes its reference (an
		// encounter's, an attack's Attackers collection, a radiant's).
		bool CreatedBy(RE::Actor* a_actor, std::uint32_t a_quest)
		{
			bool created = false;
			ForCreators(a_actor, [&](std::uint32_t a_creator) { created = created || a_creator == a_quest; });
			return created;
		}

		// The radiant quest whose alias created our NPC, when our game follows a friend's run of it whose actors are theirs
		// (RadiantSync::FollowsActors: a courser, a patrol made at runtime in each game): ours of it is not what stands there,
		// and is removed as it comes (Share). 0 otherwise.
		std::uint32_t FollowedRadiantOf(RE::Actor* a_actor)
		{
			std::uint32_t out = 0;
			ForCreators(a_actor, [&](std::uint32_t a_creator) {
				if (out == 0 && (RadiantSync::FollowsActors(a_creator) || PlacedScenes::FollowsActors(a_creator))) {
					out = a_creator;
				}
			});
			return out;
		}

		// The radiant quest whose own start made our NPC, when our game's own run of it is shared with its actors the ones
		// standing in every game (RadiantSync::SharesActors: once the job is given, not on offer): ours to share from the
		// moment it stands, calm or fighting (a squire or a scribe walking with our player, a restrained synth, an assault's
		// defenders before it starts), as a random encounter's actors are. 0 otherwise.
		std::uint32_t OwnedRadiantOf(RE::Actor* a_actor)
		{
			std::uint32_t out = 0;
			ForCreators(a_actor, [&](std::uint32_t a_creator) {
				if (out == 0 && (RadiantSync::SharesActors(a_creator) || PlacedScenes::SharesActors(a_creator))) {
					out = a_creator;
				}
			});
			return out;
		}

		// Friends' encounter spawns as the book judges them: where their game had each as it was shared (its encounter's
		// spot) and where their game has it now (its states), its number in the server's order, and whether it is over.
		// One whose encounter ended is shared on plain (Add), and is no encounter spawn here any more (Encounters::TheirsOf).
		// Each of its quest's kind in our game's files (Encounters::KindOf): only one of our run's kind collides with it.
		Encounters::Kind EncounterKind(std::uint32_t a_quest)
		{
			const auto  quest = a_quest != 0 ? RE::TESForm::GetFormByID<RE::TESQuest>(a_quest) : nullptr;
			const char* name = quest ? quest->formEditorID.c_str() : nullptr;
			return name ? Encounters::KindOf(name) : Encounters::Kind::kUnknown;
		}

		// Friends' encounter spawns as the book judges them: each of its quest's kind, whether its actor is a named character
		// (one of it in the world: our run of its encounter gives way to an earlier one anywhere in the place), and when it came.
		std::vector<Encounters::Theirs> TheirEncounters()
		{
			auto out = Encounters::TheirsOf(theirs, theirSeq, EncounterKind);
			for (auto& one : out) {
				const auto copy = theirs.Find(one.spawnId);
				const auto npc = copy ? RE::TESForm::GetFormByID<RE::TESNPC>(copy->spawn.base) : nullptr;
				one.unique = npc && npc->IsUnique();
				if (const auto heard = theirHeard.find(one.spawnId); heard != theirHeard.end()) {
					one.heard = heard->second;
				}
			}
			return out;
		}

		// Friends' live spawns our book holds as the host's game's settlers (SettlerSpawns.h), for the dev line.
		std::size_t TheirSettlers()
		{
			std::size_t count = 0;
			for (const auto id : theirs.Ids()) {
				const auto copy = theirs.Find(id);
				count += copy && SettlerSpawns::IsSettler(copy->spawn.kind) && !copy->dead && !copy->gone;
			}
			return count;
		}

		const char* QuestName(std::uint32_t a_quest)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			const char* name = quest ? quest->formEditorID.c_str() : nullptr;
			return name ? name : "";
		}

		// The quest by its form ID, when it is an encounter quest in our game's files (Encounters::IsEncounter): a friend's
		// word for a spawn's kind is taken only then.
		RE::TESQuest* EncounterQuestHere(std::uint32_t a_quest)
		{
			const auto quest = a_quest != 0 ? RE::TESForm::GetFormByID<RE::TESQuest>(a_quest) : nullptr;
			return quest && IsEncounterQuest(quest) ? quest : nullptr;
		}

		// Whether our own game runs that quest now.
		bool QuestRunningHere(std::uint32_t a_quest)
		{
			const auto quest = a_quest != 0 ? RE::TESForm::GetFormByID<RE::TESQuest>(a_quest) : nullptr;
			return quest && (quest->data.flags & QuestActors::QUEST_RUNNING) != 0;
		}

		// Our player is in a conversation or a scene: no encounter of ours is stopped meanwhile (a stop deletes every actor
		// of the run, the speaker among them, whichever of them the scan is looking at).
		bool PlayerInTalk()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return NpcSync::TalkingTo() != 0 || OpenMenus::Open(OpenMenus::Menu::kDialogue) || (player && player->GetCurrentScene() != nullptr);
		}

		// Our run of an encounter gives way to a friend's that was first at the spot: stopped through the quest's own stop
		// (what REScript does on REParent's cleanup), its actors removed, and our copies of theirs are placed. Booked here,
		// done in Frame (StopPending), outside the actor scan that found it.
		void StopEncounter(std::uint32_t a_quest, const Encounters::Rival& a_rival, Clock::time_point a_now)
		{
			encounters.Stopped(a_quest, a_now);
			if (!std::ranges::contains(pendingStops, a_quest, &PendingStop::quest)) {
				pendingStops.push_back({ a_quest, a_now });
			}
			++encountersStopped;
			REX::INFO("Encounters: our {:08X} '{}' is stopped: player {}'s encounter {:08X} '{}' (their {:08X}) already runs {:.0f} units from it, and was first{}", a_quest, QuestName(a_quest), a_rival.player,
				a_rival.quest, QuestName(a_rival.quest), a_rival.spawnId, a_rival.distance,
				a_rival.same ? " (the same encounter there, or its named character anywhere: ours gives way whatever its window)" : "");
		}

		// An actor of a run of ours we stopped (a_quest, for the log) is removed: disabled now and deleted a moment later
		// (RemotePlayers' graveyard, as our copies go), never offered meanwhile (Leaving); one shared already is released as
		// the scan stops seeing it, and the friends' copies go. The quest's own stop deletes what its aliases created only
		// as REScript's cleanup runs with the player far away: stopped at the spot it left a travelling group's three dogs
		// alive and a corpse standing (the rig, 0.14.0), which were then shared as a fight's spawns beside the friend's
		// encounter that had won the spot, so both games showed two sets.
		void RemoveActor(RE::Actor* a_actor, std::uint32_t a_quest)
		{
			const auto local = a_actor->GetFormID();
			if (!Protocol::IsSpawnRef(local) || theirs.IdOf(local) != 0 || a_actor->IsDeleted() || Leaving(local) || NpcSync::IsOurCompanion(a_actor)) {
				return;
			}
			if (leaving.size() >= MAX_LEAVING) {
				std::erase_if(leaving, [](const auto& a_entry) { return !a_entry.second.get(); });
			}
			if (leaving.size() < MAX_LEAVING) {
				leaving[local] = a_actor->GetHandle();
			}
			RemotePlayers::Discard(a_actor->GetHandle(), Clock::now());
			++actorsRemoved;
			OurActs::Note(local, OurActs::By::kEncounters, OurActs::Act::kRemoved);
			if (actorsRemoved <= LOGGED) {
				REX::INFO("Encounters: {:08X} '{}', {}an actor of our stopped {:08X} '{}', is removed{}", local, NpcNaming::LogName(a_actor), a_actor->IsDead(false) ? "the corpse of " : "", a_quest, QuestName(a_quest),
					ours.Shares(local) ? "; its spawn is released as it goes" : "");
			}
		}

		// Every actor the quest's created aliases hold, loaded or not, and every loaded one whose alias array still names it
		// (alive or dead), for a_out: what a stop of its run removes (StopPending, RunActors).
		void GatherRunActors(std::uint32_t a_quest, std::vector<Removal>& a_out)
		{
			if (const auto form = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest)) {
				const bool byScript = RadiantSync::PlacesByScript(a_quest);
				for (const auto alias : form->aliases) {
					if (!alias || (alias->fillType != QuestActors::FILL_CREATED && !byScript)) {
						continue;
					}
					const char* type = alias->QType().c_str();
					if (!type || std::string_view{ type } != RE::BGSRefAlias::TYPE) {
						continue;
					}
					const auto ref = form->GetAliasedRef(alias->aliasID).get();
					const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
					if (actor && MadeByAlias(static_cast<std::uint16_t>(alias->fillType), a_quest, actor->GetFormID())) {
						a_out.push_back({ actor->GetHandle(), a_quest });
					}
				}
			}
			if (const auto lists = RE::ProcessLists::GetSingleton()) {
				for (const auto& handle : lists->highActorHandles) {
					const auto ptr = handle.get();
					if (const auto actor = ptr.get(); actor && CreatedBy(actor, a_quest)) {
						a_out.push_back({ actor->GetHandle(), a_quest });
					}
				}
			}
		}

		// The runs booked for a stop are stopped: their actors first, gathered before any is touched (a removal must not
		// change a list under its walk), then the quest. Every actor the quest's created aliases hold, loaded or not (one
		// out of the high process list is in no walk of the loaded ones, and once the stop clears the aliases nothing
		// tells it from any NPC: hostile, it would be shared as a fight's spawn beside the friend's encounter); every
		// loaded one whose alias array still names the quest, alive or dead. The book's actors of the run (seen before the
		// stop) go too, each by the handle the scan saw it under (its id alone could name another NPC by now), and so do
		// the actors of stopped runs the scan saw since, while their quest did not run (pendingRemovals: a fresh roll of
		// the same quest within STOPPED_FOR runs again, and its actors are nobody's to remove). RemoveActor leaves a
		// friend's copy and our companion alone, whatever holds them. A run is stopped only once its start is done with
		// its actors (Encounters::StopDue, as the follow removals wait: RemoveFollowed); until then none of its actors is
		// touched, and none is offered (the book has the run stopped).
		void StopPending()
		{
			std::vector<Removal> removals;
			const auto           lists = RE::ProcessLists::GetSingleton();
			// The sweeps' loaded actors (their quest runs on; what its aliases hold of them is theirs to drop).
			for (const auto quest : pendingSweeps) {
				if (lists) {
					for (const auto& handle : lists->highActorHandles) {
						const auto ptr = handle.get();
						if (const auto actor = ptr.get(); actor && CreatedBy(actor, quest)) {
							removals.push_back({ actor->GetHandle(), quest });
						}
					}
				}
			}
			pendingSweeps.clear();
			// The stops due now (Encounters::StopDue: the start that made the run's actors done with them); the others wait,
			// their actors and the book's doomed ones of them untouched meanwhile (held).
			const auto                 now = Clock::now();
			std::vector<std::uint32_t> due, held;
			std::erase_if(pendingStops, [&](PendingStop& a_stop) {
				const auto form = RE::TESForm::GetFormByID<RE::TESQuest>(a_stop.quest);
				const bool startDone = !form || Encounters::StartDone(form->data.flags, form->promoteTask.get() != nullptr);
				if (!Encounters::StopDue(startDone, now - a_stop.since)) {
					if (!std::exchange(a_stop.waited, true) && ++stopsWaited <= LOGGED) {
						REX::INFO("Encounters: our {:08X} '{}' waits to stop until its start is done (the quest's start or its references' promotion is under way)", a_stop.quest,
							QuestName(a_stop.quest));
					}
					held.push_back(a_stop.quest);
					return false;
				}
				if (a_stop.waited && stopsWaited <= LOGGED) {
					REX::INFO("Encounters: our {:08X} '{}' stops now (after {} ms{})", a_stop.quest, QuestName(a_stop.quest),
						std::chrono::duration_cast<std::chrono::milliseconds>(now - a_stop.since).count(), startDone ? "" : "; its start still under way, past the limit");
				}
				due.push_back(a_stop.quest);
				return true;
			});
			for (const auto quest : due) {
				GatherRunActors(quest, removals);
			}
			const auto doomed = encounters.TakeDoomed(held);
			for (const auto& one : doomed) {
				if (const auto it = encounterActors.find(one.local); it != encounterActors.end()) {
					removals.push_back({ it->second, one.quest });
				}
			}
			for (const auto& removal : removals) {
				const auto ref = removal.handle.get();
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor) {
					continue;
				}
				// One that died in the run (met alive, a corpse now) stays, with its loot and its death: a run hurt or past its
				// window may give way to an earlier run of the same encounter after its fight began (Book::KeepsCorpse).
				if (Encounters::Book::KeepsCorpse(doomed, removal.quest, actor->GetFormID(), actor->IsDead(false))) {
					if (++corpsesKept <= LOGGED) {
						REX::INFO("Encounters: {:08X}, a corpse of our stopped {:08X} '{}', stays: it died in the run (its loot and its death are a fight's that happened)", actor->GetFormID(),
							removal.quest, QuestName(removal.quest));
					}
					continue;
				}
				RemoveActor(actor, removal.quest);
			}
			for (const auto quest : due) {
				ConsoleQueue::Run(std::format("stopquest {:08X}", quest));
				OurActs::Note(quest, OurActs::By::kEncounters, OurActs::Act::kStopped);
				NpcSync::CountCommands(1);
			}
			for (const auto& removal : pendingRemovals) {
				if (std::ranges::contains(held, removal.quest)) {
					continue;  // its stop waits: the scan asks again while the quest does not run
				}
				if (const auto ref = removal.handle.get(); ref && ref->As<RE::Actor>()) {
					RemoveActor(ref->As<RE::Actor>(), removal.quest);
				}
			}
			pendingRemovals.clear();
		}

		// The encounter quests running here as the session's first in-world frame comes, or the first after a load: settled
		// in the book, never stopped for a friend's (Encounters::Book::Settle). Every run seen after this is fresh. Back
		// within Encounters::AWAY_LIMIT of a link failure, the book's runs are as they were, and what it has not met began
		// while we were out: fresh, not settled.
		void SettleRunning(Clock::time_point a_now)
		{
			settleRuns = false;
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return;
			}
			GatherStoryQuests();
			std::vector<std::uint32_t> running;
			for (const auto quest : handler->GetFormArray<RE::TESQuest>()) {
				const char* name = quest ? quest->formEditorID.c_str() : nullptr;
				if (!name || (quest->data.flags & QuestActors::QUEST_RUNNING) == 0 || !Encounters::IsEncounterName(name)) {
					continue;
				}
				if (IsEncounterQuest(quest)) {
					running.push_back(quest->GetFormID());
				} else if (quest->data.questType == Encounters::QUEST_TYPE_MISC) {
					// The system's bookkeeping (REFactionShared), running from the game's start: named like one, no encounter.
					// Whether a story node lists it, and what the game holds in its event field, are logged, so the rule and its
					// fallback can be checked against them (a node lists a real encounter, whose event is a word such as SCPT).
					REX::INFO("Encounters: {:08X} '{}' runs, named like an encounter, but the story manager does not start it (its event reads {:08X}, a story node {} it): not one", quest->GetFormID(), name,
						quest->eventID, storyQuests.contains(quest->GetFormID()) ? "lists" : "does not list");
				}
			}
			const auto left = encounters.LeftAt();
			const auto met = encounters.Settle(running, a_now);
			REX::INFO("Encounters: the story manager's quest nodes list {} quests{}", storyQuests.size(), storyQuests.empty() ? " (none read: the quest's event alone tells an encounter)" : "");
			const auto namesOf = [](const std::vector<std::uint32_t>& a_quests) {
				std::string names;
				for (const auto quest : a_quests) {
					names += std::format("{}{:08X} '{}'", names.empty() ? "" : ", ", quest, QuestName(quest));
				}
				return names;
			};
			if (!met.settled.empty()) {
				REX::INFO("Encounters: {} already running as the session's world came up, settled (never stopped for a friend's): {}", met.settled.size(), namesOf(met.settled));
			}
			if (left) {
				const auto away = std::chrono::duration_cast<std::chrono::milliseconds>(a_now - *left).count();
				if (met.rejoin) {
					REX::INFO("Encounters: back in a session {} ms after we last heard one: {} run{} of ours kept as they were (windows counting only the time in a session){}{}", away,
						encounters.Size() - met.fresh.size(), encounters.Size() - met.fresh.size() == 1 ? "" : "s",
						met.fresh.empty() ? "" : std::format("; {} begun while we were out, fresh (judged against the session's spawns, not settled): ", met.fresh.size()), namesOf(met.fresh));
				} else {
					REX::INFO("Encounters: in a session {} ms after we last heard one, past the limit for a rejoin: what runs is settled, as at a session's start", away);
				}
			}
		}

		// Our runs whose quest no longer runs here (it stopped, by its own script or ours) are over for the book, and the
		// actors of an ended run still standing and shared are shared on plain: reported again under their ids with no
		// quest (Protocol::SpawnKind::kPlain), which the server passes on and the friends' copies take as they stand, so
		// no game counts an encounter as running at their spot (a radstag whose encounter had ended made a friend's game
		// stop five runs near it: the rig, 0.14.0). Not those of a run we stopped: removed (StopPending), not shared on.
		void CheckRuns(Clock::time_point a_now)
		{
			if (a_now - runsChecked < RUNS_CHECK) {
				return;
			}
			runsChecked = a_now;
			for (const auto quest : encounters.Quests()) {
				if (!QuestRunningHere(quest)) {
					encounters.OursOver(quest);
					++encountersOver;
					if (encountersOver <= LOGGED) {
						REX::INFO("Encounters: our {:08X} '{}' is over: its quest no longer runs; its actors still standing are shared on as plain spawns", quest, QuestName(quest));
					}
				}
			}
			// Our runs kept through a link failure (or met running as we came back) are judged here too, by the book's record
			// of them, not only as the scan looks at one of their living actors: a run whose actors all died before the
			// failure offers nothing afresh, and stood beside the friend's run of the same encounter rolled at its spot while
			// we were out (Encounters::Book::Rejoined). The holds count as in the scan.
			if (!settleRuns) {
				std::optional<std::vector<Encounters::Theirs>> theirRuns;  // gathered once, only when a run is to be judged
				const Encounters::Holds                        holds{ .unsettled = false, .talking = PlayerInTalk() };
				for (const auto quest : encounters.Rejoined(a_now)) {
					if (!QuestRunningHere(quest) || std::ranges::contains(pendingStops, quest, &PendingStop::quest)) {
						continue;
					}
					if (!theirRuns) {
						theirRuns = TheirEncounters();
					}
					if (const auto rival = encounters.RivalOf(quest, *theirRuns, a_now, holds)) {
						if (++rejoinStops <= LOGGED) {
							REX::INFO("Encounters: our {:08X} '{}', kept through the link failure, is judged by its record (none of its actors need be alive or loaded)", quest, QuestName(quest));
						}
						StopEncounter(quest, *rival, a_now);
					}
				}
			}
			encounters.Expire(a_now);
			shareSettle.Expire(a_now);
			std::erase_if(encounterActors, [](const auto& a_entry) {
				const auto ref = a_entry.second.get();
				return !ref || ref->GetFormID() != a_entry.first;
			});
			for (auto it = offeredEncounter.begin(); it != offeredEncounter.end();) {
				const auto [id, quest] = *it;
				const auto local = ours.LocalOf(id);  // 0 until granted: looked at again once it is
				if (local == 0 || QuestRunningHere(quest) || encounters.IsStopped(quest, a_now)) {
					++it;
					continue;
				}
				// Loaded (its 3D in), so the scan still sees it: one unloaded is being let go of (NpcSync's release), and a
				// report of it now would race the release and leave the server a spawn nobody runs. It is let go of here too.
				const auto actor = SaveGuard::LookUp<RE::Actor>(local);
				if (actor && !actor->IsDead(false) && !actor->IsDeleted() && !actor->IsDisabled() && actor->GetParentCell() && actor->Get3D()) {
					const auto base = BaseToPlace(actor);
					const auto at = SpotOf(actor);
					if (base != 0 && Placeable(at)) {
						outgoing.push_back(Protocol::Encode(Protocol::Spawn{ 0, id, base, at.cell, at.worldspace, at.x, at.y, at.z, Protocol::FiniteOr(actor->data.angle.z, 0.0f), 0, 0, Protocol::SpawnKind::kPlain },
							Protocol::MessageType::kReportSpawn));
						++sharedOn;
						if (sharedOn <= LOGGED) {
							REX::INFO("Encounters: {:08X}, shared as {:08X}, is shared on plain: its encounter {:08X} '{}' is over", local, id, quest, QuestName(quest));
						}
					}
				}
				calmOffered.erase(id);
				it = offeredEncounter.erase(it);
			}
			std::erase_if(calmOffered, [&](std::uint32_t a_id) { return !offeredEncounter.contains(a_id); });
		}

		// Our NPCs that could be a friend's spawn's twin, and the one that pairs with it now (QuestActors::Pick).
		struct PairCandidate
		{
			RE::NiPointer<RE::TESObjectREFR> ref;                // ours to pair (or to let go of its spawn first: yield)
			bool                             oursThere = false;  // an NPC of ours stands for theirs: no copy beside it meanwhile
			bool                             pairs = false;      // ref pairs now (their spawn near our player)
			bool                             yield = false;      // ref is shared by us: its spawn goes first (QuestActors::Yields)
			bool                             spot = false;       // ref is a spot twin (QuestActors::SpotTwin)
			std::uint32_t                    holder = 0;         // the first of ours that stands for theirs (oursThere)
			QuestActors::Held                held = QuestActors::Held::kNot;  // ... why it does not pair
		};

		// Our NPCs a friend's spawn could be the twin of: those its alias holds here (a collection's from the loaded actors,
		// whose alias arrays name it), or for one whose alias keys nothing here, those our game first saw within SPOT_TWIN of
		// where theirs was shared.
		std::vector<RE::NiPointer<RE::TESObjectREFR>> TwinsSought(const SpawnBook::Theirs::Copy& a_copy, const AliasHere& a_alias)
		{
			std::vector<RE::NiPointer<RE::TESObjectREFR>> out;
			if (a_alias.quest && a_alias.kind == QuestActors::AliasKind::kRef) {
				if (auto ref = a_alias.quest->GetAliasedRef(a_copy.spawn.alias).get()) {
					out.push_back(std::move(ref));
				}
			} else if (a_alias.quest) {
				const auto lists = RE::ProcessLists::GetSingleton();
				if (!lists) {
					return out;
				}
				for (const auto& handle : lists->highActorHandles) {
					auto       ptr = handle.get();
					const auto actor = ptr.get();
					const auto aliases = actor && Protocol::IsSpawnRef(actor->GetFormID()) && actor->extraList ? actor->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
					if (!aliases) {
						continue;
					}
					bool                     holds = false;
					const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
					for (const auto& entry : aliases->aliasArray) {
						holds = holds || (entry.quest == a_alias.quest && entry.alias == a_alias.alias);
					}
					if (holds) {
						out.push_back(RE::NiPointer<RE::TESObjectREFR>(actor));
					}
				}
			} else {
				const RemoteEdits::Spot sharedAt{ a_copy.spawn.cell, a_copy.spawn.worldspace, a_copy.spawn.x, a_copy.spawn.y, a_copy.spawn.z };
				for (const auto& [local, seen] : firstSeen) {
					if (RemoteEdits::Within(RemoteEdits::Distance(seen.at, sharedAt), QuestActors::SPOT_TWIN)) {
						if (auto ref = seen.handle.get(); ref && ref->GetFormID() == local) {
							out.push_back(std::move(ref));
						}
					}
				}
			}
			return out;
		}

		PairCandidate CandidateFor(std::uint32_t a_id, const SpawnBook::Theirs::Copy& a_copy, const RemoteEdits::Spot& a_us)
		{
			PairCandidate out;
			if (a_copy.dead || a_copy.gone) {
				return out;
			}
			const auto alias = KeyAliasHere(a_copy.spawn);
			const auto questFacts = alias.quest ? QuestFactsOf(alias.quest) : QuestActors::Quest{};
			const bool theirsKeyed = a_copy.spawn.kind == Protocol::SpawnKind::kQuestActor;
			std::vector<RE::NiPointer<RE::TESObjectREFR>> refs;
			std::vector<QuestActors::Candidate>           candidates;
			const bool near = RemoteEdits::Within(RemoteEdits::Distance(a_copy.at, a_us), SpawnBook::PLACE_RANGE);
			for (auto& ref : TwinsSought(a_copy, alias)) {
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				const auto local = actor ? actor->GetFormID() : 0;
				// Ours (a copy of a friend's is not), alive and switched on. One still switched off here stands for nothing: the
				// quest's script switches each game's own on as its own player comes (Min00's waves as its player leaves the
				// museum's roof), and a friend whose game has not yet would see none of the owner's raiders at all, held back for
				// ours; a copy is placed, and goes once ours is switched on and pairs with theirs.
				if (!actor || !Protocol::IsSpawnRef(local) || actor->IsDeleted() || actor->IsDead(false) || actor->IsPlayerRef() || actor->IsDisabled()) {
					continue;
				}
				const auto copyOf = theirs.IdOf(local);
				const bool pairedHere = copyOf != 0 && paired.contains(copyOf);
				if (copyOf != 0 && !pairedHere) {
					continue;  // our copy of another friend's spawn
				}
				if (MadeCompanions::Is(MadeFactsOf(actor, nullptr))) {
					// A companion made at run time (MadeCompanions.h) is its player's own: a friend's robot of the same build is
					// another robot, never its twin (the rig, 2026-12-17: a robot built beside a friend's paired with it).
					continue;
				}
				if (pairedHere && copyOf == a_id) {
					return out;  // paired with this one already (UpdatePaired)
				}
				const bool enemy = EnemyOfOurs(actor);
				const auto keys = KeysOf(actor, enemy);
				const auto own = OwnFacts(actor, enemy, keys.otherSystem);
				QuestActors::Candidate c{ .twin = IsTwinOf(own, keys, a_id, a_copy), .paired = pairedHere, .exact = QuestActors::SameNpc(own, TheirFacts(a_id, a_copy)) };
				// A calm NPC of a quest whose calm creatures pair stands for their spawn as before (no copy beside it), though
				// it pairs only once it is a creature or an enemy here (Keyed). An enemy that is no twin of theirs (another NPC,
				// or standing elsewhere) does not: a copy of theirs is placed beside it.
				const bool standsFor = c.twin || (!enemy && alias.quest && alias.kind == QuestActors::AliasKind::kRef && QuestActors::QuestPairs(questFacts, false));
				if (!standsFor) {
					continue;
				}
				c.ready = actor->Get3D() && actor->GetParentCell() && !Puppets::IsPuppet(actor) && !Puppets::IsRegistered(actor) && !SaveGuard::Placed(actor) &&
				          !NpcSync::IsOurCompanion(actor) && !Leaving(local);
				c.shared = ours.Shares(local);
				const bool ownGranted = ours.IdOf(local) != 0;
				c.yields = ownGranted && QuestActors::Yields(reportedKeyed.contains(local), LocalPlayer(), theirsKeyed, a_copy.spawn.playerId);
				c.at = SpotOf(actor);
				// One reported and not answered yet stands for theirs too (it will be refused as its twin, or settled once granted);
				// one granted that keeps its spawn does not: their game lets go of theirs, and its copy is placed meanwhile.
				const bool stands = !c.paired && (!c.shared || !ownGranted || c.yields);
				if (stands && !out.oursThere) {
					out.holder = local;
					out.held = QuestActors::WhyHeld(c, a_copy.at, near);
				}
				out.oursThere = out.oursThere || stands;
				refs.push_back(ref);
				candidates.push_back(c);
			}
			const auto pick = QuestActors::Pick(candidates, a_copy.at);
			if (pick < candidates.size()) {
				out.ref = refs[pick];
				out.yield = candidates[pick].shared;
				out.spot = !alias.quest;
				out.pairs = near;
				out.holder = out.ref->GetFormID();
				out.held = QuestActors::WhyHeld(candidates[pick], a_copy.at, near);
			}
			return out;
		}

		void Unpair(std::uint32_t a_id, std::string_view a_why)
		{
			const auto it = paired.find(a_id);
			if (it == paired.end()) {
				return;
			}
			const auto copy = theirs.Find(a_id);
			NpcSync::DropMirror(a_id);  // its AI is its own again (Puppets::ReleaseNpc)
			// The owner's roll, level and factions NpcSync made ours while paired go: ours is our game's again, and saved so.
			const auto ref = it->second.get();
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (const auto own = pairedOwn.find(a_id); own != pairedOwn.end()) {
				if (actor && !actor->IsDeleted() && copy && actor->GetFormID() == copy->local) {
					const auto now = Rolls::ReadOurs(actor, true);
					const auto plan = NpcRoll::Decide(now, own->second, [&](std::uint32_t a_npc) { return Rolls::ReachOf(now.originalBase).Has(a_npc); });
					if (plan.Any()) {
						Rolls::Apply(actor, own->second, plan);
						++rollsRestored;
					}
				}
				pairedOwn.erase(own);
			}
			paired.erase(it);
			if (copy) {
				REX::INFO("Spawns: {:08X}, our quest's creature paired with player {}'s {:08X}, is our game's alone again: {}", copy->local, copy->spawn.playerId, a_id, a_why);
			}
			theirs.Unplaced(a_id);
			++unpairs;
		}

		void Discard(std::uint32_t a_id, bool a_corpseStays = true);

		// A friend's live spawn not paired (a quest actor, or a plain one that may be a spot twin): our twin of it paired with
		// it (true), or held back from a copy while ours stands for it (true: nothing to place), or neither (false: as for any
		// spawn; with our player not yet on the quest, its creatures' unique base places no copy, BaseOk). A copy placed of
		// it goes once our game has its own twin there (true), which is paired next. Ours shared already lets go of its
		// spawn first when it ranks below theirs (QuestActors::Yields: Share gives no id for it, so NpcSync releases it), and
		// pairs once the server has dropped it.
		bool PairOrHold(std::uint32_t a_id, const SpawnBook::Theirs::Copy& a_copy, const RemoteEdits::Spot& a_us, Clock::time_point a_now)
		{
			auto& look = pairLooked[a_id];
			if (look.at != Clock::time_point{} && a_now - look.at < PAIR_LOOK) {
				return look.oursThere && a_copy.local == 0;
			}
			PERF_SCOPE("SpawnPairs");  // the look at each friend's spawn once a second, apart: a wave's come in one frame
			look.at = a_now;
			const auto candidate = CandidateFor(a_id, a_copy, a_us);
			look.oursThere = candidate.oursThere;
			look.holder = candidate.holder;
			look.held = candidate.held;
			const bool keyed = a_copy.spawn.kind == Protocol::SpawnKind::kQuestActor;
			const auto named = keyed ? std::format("quest {:08X} alias {}", a_copy.spawn.quest, a_copy.spawn.alias) : std::string{ "no alias (a spot twin)" };
			if (look.oursThere && a_copy.local != 0) {
				REX::INFO("Spawns: our game has its own twin of player {}'s {:08X} ({}) now; our copy {:08X} of it goes, and ours pairs with it", a_copy.spawn.playerId, a_id, named,
					a_copy.local);
				Discard(a_id);
				look.at = {};  // looked at again next frame
				return true;
			}
			if (!candidate.ref || !candidate.pairs || a_copy.local != 0) {
				return look.oursThere && a_copy.local == 0;
			}
			const auto local = candidate.ref->GetFormID();
			if (candidate.yield) {
				if (const auto [it, fresh] = yielding.try_emplace(local, Yield{ a_id, a_now }); fresh || it->second.theirs != a_id) {
					it->second = { a_id, a_now };
					++yields;
					REX::INFO("Spawns: {:08X}, ours shared as {:08X}, is the twin of player {}'s {:08X} ({}), which outranks it: ours lets go of its spawn, then pairs with theirs", local,
						ours.IdOf(local), a_copy.spawn.playerId, a_id, named);
				}
				return true;
			}
			yielding.erase(local);
			paired[a_id] = candidate.ref->GetHandle();
			if (auto own = Rolls::Read(candidate.ref->As<RE::Actor>(), a_id, true)) {
				pairedOwn[a_id] = std::move(*own);  // what ours is in our game, put back as it is unpaired
			}
			theirs.Placed(a_id, local, a_now);
			++pairs;
			spotPairs += candidate.spot;
			REX::INFO("Spawns: {:08X}, our twin of player {}'s {:08X} ({}), is paired with it: mirrored as theirs, no copy placed", local, a_copy.spawn.playerId, a_id, named);
			return true;
		}

		// A pairing's every frame (QuestActors::Decide).
		void UpdatePaired(std::uint32_t a_id, const SpawnBook::Theirs::Copy& a_copy, const RemoteEdits::Spot& a_us)
		{
			const auto it = paired.find(a_id);
			if (it == paired.end()) {
				return;
			}
			const auto ref = it->second.get();
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			QuestActors::KeepFacts facts{ .there = actor && !actor->IsDeleted() && actor->GetFormID() == a_copy.local, .gone = a_copy.gone, .dead = a_copy.dead, .player = a_us };
			if (facts.there) {
				facts.loaded = actor->Get3D() != nullptr && actor->GetParentCell() != nullptr;
				if (facts.loaded) {
					facts.oursAt = SpotOf(actor);
				}
			}
			if (QuestActors::Decide(facts, SpawnBook::KEEP_RANGE) == QuestActors::Keep::kUnpair) {
				Unpair(a_id, !facts.there ? "it is gone" : !facts.loaded ? "it unloaded" : a_copy.gone ? "their game let go of theirs" : "our player left it behind");
			}
		}

		// Our copy of a spawn that lies dead here, of a death the session has (Theirs::LeavesCorpse), is handed to our game
		// as it lies, with what is on it: an ordinary corpse of our world from then on (saved, unloaded and brought back with
		// its cell, cleaned up by the engine as its own are), and the spawn is over for our book. True when it was. Deleted
		// as a living copy is, it took along what our player had not looted yet, and what they had put on it: a friend's
		// enemy's corpse was gone from our game at our next save (every save deletes the copies, and a dead one is never
		// placed again), as its cell unloaded, KEEP_RANGE behind us, and when the session ended.
		// Never one whose kill has not landed here yet (Kill waits for it to stand loaded): alive in our game, it goes as a
		// living copy does. The corpse is no dead NPC of ours to share (OursToShare takes the living only), and what is taken
		// from it after this is no longer told to the session.
		// Never one that an alias a quest's start fills by making its actor still holds (a friend's run our game follows,
		// its alias forced onto our copy: EncounterRuns, RadiantSync): there the corpse would be our game's own actor of the
		// quest. A followed run disables or removes those (DisableFollowed, RemoveFollowedActor), and a save holding one
		// enabled is no hollow run when loaded after the owner's ended (Encounters::IsHollow), but one taken as ours and
		// shared. It goes as a living copy does until the quest lets go of it (its run over, the aliases cleared).
		bool LeaveCorpse(std::uint32_t a_id)
		{
			if (!theirs.LeavesCorpse(a_id) || paired.contains(a_id)) {
				return false;
			}
			const auto it = placed.find(a_id);
			if (it == placed.end()) {
				return false;
			}
			const auto local = theirs.LocalOf(a_id);
			if (const auto ref = it->second.handle.get()) {
				const auto actor = ref->As<RE::Actor>();
				if (!actor || actor->GetFormID() != local || actor->IsDeleted() || !actor->IsDead(false)) {
					return false;
				}
				std::uint32_t holder = 0;
				ForCreators(actor, [&](std::uint32_t a_creator) { holder = holder != 0 ? holder : a_creator; });
				if (holder != 0) {
					if (++corpsesHeld <= LOGGED) {
						REX::INFO("Spawns: {:08X}, our copy of player {}'s {:08X}, lies dead in an alias of {:08X} '{}': not left as a corpse while the quest holds it", local,
							theirs.Find(a_id)->spawn.playerId, a_id, holder, QuestName(holder));
					}
					return false;
				}
			} else if (!it->second.corpse || it->second.ids.id != local) {
				return false;  // unloaded with its cell before it was seen dead here
			}
			const auto playerId = theirs.Find(a_id)->spawn.playerId;
			NpcSync::DropMirror(a_id);
			SaveGuard::Release(local);  // by its id: the engine may have unloaded it with its cell, whose record of it brings it back
			placed.erase(it);
			theirs.Forget(a_id);
			seenAt.erase(a_id);
			if (++corpsesLeft <= LOGGED) {
				REX::INFO("Spawns: {:08X}, our copy of player {}'s {:08X}, lies dead: left to our game as a corpse, with what is on it", local, playerId, a_id);
			}
			return true;
		}

		// Deletes our copy of a spawn (the record stays, unplaced, unless the spawn is over). Ours paired with it is
		// unpaired instead, never deleted. A corpse is not deleted but handed to our game (LeaveCorpse), unless the caller
		// says it goes too (a_corpseStays false: a load is coming and takes the old world, or our game has the NPC itself now).
		void Discard(std::uint32_t a_id, bool a_corpseStays)
		{
			if (paired.contains(a_id)) {
				Unpair(a_id, "our copies go");
				return;
			}
			if (a_corpseStays && LeaveCorpse(a_id)) {
				return;
			}
			// One in a chair or a bed gets up before it goes, as a stand-in does (RemotePlayers' DeleteActor): its seat is freed while
			// it has its AI process still.
			if (const auto it = placed.find(a_id); it != placed.end()) {
				const auto ref = it->second.handle.get();
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (actor && !actor->IsDead(false) && Puppets::FurnitureOf(actor) && Seats::Read(actor, false).rests) {
					Puppets::StandUp(actor);
				}
			}
			NpcSync::DropMirror(a_id);
			if (const auto it = placed.find(a_id); it != placed.end()) {
				it->second.corpse = false;  // it goes for good: an unloaded corpse's record is dropped as any copy's is
				Refresh(a_id, it->second);  // one the engine unloaded is forgotten here, its record dropped
				if (const auto local = theirs.LocalOf(a_id)) {
					if (leaving.size() >= MAX_LEAVING) {
						std::erase_if(leaving, [](const auto& a_entry) { return !a_entry.second.get(); });
					}
					if (leaving.size() < MAX_LEAVING) {
						leaving[local] = it->second.handle;
					}
				}
				if (const auto ref = it->second.handle.get()) {
					StoreLinks::TakeOff(ref->As<RE::Actor>());  // linked, it would be persistent: a deleted one stays in the save
				}
				RemotePlayers::Discard(it->second.handle, it->second.placedAt);
				placed.erase(it);
				++copiesDiscarded;
			}
			theirs.Unplaced(a_id);
		}

		// The leveled NPC an NPC was placed as (its ExtraLeveledCreature's original), 0 for one that isn't leveled.
		std::uint32_t LeveledOriginal(RE::Actor* a_actor)
		{
			const auto leveled = a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraLeveledCreature>() : nullptr;
			return leveled && leveled->originalBase ? leveled->originalBase->GetFormID() : 0;
		}

		// A runtime NPC of our own standing within SpawnBook::NPC_SAME_SPOT of a_spot: alive, loaded, no copy of a friend's
		// spawn, no stand-in, no companion of ours made at run time (MadeCompanions.h: two players' robots built at one
		// workbench are two robots), and the same encounter's NPC as the friend's spawn (SpawnBook::StandsFor: of
		// a_base as BaseToPlace picks it, or placed as the same leveled NPC, a_original). The id of the first found, 0 for
		// none. Asked only as a copy is about to be placed: a walk of the references within 128 units is cheap, and
		// ForEachReferenceInRange finds the persistent ones too.
		std::uint32_t OwnMadeNpcAt(std::uint32_t a_base, std::uint32_t a_original, const RemoteEdits::Spot& a_spot)
		{
			const auto tes = RE::TES::GetSingleton();
			if (!tes) {
				return 0;
			}
			std::uint32_t found = 0;
			tes->ForEachReferenceInRange(RE::NiPoint3{ a_spot.x, a_spot.y, a_spot.z }, SpawnBook::NPC_SAME_SPOT, [&](RE::TESObjectREFR* a_ref) {
				if (found != 0) {
					return RE::BSContainer::ForEachResult::kStop;
				}
				const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				const auto id = actor ? actor->GetFormID() : 0;
				if (!actor || !Protocol::IsSpawnRef(id) || actor->IsDeleted() || actor->IsDisabled() || actor->IsDead(false) || !actor->Get3D() || !actor->GetParentCell() ||
					actor->IsPlayerRef() || Puppets::IsPuppet(actor) || theirs.IdOf(id) != 0 || SaveGuard::Placed(actor) || MadeCompanions::Is(MadeFactsOf(actor, nullptr))) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				if (!RemoteEdits::Within(RemoteEdits::Distance(SpotOf(actor), a_spot), SpawnBook::NPC_SAME_SPOT)) {
					return RE::BSContainer::ForEachResult::kContinue;  // the walk's range is a box
				}
				if (SpawnBook::StandsFor(BaseToPlace(actor), LeveledOriginal(actor), a_base, a_original)) {
					found = id;
					return RE::BSContainer::ForEachResult::kStop;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return found;
		}

		// hasPassengerMounts in Fallout4.esm, on the vertibirds' NPC bases: "keyword to put on actors that have attach points
		// where passengers/gunners are supposed to go".
		constexpr std::uint32_t PASSENGER_MOUNTS = 0x000EECC2;

		// Whether actors of this NPC base are vehicles the engine seats riders on: of the vertibirds' race, or with passenger
		// mounts (a mod's vehicle).
		bool IsVehicleBase(const RE::TESNPC* a_npc)
		{
			if (!a_npc) {
				return false;
			}
			if (const auto race = a_npc->GetFormRace(); race && race->GetFormID() == QuestActors::VERTIBIRD_RACE) {
				return true;
			}
			static const auto keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(PASSENGER_MOUNTS);
			return keyword && static_cast<const RE::BGSKeywordForm*>(a_npc)->HasKeyword(keyword);
		}

		bool IsVehicle(const RE::Actor* a_actor)
		{
			if (!a_actor) {
				return false;
			}
			return (a_actor->race && a_actor->race->GetFormID() == QuestActors::VERTIBIRD_RACE) || IsVehicleBase(a_actor->GetNPC());
		}

		// The vehicle our player rides (the actor the engine seats them on), or null.
		RE::Actor* OurVehicle()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto middle = player && player->currentProcess ? player->currentProcess->middleHigh : nullptr;
			const auto seat = middle ? middle->occupiedFurniture.get() : nullptr;
			const auto actor = seat && !seat->IsDeleted() ? seat->As<RE::Actor>() : nullptr;
			return IsVehicle(actor) ? actor : nullptr;
		}

		// What our game has around a friend's vehicle a_id (placed from a_from; our copy a_copyRef, standing at a_copyAt, if
		// placed), for SpawnBook::VehicleWhy: whether our player rides that copy, how far the vehicle our player rides is from
		// where their game has it when ours is our own game's and stands for it, and how far the nearest other vehicle here is
		// that counts against it (SpawnBook::VehicleCounts), within the clearance and its margin. Whether it is a vehicle at
		// all is a_kind's: the spawn's own base, the base we place from (a leveled list once the owner's roll is in) or our
		// copy, and once one showed it, it stays one (SpawnBook::VehicleKind).
		SpawnBook::VehicleFacts LookAroundVehicle(std::uint32_t a_id, const SpawnBook::Theirs::Copy& a_copy, std::uint32_t a_from, RE::TESObjectREFR* a_copyRef,
			const std::optional<RemoteEdits::Spot>& a_copyAt, SpawnBook::VehicleKind& a_kind)
		{
			SpawnBook::VehicleFacts out;
			const auto              copyActor = a_copyRef ? a_copyRef->As<RE::Actor>() : nullptr;
			out.vehicle = a_kind.Saw(IsVehicleBase(RE::TESForm::GetFormByID<RE::TESNPC>(a_copy.spawn.base)), IsVehicleBase(RE::TESForm::GetFormByID<RE::TESNPC>(a_from)),
				IsVehicle(copyActor));
			if (!out.vehicle) {
				return out;
			}
			// Ridden by a friend's stand-in, seated in it: never taken from under it either.
			out.ridden = Rides::Holds(copyActor);
			if (const auto ride = OurVehicle()) {
				if (copyActor && ride == copyActor) {
					out.ridden = true;
				} else if (theirs.IdOf(ride->GetFormID()) == 0 && !Puppets::IsPuppet(ride)) {
					const auto roll = NpcSync::RollOf(a_id);
					if (Rides::OurRideStandsFor(a_id)) {
						out.ourRide = 0.0f;  // the friend aboard named the quest alias ours is in: one flight, however far apart the two birds are
					} else if (SpawnBook::StandsFor(BaseToPlace(ride), LeveledOriginal(ride), a_copy.spawn.base, roll ? roll->originalBase : 0)) {
						out.ourRide = RemoteEdits::Distance(SpotOf(ride), a_copy.at);
					}
				}
			}
			const auto tes = RE::TES::GetSingleton();
			if (!tes) {
				return out;
			}
			const auto  at = a_copyAt ? *a_copyAt : a_copy.at;
			const bool  standing = a_copy.local != 0;
			const float reach = SpawnBook::VEHICLE_CLEARANCE + SpawnBook::VEHICLE_MARGIN;
			tes->ForEachReferenceInRange(RE::NiPoint3{ at.x, at.y, at.z }, reach, [&](RE::TESObjectREFR* a_ref) {
				const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				if (!actor || actor == copyActor || actor->IsDeleted() || actor->IsDisabled() || !actor->GetParentCell() || actor->IsPlayerRef() || Puppets::IsPuppet(actor) ||
					!IsVehicle(actor)) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const auto other = theirs.IdOf(actor->GetFormID());
				// A dead one (a bird shot down) is a wreck, no vehicle to keep clear of.
				const auto otherCopy = other != 0 ? theirs.Find(other) : nullptr;
				const bool sameOwner = otherCopy && otherCopy->spawn.playerId == a_copy.spawn.playerId;
				if (!SpawnBook::VehicleCounts(other == 0, other != 0, other, a_id, standing, actor->IsDead(false), sameOwner)) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const float off = RemoteEdits::Distance(SpotOf(actor), at);
				if (!out.nearest || off < *out.nearest) {
					out.nearest = off;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return out;
		}

		// A base we place copies from: an NPC, and not a unique one (a second of a named character) or a stand-in's.
		// A unique one is allowed for an encounter's actor (a_uniqueOk): the named characters random encounters create (a
		// trader, an impersonator, an escaped synth) are in our world only through our own run of that encounter, which
		// Encounters stops, or OwnMadeNpcAt stands for.
		bool BaseOk(std::uint32_t a_base, bool a_uniqueOk)
		{
			const auto npc = RE::TESForm::GetFormByID<RE::TESNPC>(a_base);
			return npc && (a_uniqueOk || !npc->IsUnique()) && !RemotePlayers::IsStandInBase(a_base);
		}

		// Somebody here is in our copy of a friend's frame (our player, getting in or in it, or anyone else of ours), or it
		// is the frame our player left last: theirs now (SpawnBook::Act::kAbandon).
		bool Occupied(RE::TESObjectREFR* a_frame)
		{
			if (const auto player = RE::PlayerCharacter::GetSingleton()) {
				const auto middle = player->currentProcess ? player->currentProcess->middleHigh : nullptr;
				const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr;
				if ((occupied && occupied.get() == a_frame) || player->lastUsedPowerArmor.get().get() == a_frame) {
					return true;
				}
			}
			return NpcSync::InFrame(a_frame);
		}

		// The latest kit heard of a friend's frame goes on our copy of it (FrameKit::Fills), and the engine draws it. A copy
		// that holds those pieces already (one taken over from their stand-in's parked frame) is left as it is. One
		// this filled before with an older kit is filled again, since a mod changed on a piece keeps its base.
		void ShowKit(std::uint32_t a_id, RE::TESObjectREFR* a_copy, const SpawnBook::FrameFacts& a_facts)
		{
			if (a_facts.lent) {
				kitsShown.erase(a_id);  // the loan fills it with the lent kit. Once it is back, ours is looked at afresh.
				return;
			}
			const auto heard = kitsHeard.find(a_id);
			const auto shown = kitsShown.find(a_id);
			const bool known = heard != kitsHeard.end();
			const bool there = a_facts.copyThere && a_copy;
			const bool same = there && shown != kitsShown.end() && shown->second.local == a_copy->GetFormID();
			const FrameKit::CopyFacts facts{ .known = known,
				.there = there,
				.lent = a_facts.lent,
				.occupied = a_facts.occupied,
				.leaving = a_facts.leaving,
				.done = known && same && shown->second.number == heard->second.number };
			if (!FrameKit::Fills(facts)) {
				return;
			}
			const auto pieces = FrameKit::PiecesOf(heard->second.kit);
			kitsShown[a_id] = { a_copy->GetFormID(), heard->second.number };
			if (!same && FrameKit::Holds(Equipment::FramePieceBases(a_copy), pieces.items)) {
				++kitsAlreadyOn;
				REX::INFO("Spawns: our copy {:08X} of player {}'s frame {:08X} holds its {} pieces already", a_copy->GetFormID(), theirs.Find(a_id) ? theirs.Find(a_id)->spawn.playerId : 0, a_id,
					pieces.items.size());
				return;
			}
			Equipment::FillFrameCopy(a_copy, pieces.items, pieces.mods);
			Equipment::RedrawFramePieces(a_copy);
			++kitsFilled;
			REX::INFO("Spawns: our copy {:08X} of player {}'s frame {:08X} shows its {} pieces now (its 3D {})", a_copy->GetFormID(), theirs.Find(a_id) ? theirs.Find(a_id)->spawn.playerId : 0, a_id,
				pieces.items.size(), a_copy->Get3D() ? "drawn again" : "not loaded yet, drawn with them as it loads");
		}

		// Our frames shared as spawns: what each holds goes to the others when it changed (FrameKit::Due), read every
		// FrameKit::READ_INTERVAL. A frame whose cell is not loaded here has no inventory to read, and waits.
		void SendFrameKits(Clock::time_point a_now)
		{
			if (a_now - kitsReadAt < FrameKit::READ_INTERVAL) {
				return;
			}
			kitsReadAt = a_now;
			std::erase_if(kitsSent, [](const auto& a_entry) { return ours.LocalOf(a_entry.first) == 0; });
			for (const auto local : ownFrames) {
				const auto id = ours.IdOf(local);
				const auto frame = id != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(local) : nullptr;
				if (!frame || frame->IsDeleted()) {
					continue;
				}
				// A frame nobody looked into yet has no inventory list, and holds what its base's container holds (a loot
				// frame's suit). Its list is made from that container as the engine makes it the first time one is read
				// (+4F6BB0, ID 2200760, which calls CreateInventoryList with the base's container), so its suit is told too.
				if (!frame->inventoryList) {
					const auto furniture = frame->GetObjectReference() ? frame->GetObjectReference()->As<RE::TESFurniture>() : nullptr;
					if (const auto container = furniture ? furniture->GetContainer() : nullptr) {
						frame->CreateInventoryList(container);
					}
				}
				auto kit = FrameLoans::KitOf(frame);
				if (!kit) {
					continue;
				}
				const auto sent = kitsSent.find(id);
				if (!FrameKit::Due(sent != kitsSent.end() ? std::optional<FrameKit::Kit>{ sent->second } : std::nullopt, *kit)) {
					continue;
				}
				outgoing.push_back(Protocol::Encode(Protocol::FrameKit{ 0, id, *kit }, Protocol::MessageType::kReportFrameKit));
				++kitsSentCount;
				REX::INFO("Spawns: our frame {:08X} ({:08X}) holds {} pieces{}; the others' copies are told", local, id, FrameKit::PiecesOf(*kit).items.size(),
					std::ranges::any_of(*kit, &Protocol::LentItem::core) ? " and a core" : "");
				kitsSent[id] = std::move(*kit);
			}
		}

		// Our copy of a frame a friend's game made (SpawnBook::Theirs::DecideFrame): a frame of its base, as the copies a
		// stand-in gets into are (a frame's pieces are each game's own loot), with copies of the pieces their game says it
		// holds (ShowKit), standing where their game has it while that is in our sight. a_cell: our player's.
		void UpdateFrameCopy(std::uint32_t a_id, RE::TESObjectCELL* a_cell, Clock::time_point a_now, int& a_placedNow)
		{
			const auto copy = theirs.Find(a_id);
			if (!copy) {
				return;
			}
			SpawnBook::FrameFacts            facts{ .inView = NpcSync::InSight(copy->at) };
			if (const auto it = placed.find(a_id); it != placed.end()) {
				auto& since = it->second.outOfViewSince;
				if (facts.inView) {
					since.reset();
				} else if (!since) {
					since = a_now;
				}
				facts.outOfView = since ? a_now - *since : Clock::duration::zero();
			}
			facts.lent = FrameLoans::LentToUs(a_id);  // held as it is for the loan (FrameLoans)
			// A frame of our own, of that base, standing where their game has theirs (two saves with a shared past hold the
			// same frames): ours stands for it, and no copy goes beside it (FrameShare::SAME_SPOT). Never one lent to us: our
			// copy is the frame our player borrowed, held for the loan whatever of ours stands at that spot.
			const bool suit = SpawnBook::Theirs::PlacedSuit(copy->spawn);
			facts.oursThere = !facts.lent && facts.inView &&
			                  (NpcSync::OwnMadeFrameAt(copy->spawn.base, copy->at, FrameShare::SAME_SPOT) || (suit && ParkedSuits::KeepsSpot(a_id, copy->at)));
			facts.worn = suit && !facts.lent && RemotePlayers::WearsFrame(copy->spawn.playerId, a_id);
			if (facts.oursThere) {
				if (oursThere.insert(a_id).second) {
					++frameCopiesWithheld;
					REX::INFO("Spawns: a frame of our own stands where player {}'s game has their frame {:08X} (base {:08X}), at ({:.0f},{:.0f},{:.0f}); it stands for theirs, no copy beside it", copy->spawn.playerId, a_id,
						copy->spawn.base, copy->at.x, copy->at.y, copy->at.z);
				}
			} else {
				oursThere.erase(a_id);
			}
			// Our player being sent out of a borrowed frame near where their game has this one (the frame a loaded save had them
			// in, the loan of it over with the load; or one whose loan ended with its owner still here: it stands again where our
			// player got in): no copy of it there until they are out, as the
			// engine gets nobody out of power armor with a frame where they step back to (FrameLoans::KeepsClear).
			facts.keptClear = !facts.lent && FrameLoans::KeepsClear(copy->at);
			if (facts.keptClear) {
				if (keptClear.insert(a_id).second) {
					++frameCopiesKeptClear;
					REX::INFO("Spawns: player {}'s frame {:08X} stands near our player, who is being sent out of a borrowed frame; no copy of it there until they are out",
						copy->spawn.playerId, a_id);
				}
			} else if (keptClear.erase(a_id) > 0) {
				REX::INFO("Spawns: player {}'s frame {:08X} is clear of our player again; its copy may stand", copy->spawn.playerId, a_id);
			}
			RE::NiPointer<RE::TESObjectREFR> ref;
			if (copy->local != 0) {
				ref = CopyOf(a_id);  // one the engine unloaded with its cell: back, or forgotten (see Refresh)
				facts.copyThere = ref && !ref->IsDeleted() && ref->GetFormID() == copy->local;
				if (facts.copyThere) {
					facts.occupied = Occupied(ref.get());
					facts.leaving = RemotePlayers::BeingSentOut(ref.get());
					// Just placed, it has a cell before its 3D (SpawnBook::LOAD_WAIT).
					if (ref->GetParentCell()) {
						facts.copyAt = SpotOf(ref.get());
						facts.copyHeading = ref->data.angle.z;
						facts.copyLoaded = ref->Get3D() != nullptr;
					}
				}
			}
			ShowKit(a_id, ref.get(), facts);  // before anything below may take the copy away (the kit then waits for the next one)
			const auto playerId = copy->spawn.playerId;
			const auto base = copy->spawn.base;
			const auto at = copy->at;
			const auto heading = copy->heading;
			switch (theirs.DecideFrame(a_id, facts, a_now)) {
			case SpawnBook::Act::kPlace:
				{
					if (a_placedNow >= PLACE_PER_FRAME || RemotePlayers::ClimbsOutAt(playerId, base, at)) {
						break;
					}
					++a_placedNow;
					// The copy their status had us show where they left it parked (ArmorFrames::ChoosePark) is this frame:
					// taken over and moved onto the spot next, not a second suit placed in it.
					auto       handle = RemotePlayers::TakeParkedCopy(playerId, base, at);
					const bool adopted = static_cast<bool>(handle);
					if (!adopted) {
						handle = RemotePlayers::PlaceFrameCopy(base, a_cell, { at.x, at.y, at.z }, heading);
					}
					const auto placedRef = handle.get();
					if (!placedRef) {
						theirs.Placed(a_id, 0, a_now);
						++placeFailed;
						REX::WARN("Spawns: could not place a copy of player {}'s frame {:08X} (base {:08X})", playerId, a_id, base);
						break;
					}
					placed[a_id] = { handle, a_now, SaveGuard::IdsOf(placedRef.get()) };
					theirs.Placed(a_id, placedRef->GetFormID(), a_now);
					++frameCopiesPlaced;
					REX::INFO("Spawns: {} {} at ({:.0f},{:.0f},{:.0f}) as our copy of player {}'s frame {:08X} (base {:08X}), made in their game", adopted ? "took the parked copy" : "placed", RefTag::Of(placedRef.get()), at.x, at.y, at.z,
						playerId, a_id, base);
					break;
				}
			case SpawnBook::Act::kMove:
				ref->data.location = { at.x, at.y, at.z };
				ref->data.angle = { 0.0f, 0.0f, heading };
				ref->Update3DPosition(true);
				++frameCopiesMoved;
				break;
			case SpawnBook::Act::kDiscard:
				if (ref) {
					const float off = facts.copyAt ? RemoteEdits::Distance(*facts.copyAt, at) : -1.0f;
					REX::INFO("Spawns: our copy {:08X} of player {}'s frame {:08X} goes (over={} inView={} ({:.1f} s out) inCell={} loaded={} leaving={} oursThere={} keptClear={} {:.0f} units off)", ref->GetFormID(),
						playerId, a_id, copy->gone, facts.inView, std::chrono::duration<double>(facts.outOfView).count(), facts.copyAt.has_value(), facts.copyLoaded, facts.leaving, facts.oursThere, facts.keptClear, off);
				}
				Discard(a_id);
				break;
			case SpawnBook::Act::kLost:
				placed.erase(a_id);
				theirs.Unplaced(a_id);
				++copiesLost;
				break;
			case SpawnBook::Act::kAbandon:
				REX::INFO("Spawns: someone here got into {:08X}, our copy of player {}'s frame {:08X}; it is theirs now", ref->GetFormID(), playerId, a_id);
				SaveGuard::Release(ref->GetFormID());  // no longer ours: never kept out of a save, nor noted at a load
				placed.erase(a_id);
				theirs.Taken(a_id);
				++frameCopiesTaken;
				break;
			case SpawnBook::Act::kForget:
				theirs.Forget(a_id);
				break;
			case SpawnBook::Act::kNone:
				break;
			}
		}
	}

	namespace
	{
		// The NPCs that hit our player since the last frame: an actor of an encounter run of ours makes that run stand for
		// good (Encounters::Book::OursHurt). Not our copies of friends' spawns (their runs are theirs), nor an encounter
		// that ended.
		void TakeHits()
		{
			std::vector<std::uint32_t> hits;
			{
				std::scoped_lock l{ hitsLock };
				hits.swap(hitsOnUs);
			}
			for (const auto local : hits) {
				if (theirs.IdOf(local) != 0) {
					continue;
				}
				const auto actor = SaveGuard::LookUp<RE::Actor>(local);
				const auto key = actor && !actor->IsDeleted() ? EncounterOf(actor) : AliasKey{};
				if (key.quest == 0 || !QuestRunningHere(key.quest)) {
					continue;
				}
				// Out of the session after a link failure the scan doesn't run: a run rolled meanwhile is met by its actor's
				// hit (it stands as we come back, its player in it), not left to be judged as fresh.
				if (!encounters.Knows(key.quest) && encounters.Away() && !actor->IsDisabled()) {
					encounters.OursSeen(key.quest, local, SpotOf(actor), Clock::now(), true, EncounterKind(key.quest));
				}
				if (!encounters.OursHurt(key.quest)) {
					continue;
				}
				++runsHurt;
				if (runsHurt <= LOGGED) {
					REX::INFO("Encounters: our {:08X} '{}' hurt our player ({:08X} hit them): it stands, never stopped for a friend's", key.quest, QuestName(key.quest), local);
				}
			}
		}

		// Our own actor of a friend's run we follow is to be removed (Share, RemoveFollowedActor): asked once, done by
		// RemoveFollowed once our start of the run is done with it (Encounters::JudgeFollowRemoval). a_told: its removal is
		// logged already.
		void AskFollowRemoval(RE::Actor* a_actor, std::uint32_t a_quest, bool a_told)
		{
			const auto local = a_actor->GetFormID();
			if (std::ranges::contains(followRemovals, local, &FollowRemoval::local)) {
				return;
			}
			if (followRemovals.size() >= MAX_FOLLOW_REMOVALS) {
				RemoveActor(a_actor, a_quest);  // never kept from going: at once, as before the wait
				return;
			}
			followRemovals.push_back({ a_actor->GetHandle(), local, a_quest, Clock::now(), a_told });
		}

		// Whether this actor waits in followRemovals to go: never offered meanwhile. Once the refill forces its alias onto our
		// copy it is in no alias of the run, and the scan no longer knows it as the followed run's (EncounterOf,
		// FollowedRadiantOf): without this it could be offered as a plain fight's spawn while it waits. Matched by its handle
		// too, so an id the game hands out again names no waiting removal.
		bool AwaitsFollowRemoval(RE::Actor* a_actor)
		{
			const auto local = a_actor->GetFormID();
			return std::ranges::any_of(followRemovals, [&](const FollowRemoval& a_removal) { return a_removal.local == local && a_removal.handle.get().get() == a_actor; });
		}

		// Our own actors of friends' runs we follow (Share), removed as a stopped run's are: each once our start of the run
		// is done with it (no start or stop of the quest under way, no promotion of its references pending) and it has
		// stood loaded a moment. The ones due are gathered first, then removed.
		void RemoveFollowed()
		{
			const auto           now = Clock::now();
			std::vector<Removal> due;
			std::erase_if(followRemovals, [&](FollowRemoval& a_removal) {
				const auto ref = a_removal.handle.get();
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor || actor->GetFormID() != a_removal.local || actor->IsDeleted() || Leaving(a_removal.local)) {
					followSettle.Forget(a_removal.local);
					followDisabled.erase(a_removal.local);
					return true;
				}
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_removal.quest);
				const bool startDone = !quest || Encounters::StartDone(quest->data.flags, quest->promoteTask.get() != nullptr);
				// One we disabled unloaded (DisableFollowed) never stands loaded: it goes once our start is done with it.
				const auto disabledByUs = followDisabled.find(a_removal.local);
				const bool weDisabled = disabledByUs != followDisabled.end() && disabledByUs->second.get().get() == actor && actor->IsDisabled();
				const bool stood = weDisabled || (actor->Get3D() && !actor->IsDisabled() && followSettle.Ready(a_removal.local, now, false));
				if (Encounters::JudgeFollowRemoval(startDone, stood, now - a_removal.since) == Encounters::FollowRemoval::kWait) {
					if (!std::exchange(a_removal.waited, true) && ++followWaited <= LOGGED) {
						REX::INFO("Encounters: {:08X}, made by our game for {:08X} '{}', waits to go until {}", a_removal.local, a_removal.quest, QuestName(a_removal.quest),
							!startDone ? "our start of the run is done with it (the quest's start or its references' promotion is under way)" :
										 "it has stood loaded a moment (just made, or just loaded)");
					}
					return false;
				}
				followSettle.Forget(a_removal.local);
				followDisabled.erase(a_removal.local);
				if (!a_removal.told) {
					++followRemoved;
					if (followRemoved <= LOGGED) {
						REX::INFO("Encounters: {:08X}, made by our game for {:08X} '{}', goes: our game follows a friend's run of it, whose actors stand there{}", a_removal.local,
							a_removal.quest, QuestName(a_removal.quest),
							a_removal.waited ? std::format(" (after {} ms)", std::chrono::duration_cast<std::chrono::milliseconds>(now - a_removal.since).count()) : std::string{});
					}
				}
				due.push_back({ a_removal.handle, a_removal.quest });
				return true;
			});
			for (const auto& removal : due) {
				if (const auto ref = removal.handle.get(); ref && ref->As<RE::Actor>()) {
					RemoveActor(ref->As<RE::Actor>(), removal.quest);
				}
			}
			followSettle.Expire(now);
		}
	}

	bool IsEncounter(const RE::TESQuest* a_quest)
	{
		return a_quest && IsEncounterQuest(a_quest);
	}

	std::optional<bool> EncounterStands(std::uint32_t a_quest)
	{
		return encounters.Knows(a_quest) ? std::optional{ encounters.Stands(a_quest, Clock::now()) } : std::nullopt;
	}

	bool EncounterGivingWay(std::uint32_t a_quest)
	{
		const auto now = Clock::now();
		// MayGiveWay, not MayStop: a run held after a rejoin (Encounters::REJOIN_HOLD) may yet give way, and a friend's shared
		// run of it waits meanwhile instead of being dropped as one our game runs as its own (RunBook::Judge).
		return encounters.IsStopped(a_quest, now) || encounters.MayGiveWay(a_quest, now) || std::ranges::contains(pendingStops, a_quest, &PendingStop::quest);
	}

	bool TheirEncounterLive(std::uint32_t a_player, std::uint32_t a_quest)
	{
		for (const auto id : theirs.Ids()) {
			const auto copy = theirs.Find(id);
			if (copy && copy->spawn.kind == Protocol::SpawnKind::kEncounter && copy->spawn.quest == a_quest && copy->spawn.playerId == a_player && !copy->dead && !copy->gone) {
				return true;
			}
		}
		return false;
	}

	CopyHere CopyFor(std::uint32_t a_id)
	{
		const auto copy = theirs.Find(a_id);
		if (!copy) {
			return { 0, true };
		}
		const auto ref = copy->local != 0 ? CopyOf(a_id) : RE::NiPointer<RE::TESObjectREFR>{};
		const bool there = ref && !ref->IsDeleted() && ref->GetFormID() == copy->local;
		return { there ? copy->local : 0u, copy->dead || copy->gone };
	}

	bool IsSettlerCopy(std::uint32_t a_id)
	{
		const auto copy = theirs.Find(a_id);
		return copy && copy->spawn.kind == Protocol::SpawnKind::kSettler;
	}

	std::vector<std::uint32_t> CompanionCopies()
	{
		std::vector<std::uint32_t> out;
		out.reserve(companionCopies.size());
		for (const auto& [id, copy] : companionCopies) {
			out.push_back(copy.local);
		}
		return out;
	}

	bool IsCompanionKind(RE::Actor* a_actor)
	{
		return a_actor && MadeCompanions::Is(MadeFactsOf(a_actor, nullptr));
	}

	void OnPlayerHitBy(std::uint32_t a_local)
	{
		if (!Protocol::IsSpawnRef(a_local)) {
			return;
		}
		std::scoped_lock l{ hitsLock };
		if (hitsOnUs.size() < MAX_HITS_ON_US && !std::ranges::contains(hitsOnUs, a_local)) {
			hitsOnUs.push_back(a_local);
		}
	}

	namespace
	{
		// One we shared by this ID is gone and another has it: what we noted of the old one is not the new one's.
		void ForgetOffered(std::uint32_t a_local)
		{
			ledOffered.erase(a_local);
			madeOffered.erase(a_local);
			ownFrames.erase(a_local);
			reportedKeyed.erase(a_local);
			shareSettle.Forget(a_local);
			yielding.erase(a_local);
			REX::INFO("Spawns: {:08X} is another of our references than the one shared by that ID: the old one's spawn is over", a_local);
		}
	}

	bool Unshared(std::uint32_t a_local)
	{
		return Protocol::IsSpawnRef(a_local) && !ours.Shares(a_local) && theirs.IdOf(a_local) == 0 && !ours.Unsendable(a_local);
	}

	std::size_t FreePlaces()
	{
		const auto held = ours.Count(SpawnPlaces::Group::kFight);
		const auto most = SpawnPlaces::LimitOf(SpawnPlaces::Group::kFight).game;
		return held < most ? most - held : 0;
	}

	std::uint32_t Share(RE::Actor* a_actor)
	{
		if (!a_actor || a_actor->IsPlayerRef() || Puppets::IsRegistered(a_actor) || Puppets::IsPuppet(a_actor) || a_actor->IsDeleted() || a_actor->IsDisabled() ||
			!a_actor->Get3D() || !a_actor->GetParentCell()) {
			return 0;
		}
		const auto local = a_actor->GetFormID();
		if (!Protocol::IsSpawnRef(local) || theirs.IdOf(local) != 0 || LocalPlayer() == 0 || Leaving(local) || AwaitsFollowRemoval(a_actor)) {
			return 0;
		}
		// Another creature than the one we shared by this ID (UsedIds.h): the old one's spawn is over, and this one is looked at
		// as any new one is.
		const auto handle = a_actor->GetHandle().get_handle();
		if (ours.LetGoOfOther(local, handle)) {
			ForgetOffered(local);
		}
		// A turret or a robot workshop mode built is shared as a piece (WorkshopSync): the others hold a copy of ours, and
		// ours of theirs is an actor our game made too. Neither is offered as a spawn, however it fights (a friend's game
		// would stand a second one beside its copy: BuiltWalk::PieceActor). Said once for each.
		if (ours.IdOf(local) == 0) {
			if (const auto piece = WorkshopSync::PieceActor(*a_actor); piece != BuiltWalk::ActorPiece::kNo) {
				if (piecesNoted.size() >= MAX_BLOCKED_NOTED) {
					piecesNoted.clear();
				}
				if (piecesNoted.insert(local).second) {
					++piecesKept;
					REX::INFO("Spawns: {:08X} is {}: shared as a piece, never as a spawn", local,
						piece == BuiltWalk::ActorPiece::kCopy ? "our copy of a friend's workshop piece" : "a workshop piece our player built");
				}
				return 0;
			}
		} else if (WorkshopSync::EndsSpawn(*a_actor)) {
			return 0;  // no id, so NpcSync releases the spawn: the others have the piece
		}
		const auto now = Clock::now();
		if (!settleRuns) {
			encounters.Ran(now);  // the scan comes before Frame: a loading screen or a stall just over is taken out of the windows first
		}
		const auto at = SpotOf(a_actor);
		NoteFirstSeen(a_actor, at);  // where a script placed it, for a friend's spawn of the same placing (QuestActors::SpotTwin)
		// A random encounter's actor (Encounters.h) is ours to share calm or fighting, from the moment it stands: unless a
		// friend's encounter already ran at the spot when ours started, in which case ours is stopped (and none of its
		// actors offered: those seen are removed, Frame). Looked at before the grant below too: a friend's spawn that came
		// in after we offered ours, but ahead of our grant in the server's order, was first. Never while our player is in
		// a conversation or a scene (a stop would take the speaker out from under them: Encounters::Holds), nor before the
		// world's runs are settled (Frame): ours stays, and theirs is placed beside it or withheld (oursThere). Never our
		// companion (an encounter's actor recruited while its quest still runs is the companion handling's). An actor of
		// an encounter that ended (its quest stopped, by its own script) is an NPC as any: one shared already is shared on
		// plain (CheckRuns), one not shared yet goes as a fight's spawn would, hostile or fighting.
		const bool mayFollow = !a_actor->IsDead(false) && !NpcSync::IsOurCompanion(a_actor);
		if (const auto radiant = mayFollow ? FollowedRadiantOf(a_actor) : 0u) {
			// A radiant whose run our game follows with the owner's actors (RadiantSync::FollowsActors): theirs stand there, our
			// copies in its aliases; ours made for it (its start made one for each alias) is removed once our start of it is
			// done with it (AskFollowRemoval), never offered.
			AskFollowRemoval(a_actor, radiant, false);
			return 0;
		}
		auto encounter = mayFollow ? EncounterOf(a_actor) : AliasKey{};
		if (encounter.quest != 0 && EncounterRuns::Follows(encounter.quest)) {
			// A friend's run of the encounter that our game follows (EncounterRuns.h): its actors are theirs, our copies in
			// its aliases; one our game made for it (an alias their game left unshared: a reinforcement still disabled
			// there, an actor not shared yet) is removed once our start of it is done with it, never offered.
			AskFollowRemoval(a_actor, encounter.quest, false);
			return 0;
		}
		if (encounter.quest != 0 && encounters.IsStopped(encounter.quest, now)) {
			// A quest we stopped lately: never offered. Its actor still standing while the quest does not run is the stopped
			// run's, removed (Frame); with the quest running again it is a fresh roll's, left to that run (judged after
			// STOPPED_FOR).
			if (!QuestRunningHere(encounter.quest)) {
				pendingRemovals.push_back({ a_actor->GetHandle(), encounter.quest });
			}
			return 0;
		}
		if (encounter.quest != 0 && !QuestRunningHere(encounter.quest)) {
			encounter = {};
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		// Our own run of a radiant whose actors are made at runtime and stand in every game (RadiantSync::SharesActors): its
		// actor is ours to share calm too, from the moment it stands, so a friend's game has a copy to put in its alias.
		const auto ownedRadiant = mayFollow && encounter.quest == 0 ? OwnedRadiantOf(a_actor) : 0u;
		if (encounter.quest != 0) {
			// One fighting or hostile makes the run a fight (Encounters::FIGHT_STOP_WINDOW).
			if (encounters.OursSeen(encounter.quest, local, at, now, player && OursToShare(a_actor, player), EncounterKind(encounter.quest))) {
				if (encounterActors.size() >= MAX_ENCOUNTER_ACTORS) {
					encounterActors.clear();
				}
				encounterActors.try_emplace(local, a_actor->GetHandle());
			}
			// Our run's spot by its trigger and markers, read once a run: what tells a friend's run of the same encounter at
			// our trigger, wherever the actors of either stand (Encounters::SAME_SPOT).
			if (!encounters.Marked(encounter.quest) && encounters.Knows(encounter.quest)) {
				const auto marks = EncounterMarks(encounter.quest);
				encounters.OursMarked(encounter.quest, marks);
				if (++runsMarked <= LOGGED) {
					if (marks.empty()) {
						REX::INFO("Encounters: our {:08X} '{}' has no trigger in its aliases: a friend's run of it is at our spot by where our actors first stood", encounter.quest,
							QuestName(encounter.quest));
					} else {
						REX::INFO("Encounters: our {:08X} '{}' stands at its trigger ({:.0f},{:.0f},{:.0f}) with {} marker(s) near it: a friend's run of it shared within {:.0f} units of one is at our spot",
							encounter.quest, QuestName(encounter.quest), marks.front().x, marks.front().y, marks.front().z, marks.size() - 1, Encounters::SAME_SPOT);
					}
				}
			}
			// Judged at every look while the run is known and not stopped: inside its window it gives way to any earlier
			// encounter near it, and past it (or settled, or hurt) still to an earlier run of the same encounter at its spot, or
			// of a named character's anywhere (Encounters::Book::RivalOf).
			if (!settleRuns && encounters.Knows(encounter.quest) && !encounters.IsStopped(encounter.quest, now)) {
				const Encounters::Holds holds{ .unsettled = settleRuns, .talking = PlayerInTalk() };
				if (const auto rival = encounters.RivalOf(encounter.quest, TheirEncounters(), now, holds)) {
					StopEncounter(encounter.quest, *rival, now);
					return 0;
				}
			}
		}
		// A settler of our own world at a settlement another player's game runs, waiting to be put away (PutAway::SettlerAwaits):
		// the session has that player's settlers there. No id, so one shared before it was linked to its workbench is let go (NpcSync releases it).
		if (WorkshopSync::AwaitsPutAway(*a_actor)) {
			if (awaitingNoted.Size() >= MAX_BLOCKED_NOTED) {
				awaitingNoted.Clear();
			}
			const bool fighting = a_actor->IsInCombat();
			const auto say = awaitingNoted.Note(local, fighting);
			awaitingKept += say == PutAway::Awaiting::Say::kFirst;
			if (say != PutAway::Awaiting::Say::kNothing && ++awaitingLogged <= LOGGED * 2) {
				const auto was = ours.IdOf(local);
				REX::INFO("Spawns: {:08X}, our own settler at the host's settlement, waits to be put away{}: friends' games do not see it{}", local, fighting ? ", in a fight" : "",
					was != 0 ? std::format(" (let go of, shared as {:08X} before)", was) : std::string{});
			}
			return 0;
		}
		// Ours letting go of its spawn for a friend's twin that outranks it (PairOrHold): no id, so NpcSync releases it, and
		// it pairs once the server has dropped it. Given up after YIELD_WAIT, or once theirs is over: ours is shared again.
		if (const auto yield = yielding.find(local); yield != yielding.end()) {
			const auto twin = theirs.Find(yield->second.theirs);
			if (now - yield->second.since < YIELD_WAIT && twin && !twin->dead && !twin->gone) {
				return 0;
			}
			yielding.erase(yield);
		}
		if (const auto id = ours.IdOf(local)) {
			return id;  // dead or alive: ours until the server has its death
		}
		// A quest alias's creature the session saw die (QuestAliasDeaths.h): our catch-up or our own run made it anew.
		// Killed here and never shared, calm or fighting, so the fight that was won is not fought again in both games.
		if (encounter.quest == 0 && ownedRadiant == 0 && HeldForAliasDeath(a_actor, local, now)) {
			return 0;
		}
		if (sharesHeld) {
			return 0;  // the dev channel's sharehold
		}
		if (ours.Unsendable(local, handle)) {
			return 0;  // of a mod the session lacks: it waits for no place either
		}
		// A settler our game made at run time (a beacon's recruit) at a settlement our game runs for the session (the
		// shared workshop, SettlerSpawns.h): ours to share calm too, from the moment it stands, as a spawn of a kind of its
		// own that names its workbench, in one of the settlers' places. With none of those left it is as it was before the
		// rule: shared while it fights, as any NPC our game made, and not while it is calm (said once).
		auto settlerBench = player && mayFollow && encounter.quest == 0 && ownedRadiant == 0 ? WorkshopSync::SettlerBenchToShare(*a_actor) : 0u;
		if (settlerBench != 0) {
			switch (SettlerSpawns::OfferAs(ours.HasRoom(SpawnPlaces::Group::kSettler), OursToShare(a_actor, player))) {
			case SettlerSpawns::As::kSettler:
				break;
			case SettlerSpawns::As::kFight:
				settlerBench = 0;
				break;
			case SettlerSpawns::As::kWait:
				if (settlersHeldNoted.size() >= MAX_BLOCKED_NOTED) {
					settlersHeldNoted.clear();
				}
				if (settlersHeldNoted.insert(local).second) {
					++settlersHeld;
					REX::INFO("Spawns: {:08X}, a settler of our workbench {:08X}, waits: {} settlers are shared already, as many as a game shares at once; friends' games do not see it", local,
						settlerBench, ours.Count(SpawnPlaces::Group::kSettler));
				}
				return 0;
			}
		}
		// A creature our game made that walks with an NPC our game runs (LedCreatures.h: a supply line's pack brahmin, GitHub
		// #813): ours to share calm too, as a plain spawn, in one of LedCreatures::MAX_SHARED places. Past them it waits (said
		// once); one that fights is a fight's spawn as before.
		std::uint32_t ledBy = 0;
		if (player && mayFollow && encounter.quest == 0 && ownedRadiant == 0 && settlerBench == 0) {
			std::erase_if(ledOffered, [](std::uint32_t a_local) { return !ours.Shares(a_local); });
			const auto look = LedFactsOf(a_actor, player);
			switch (LedCreatures::Decide(look.facts, ledOffered.size())) {
			case LedCreatures::Verdict::kNo:
				// Linked to a living actor and calm, yet not led: said once for each, a few lines in all, with the fact that
				// failed, so "never shared" can be told from "never seen" (the scan sees only actors in high process).
				if (look.facts.leader && !look.facts.fights) {
					if (ledMissNoted.size() >= MAX_BLOCKED_NOTED) {
						ledMissNoted.clear();
					}
					if (ledMissNoted.insert(local).second && ++ledMissLogged <= LOGGED) {
						REX::INFO("Spawns: {:08X} (race {:08X}) is linked to the living {:08X} but not shared as walking with it: {}", local,
							a_actor->race ? a_actor->race->GetFormID() : 0, look.leader, LedCreatures::Failing(look.facts));
					}
				}
				break;
			case LedCreatures::Verdict::kShare:
				ledBy = look.leader;
				break;
			case LedCreatures::Verdict::kWait:
				if (ledHeldNoted.size() >= MAX_BLOCKED_NOTED) {
					ledHeldNoted.clear();
				}
				if (ledHeldNoted.insert(local).second) {
					++ledHeld;
					REX::INFO("Spawns: {:08X}, walking with our NPC {:08X}, waits: {} creatures led so are shared already", local, look.leader, ledOffered.size());
				}
				return 0;
			}
		}
		// A companion our game made at run time (MadeCompanions.h: a robot built at the robot workbench, GitHub #927): ours to
		// share calm too, as a plain spawn, recruited, dismissed or not recruited yet. Looked at before OursToShare, which
		// refuses our companion: the Companions' own handling takes a plugin's reference only.
		MadeCompanions::Facts made;
		bool                  madeOne = false;
		if (player && encounter.quest == 0 && ownedRadiant == 0 && settlerBench == 0 && ledBy == 0) {
			std::erase_if(madeOffered, [](std::uint32_t a_local) { return !ours.Shares(a_local); });
			made = MadeFactsOf(a_actor, player);
			switch (MadeCompanions::Decide(made, madeOffered.size())) {
			case MadeCompanions::Verdict::kNo:
				break;
			case MadeCompanions::Verdict::kShare:
				madeOne = true;
				break;
			case MadeCompanions::Verdict::kWait:
				// One reported already and not answered yet is asked again as before: it holds its place.
				if (madeOffered.contains(local)) {
					madeOne = true;
					break;
				}
				if (madeHeldNoted.size() >= MAX_BLOCKED_NOTED) {
					madeHeldNoted.clear();
				}
				if (madeHeldNoted.insert(local).second) {
					++madeHeld;
					REX::INFO("Spawns: {:08X}, {}, waits: {} made at run time are shared already; friends' games do not see it", local, MadeCompanions::Name(made), madeOffered.size());
				}
				return 0;
			}
		}
		if (!player || (encounter.quest == 0 && ownedRadiant == 0 && settlerBench == 0 && ledBy == 0 && !madeOne && !OursToShare(a_actor, player))) {
			return 0;
		}
		// A calm encounter actor takes one of MAX_CALM places; past them it waits (said once), so a fight's spawns have the
		// rest of our share. One fighting or hostile goes as any fight's spawn. A radiant's calm actor (ownedRadiant) is
		// one, two or three to a job: shared without a place, said in the log.
		const bool calm = encounter.quest != 0 && !OursToShare(a_actor, player);
		if (calm && calmOffered.size() >= Encounters::MAX_CALM) {
			if (calmHeldNoted.size() >= MAX_BLOCKED_NOTED) {
				calmHeldNoted.clear();
			}
			if (calmHeldNoted.insert(local).second) {
				++calmHeld;
				REX::INFO("Encounters: {:08X}, a calm actor of our {:08X} '{}', waits: {} calm actors are shared already", local, encounter.quest, QuestName(encounter.quest), calmOffered.size());
			}
			return 0;
		}
		const auto base = BaseToPlace(a_actor);
		if (const auto block = SpawnBook::ShareBlock(base, Placeable(at)); block != SpawnBook::Block::kNone) {
			NoteBlocked(a_actor, local, block,
				encounter.quest != 0 ? "a random encounter's" :
				ownedRadiant != 0    ? "a shared radiant's, made by its start" :
				settlerBench != 0    ? "a settler of a settlement our game runs" :
				ledBy != 0           ? "a creature walking with an NPC our game runs" :
				madeOne              ? "a companion made at run time" :
				                       "hostile to our player or fighting");
			return 0;
		}
		// No place left for a fight's: it waits, before its twins are looked for (a walk of every friend's spawn). While more
		// wait than fit, NpcSync's scan offers them nearest first (WaveOrder.h). One shared already keeps its place.
		if (settlerBench == 0 && !ours.Shares(local) && !ours.HasRoom(SpawnPlaces::Group::kFight)) {
			NoteWaitsForPlace(local, now);
			return 0;
		}
		// A quest alias's creature (QuestActors.h): named with its alias. One a friend's game shares already is not
		// reported (the server would refuse it): ours pairs with theirs (Frame). An encounter's actor names its encounter
		// quest instead, with no twin: each game's run is its own.
		// A settler names its workbench in the quest's place, with no alias and no twin: the host's game alone has it.
		auto key = encounter;
		auto kind = Protocol::SpawnKind::kEncounter;
		AliasKey plainKey;  // the key of one shared plain because a friend's game shares that alias's already (QuestActors::ShareAs::kPlain)
		if (settlerBench != 0) {
			key = { settlerBench, 0 };
			kind = Protocol::SpawnKind::kSettler;
		} else if (encounter.quest == 0 && ownedRadiant != 0) {
			kind = Protocol::SpawnKind::kPlain;
		} else if (encounter.quest == 0 && ledBy != 0) {
			// Calm, its leader's: no quest key and no twin (each game's quest makes its enemies, not this).
			kind = Protocol::SpawnKind::kPlain;
		} else if (encounter.quest == 0 && madeOne) {
			// Its player's own: no quest key, and no twin (a friend's robot of the same build is another robot).
			kind = Protocol::SpawnKind::kPlain;
		} else if (encounter.quest == 0) {
			// Its keys and its twins, read afresh at each scan while it is not shared (QuestActors::ReportAs).
			const bool enemy = EnemyOfOurs(a_actor);
			const auto keys = KeysOf(a_actor, enemy);
			const auto own = OwnFacts(a_actor, enemy, keys.otherSystem);
			const auto canonical = KeyOf(keys);
			bool       waiting = false, taken = false;
			std::uint32_t twin = 0;
			for (const auto id : theirs.Ids()) {
				const auto copy = theirs.Find(id);
				if (!copy) {
					continue;
				}
				taken = taken || (canonical.quest != 0 && copy->spawn.kind == Protocol::SpawnKind::kQuestActor && copy->spawn.quest == canonical.quest && copy->spawn.alias == canonical.alias);
				if (!waiting && !paired.contains(id) && IsTwinOf(own, keys, id, *copy)) {
					waiting = true;
					twin = id;
				}
			}
			switch (QuestActors::ReportAs({ canonical.quest, canonical.alias }, waiting, taken)) {
			case QuestActors::ShareAs::kWait:
				if (twinsNoted.size() >= MAX_BLOCKED_NOTED) {
					twinsNoted.clear();
				}
				if (twinsNoted.insert(local).second) {
					++twinsHeld;
					REX::INFO("Spawns: {:08X}{} is not shared: player {}'s {:08X} is its twin, and ours pairs with it", local,
						canonical.quest != 0 ? std::format(", our quest {:08X}'s from alias {},", canonical.quest, canonical.alias) : std::string{ ", placed where a friend's game placed theirs," },
						theirs.Find(twin) ? theirs.Find(twin)->spawn.playerId : 0, twin);
				}
				return 0;
			case QuestActors::ShareAs::kKeyed:
				key = canonical;
				kind = Protocol::SpawnKind::kQuestActor;
				break;
			case QuestActors::ShareAs::kPlain:
				kind = Protocol::SpawnKind::kPlain;
				plainKey = canonical;
				break;
			}
		}
		const bool settler = SettlerSpawns::IsSettler(kind);
		// An encounter's actor stands Encounters::SHARE_SETTLE before it is offered, unless it fights already: a corpse the
		// run makes (killed by its own script as it loads) dies meanwhile and is never shared. One reported already and not
		// answered yet is asked again as before.
		if (kind == Protocol::SpawnKind::kEncounter && !ours.Shares(local)) {
			if (!shareSettle.Ready(local, now, a_actor->IsInCombat())) {
				return 0;
			}
		}
		const auto id = ours.Offer(local, handle, now, [](std::uint32_t a_id) { return theirs.Knows(a_id); }, SpawnPlaces::GroupOf(kind));
		if (!id) {
			return 0;
		}
		settlersShared += settler;
		if (ledBy != 0 && ledOffered.insert(local).second) {
			++ledShared;
		}
		if (madeOne && madeOffered.insert(local).second) {
			++madeShared;
		}
		if (kind == Protocol::SpawnKind::kEncounter) {
			shareSettle.Forget(local);  // offered: its wait is over
			offeredEncounter[*id] = key.quest;
			if (calm) {
				calmOffered.insert(*id);
			}
			++encountersShared;
		}
		outgoing.push_back(Protocol::Encode(Protocol::Spawn{ 0, *id, base, at.cell, at.worldspace, at.x, at.y, at.z, Protocol::FiniteOr(a_actor->data.angle.z, 0.0f), key.quest, key.alias, kind }, Protocol::MessageType::kReportSpawn));
		++reported;
		keyedReported += kind == Protocol::SpawnKind::kQuestActor;
		if (kind == Protocol::SpawnKind::kQuestActor) {
			reportedKeyed.insert(local);  // its rank as a twin (QuestActors::Yields)
		} else {
			reportedKeyed.erase(local);
		}
		if (plainKey.quest != 0 && ++keyTakenPlain <= LOGGED) {
			REX::INFO("Spawns: {:08X}, our quest {:08X}'s from alias {}, is shared plain: a friend's game shares that alias's already, and none of theirs is its twin here", local,
				plainKey.quest, plainKey.alias);
		}
		radiantActorsShared += ownedRadiant != 0;
		if (logged < LOGGED || (settler ? settlersShared <= LOGGED : kind != Protocol::SpawnKind::kPlain && (keyedReported <= LOGGED || encountersShared <= LOGGED)) ||
			(ownedRadiant != 0 && radiantActorsShared <= LOGGED) || (ledBy != 0 && ledShared <= LOGGED) || (madeOne && madeShared <= LOGGED)) {
			++logged;
			REX::INFO("Spawns: sharing {:08X} (base {:08X}) as {:08X}{}", local, base, *id,
				settler                                  ? std::format(", our {} of workbench {:08X}{}", a_actor->race && (static_cast<std::uint32_t>(a_actor->race->data.flags) & QuestActors::RACE_ALLOWS_DIALOGUE) == 0 ? "animal" : "settler", key.quest, OursToShare(a_actor, player) ? "" : " (calm)") :
				kind == Protocol::SpawnKind::kQuestActor ? std::format(", our quest {:08X}'s creature from alias {}", key.quest, key.alias) :
				kind == Protocol::SpawnKind::kEncounter  ? std::format(", our encounter {:08X} '{}' alias {}{}", key.quest, QuestName(key.quest), key.alias, calm ? " (calm)" : "") :
				ownedRadiant != 0                        ? std::format(", made by our shared radiant {:08X} '{}'{}", ownedRadiant, QuestName(ownedRadiant), OursToShare(a_actor, player) ? "" : " (calm)") :
				ledBy != 0                               ? std::format(", walking with our NPC {:08X} (calm)", ledBy) :
				madeOne                                  ? std::format(", {}{}", MadeCompanions::Name(made), made.fights ? "" : " (calm)") :
				                                           std::string{});
		}
		return 0;  // not until the server grants it
	}

	std::uint32_t ShareFrame(RE::TESObjectREFR* a_frame, bool a_share)
	{
		if (!a_frame || !a_share || LocalPlayer() == 0) {
			return 0;
		}
		const auto local = a_frame->GetFormID();
		if (!Protocol::IsSpawnRef(local) || theirs.IdOf(local) != 0 || Leaving(local)) {
			return 0;
		}
		const auto handle = a_frame->GetHandle().get_handle();
		if (ours.LetGoOfOther(local, handle)) {
			ForgetOffered(local);
		}
		if (const auto id = ours.IdOf(local)) {
			return id;
		}
		std::erase_if(ownFrames, [](std::uint32_t a_local) { return !ours.Shares(a_local); });
		const auto base = a_frame->GetObjectReference();
		const auto at = SpotOf(a_frame);
		if (!base || !Protocol::IsShareableRef(base->GetFormID()) || !Placeable(at)) {
			return 0;
		}
		const auto id = ours.Offer(local, handle, Clock::now(), [](std::uint32_t a_id) { return theirs.Knows(a_id); }, SpawnPlaces::Group::kFrame);
		if (!id) {
			return 0;
		}
		ownFrames.insert(local);
		outgoing.push_back(Protocol::Encode(Protocol::Spawn{ 0, *id, base->GetFormID(), at.cell, at.worldspace, at.x, at.y, at.z, Protocol::FiniteOr(a_frame->data.angle.z, 0.0f), 0, 0, Protocol::SpawnKind::kFrame }, Protocol::MessageType::kReportSpawn));
		++framesReported;
		REX::INFO("Spawns: sharing our frame {:08X} (base {:08X}) at ({:.0f},{:.0f},{:.0f}) in {:08X} as {:08X}", local, base->GetFormID(), at.x, at.y, at.z, at.cell ? at.cell : at.worldspace, *id);
		return 0;  // not until the server grants it
	}

	RE::NiPointer<RE::TESObjectREFR> FrameCopyOf(std::uint32_t a_owner, const Protocol::ParkedFrame& a_parked, float a_radius)
	{
		const auto id = theirs.FrameAt(a_owner, a_parked.base, { a_parked.cell, a_parked.worldspace, a_parked.x, a_parked.y, a_parked.z }, a_radius);
		const auto it = id != 0 ? placed.find(id) : placed.end();
		const auto ref = it != placed.end() ? it->second.handle.get() : RE::NiPointer<RE::TESObjectREFR>{};
		return ref && !ref->IsDeleted() && !ref->IsDisabled() && ref->GetParentCell() ? ref : nullptr;
	}

	bool FrameCopyAt(std::uint32_t a_owner, const Protocol::ParkedFrame& a_parked, float a_radius)
	{
		return FrameCopyOf(a_owner, a_parked, a_radius) != nullptr;
	}

	std::uint32_t FrameCopyOwnerOf(std::uint32_t a_local)
	{
		const auto id = theirs.IdOf(a_local);
		const auto copy = id != 0 && placed.contains(id) ? theirs.Find(id) : nullptr;
		return copy ? copy->spawn.playerId : 0;
	}

	UnseenAttacker::Copy CopyState(std::uint32_t a_id)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto copy = theirs.Find(a_id);
		if (!copy || !player) {
			return {};
		}
		const auto why = whyNow.find(a_id);
		return { copy->local != 0      ? SpawnBook::Theirs::Why::kHasCopy :
			     copy->dead || copy->gone ? SpawnBook::Theirs::Why::kOver :
			     why != whyNow.end()      ? why->second :
			                                SpawnBook::Theirs::Why::kPlace,  // not looked at yet
			RemoteEdits::Distance(copy->at, SpotOf(player)) };
	}

	void Unsent(const Protocol::Spawn& a_report, bool a_base)
	{
		const auto local = ours.LocalUnanswered(a_report.refId);
		if (!ours.Unsent(a_report.refId, a_base, Clock::now())) {
			return;
		}
		offeredEncounter.erase(a_report.refId);
		if (++unsent <= LOGGED) {
			REX::INFO("Spawns: {:08X} (base {:08X}) is not shared: {}; its place is free for another", local, a_report.base,
				a_base ? "it is of a mod the host's game lacks" : "it stands in a place the host's game lacks");
		}
	}

	void PluginsChanged()
	{
		ours.PluginsChanged();
	}

	std::uint32_t LocalOf(std::uint32_t a_id)
	{
		if (const auto local = ours.LocalOf(a_id)) {
			return local;
		}
		return theirs.LocalOf(a_id);
	}

	std::uint32_t IdOf(std::uint32_t a_local)
	{
		if (const auto id = ours.IdOf(a_local)) {
			return id;
		}
		return theirs.IdOf(a_local);
	}

	std::uint32_t OwnIdOf(std::uint32_t a_local)
	{
		return ours.IdOf(a_local);
	}

	std::uint32_t CopyIdOf(std::uint32_t a_local)
	{
		return theirs.IdOf(a_local);
	}

	void RemoveFollowedActor(std::uint32_t a_local, std::uint32_t a_quest)
	{
		const auto actor = SaveGuard::LookUp<RE::Actor>(a_local);
		if (!actor || actor->IsDeleted() || !Protocol::IsSpawnRef(a_local) || theirs.IdOf(a_local) != 0 || NpcSync::IsOurCompanion(actor) || Leaving(a_local)) {
			return;
		}
		if (!CreatedBy(actor, a_quest)) {
			// The alias holds an NPC the quest's start didn't make (its conditions filled it with another quest's actor, or a
			// settler): the alias is forced away from it, and it stays as it is.
			++followKept;
			if (followKept <= LOGGED) {
				REX::INFO("Encounters: {:08X}, held by an alias of {:08X} '{}' that is forced onto our copy of the owner's actor, stays: the quest's start didn't make it", a_local, a_quest,
					QuestName(a_quest));
			}
			return;
		}
		if (std::ranges::contains(followRemovals, a_local, &FollowRemoval::local)) {
			return;  // asked already: it goes once it may (RemoveFollowed)
		}
		++followRemoved;
		if (followRemoved <= LOGGED) {
			REX::INFO("Encounters: {:08X}, made by our game for {:08X} '{}', goes: its alias is forced onto our copy of the owner's actor", a_local, a_quest, QuestName(a_quest));
		}
		AskFollowRemoval(actor, a_quest, true);
	}

	bool DisableFollowed(std::uint32_t a_local, std::uint32_t a_quest)
	{
		const auto actor = SaveGuard::LookUp<RE::Actor>(a_local);
		if (!actor || actor->IsDeleted() || actor->IsDisabled() || actor->Get3D() || !Protocol::IsSpawnRef(a_local) || theirs.IdOf(a_local) != 0 ||
			NpcSync::IsOurCompanion(actor) || Leaving(a_local) || !CreatedBy(actor, a_quest)) {
			return false;
		}
		if (followDisabled.size() >= MAX_FOLLOW_DISABLED) {
			std::erase_if(followDisabled, [](const auto& a_entry) { return !a_entry.second.get(); });
		}
		if (followDisabled.size() >= MAX_FOLLOW_DISABLED) {
			return false;  // left enabled, as before: it goes by the scan's removal or the 30 s limit once its alias is forced
		}
		EffectTasks::Retire(actor);
		Trace::Mark(Trace::MarkId::kDisable, actor->GetFormID());  // the engine trace's ring, when it records
		actor->Disable();
		followDisabled[a_local] = actor->GetHandle();
		OurActs::Note(a_local, OurActs::By::kEncounters, OurActs::Act::kDisabled);
		if (++followDisabledCount <= LOGGED) {
			REX::INFO("Encounters: {:08X}, made by our game for {:08X} '{}' and not loaded, is disabled: our game follows a friend's run of it, whose actor fills its alias "
					  "(goes once the alias is forced onto our copy)",
				a_local, a_quest, QuestName(a_quest));
		}
		return true;
	}

	void Add(const Protocol::Spawn& a_given)
	{
		// A friend's word for an encounter's actor is taken only when the quest it names is an encounter in our game's
		// files (Encounters::IsEncounter): otherwise it is a plain spawn here, with the twin rule and the unique bases as for
		// any (a kind a game made up would skip the twin refusal and place a second of a named character).
		auto a_spawn = a_given;
		if (a_spawn.kind == Protocol::SpawnKind::kEncounter && !EncounterQuestHere(a_spawn.quest)) {
			++kindsVetoed;
			if (kindsVetoed <= LOGGED) {
				REX::WARN("Spawns: player {}'s {:08X} names {:08X} as its encounter quest, which is no random encounter here; taken as a plain spawn", a_spawn.playerId, a_spawn.refId, a_spawn.quest);
			}
			a_spawn.kind = Protocol::SpawnKind::kPlain;
			a_spawn.quest = 0;
			a_spawn.alias = 0;
		}
		// A settler (SettlerSpawns.h; the server passes the kind on from the game that runs the settlement alone) is taken
		// as one only when what it names is a settlement's workbench in our game's files: otherwise it is a plain spawn
		// here, placed as any.
		if (SettlerSpawns::IsSettler(a_spawn.kind)) {
			const bool workbench = WorkshopSync::IsWorkbenchAnchor(SaveGuard::LookUp<RE::TESObjectREFR>(a_spawn.quest));
			if (!workbench) {
				++settlersVetoed;
				if (settlersVetoed <= LOGGED) {
					REX::WARN("Spawns: player {}'s {:08X} names {:08X} as its settlement's workbench, which is none here; taken as a plain spawn", a_spawn.playerId, a_spawn.refId, a_spawn.quest);
				}
			}
			a_spawn = SettlerSpawns::Taken(a_spawn, workbench);
		}
		// A power armor frame has places of its own beside a fight's (SpawnPlaces.h), so one that is none in our game's files
		// is not placed as an NPC in their stead: we know nothing of it.
		if (a_spawn.kind == Protocol::SpawnKind::kFrame && !Equipment::IsPowerArmorFrame(RE::TESForm::GetFormByID(a_spawn.base))) {
			++framesVetoed;
			if (framesVetoed <= LOGGED) {
				REX::WARN("Spawns: player {}'s {:08X} is shared as a power armor frame, but {:08X} is none here; not placed", a_spawn.playerId, a_spawn.refId, a_spawn.base);
			}
			return;
		}
		// An encounter's actor its owner shares on plain, under its id, as its encounter ends (Encounters.h): the record
		// takes the kind, our copy stays as it is, and no encounter runs at its spot any more for our book.
		if (const auto known = theirs.Find(a_spawn.refId);
			known && known->spawn.playerId == a_spawn.playerId && known->spawn.kind == Protocol::SpawnKind::kEncounter && a_spawn.kind == Protocol::SpawnKind::kPlain && known->spawn.base == a_spawn.base) {
			const auto quest = known->spawn.quest;
			theirs.Rekind(a_spawn.refId, a_spawn);
			++theirsOver;
			if (theirsOver <= LOGGED) {
				REX::INFO("Encounters: player {}'s {:08X} is shared on plain: their encounter {:08X} '{}' is over; our copy {:08X} stays", a_spawn.playerId, a_spawn.refId, quest, QuestName(quest), known->local);
			}
			return;
		}
		if (const auto known = theirs.Find(a_spawn.refId); known && known->local != 0) {
			REX::INFO("Spawns: player {} shared {:08X} again; our copy {:08X} of it goes", a_spawn.playerId, a_spawn.refId, known->local);
			Discard(a_spawn.refId);  // an old one under the same id: it is over
		}
		if (theirs.Add(a_spawn, LocalPlayer())) {
			++received;
			// Its number in the server's order (Encounters.h): the same in every game, so two games that rolled encounters at
			// one spot agree on which was first.
			theirSeq[a_spawn.refId] = encounters.Next();
			theirHeard[a_spawn.refId] = Clock::now();
			NpcSync::ForgetSpawn(a_spawn.refId);
			const bool encounter = a_spawn.kind == Protocol::SpawnKind::kEncounter;
			const bool settler = SettlerSpawns::IsSettler(a_spawn.kind);
			encountersReceived += encounter;
			settlersReceived += settler;
			if (logged < LOGGED || (encounter && encountersReceived <= LOGGED) || (settler && settlersReceived <= LOGGED)) {
				++logged;
				REX::INFO("Spawns: player {} shares {:08X} (base {:08X}) at ({:.0f},{:.0f},{:.0f}) cell {:08X} ws {:08X}{}", a_spawn.playerId, a_spawn.refId, a_spawn.base, a_spawn.x,
					a_spawn.y, a_spawn.z, a_spawn.cell, a_spawn.worldspace,
					encounter ? std::format(", their encounter {:08X} '{}' alias {}", a_spawn.quest, QuestName(a_spawn.quest), a_spawn.alias) :
					settler   ? std::format(", their settler of workbench {:08X}", a_spawn.quest) :
					            std::string{});
			}
		} else if (!theirs.Knows(a_spawn.refId) && a_spawn.playerId != LocalPlayer() && ++turnedAway <= LOGGED) {
			REX::WARN("Spawns: player {}'s {:08X} (base {:08X}) has no copy here: our book of friends' NPCs is full", a_spawn.playerId, a_spawn.refId, a_spawn.base);
		}
	}

	void OnOwners(const std::vector<Protocol::ActorOwner>& a_owners)
	{
		const auto now = Clock::now();
		for (const auto& owner : a_owners) {
			if (!Protocol::IsSpawnRef(owner.refId)) {
				// A friend's NPC our game has no reference of (Absent): over for its owner when another game takes it (that
				// game's next state books it afresh). When nobody runs it, our copy is kept a moment (Theirs::Unrun): its
				// owner's game may have handed it to ours, which cannot claim it, and takes it back (HandOffClaim.h).
				if (const auto copy = theirs.Find(owner.refId)) {
					if (owner.playerId == 0) {
						theirs.Unrun(owner.refId, now);
					} else if (owner.playerId != copy->spawn.playerId) {
						theirs.Gone(owner.refId);
					} else if (theirs.RunAgain(owner.refId)) {
						++unrunKept;
						if (absentLogged < LOGGED) {
							++absentLogged;
							REX::INFO("Spawns: player {} runs {:08X} again, which nobody ran for a moment (handed to a game that could not take it): our copy of it is kept", owner.playerId, owner.refId);
						}
					}
				}
				continue;
			}
			if (ours.Holds(owner.refId)) {
				const bool wasConfirmed = ours.LocalOf(owner.refId) != 0;
				ours.Answered(owner.refId, owner.playerId, LocalPlayer(), now);
				if (!wasConfirmed) {
					owner.playerId == LocalPlayer() ? ++granted : ++refused;
					// Our grant's number in the server's order (Encounters.h), taken by the encounter run whose actor it is.
					const auto seq = encounters.Next();
					if (const auto offered = offeredEncounter.find(owner.refId); offered != offeredEncounter.end()) {
						if (owner.playerId == LocalPlayer()) {
							encounters.OursGranted(offered->second, seq);
						} else {
							offeredEncounter.erase(offered);
						}
					}
				}
				if (!ours.Holds(owner.refId)) {
					offeredEncounter.erase(owner.refId);  // refused, or let go of
				}
				continue;
			}
			if (owner.playerId == 0) {
				theirs.Gone(owner.refId);
			}
		}
	}

	void OnState(const Protocol::ActorState& a_state)
	{
		theirs.Moved(a_state.refId, RemoteEdits::SpotOf(a_state), a_state.heading, Clock::now());
	}

	bool Absent(const Protocol::ActorState& a_state, std::uint32_t a_owner)
	{
		const auto id = a_state.refId;
		if (!Protocol::IsShareableRef(id) || a_owner == 0 || a_owner == LocalPlayer()) {
			return false;
		}
		const auto known = theirs.Find(id);
		const auto knownOwner = known && !known->gone ? known->spawn.playerId : 0;
		// Ours, or far from our player, first: the base (the roll and its forms) only for one the book is to take.
		const bool here = RE::TESForm::GetFormByID(id) != nullptr;
		const auto at = RemoteEdits::SpotOf(a_state);
		const auto player = here ? nullptr : RE::PlayerCharacter::GetSingleton();
		const bool near = player && player->GetParentCell() && RemoteEdits::Within(RemoteEdits::Distance(at, SpotOf(player)), SpawnBook::KEEP_RANGE);
		const auto base = here || !near || knownOwner == a_owner ? 0 : SpawnBook::AbsentBase(NpcSync::RollOf(id), [](std::uint32_t a_npc) { return BaseOf(RE::TESForm::GetFormByID(a_npc)); });
		switch (SpawnBook::DecideAbsent(here, near, knownOwner, a_owner, base)) {
		case SpawnBook::AbsentStep::kOurs:
			return false;
		case SpawnBook::AbsentStep::kFar:
			// A copy placed goes as any does past KEEP_RANGE (Theirs::Decide), its states moving it meanwhile; a booking with
			// none is let go, so far NPCs never fill the book.
			if (known && known->local != 0) {
				if (knownOwner != a_owner) {
					return false;
				}
				OnState(a_state);
				return true;
			}
			if (known) {
				theirs.Forget(id);
				seenAt.erase(id);
			}
			return false;
		case SpawnBook::AbsentStep::kKnown:
			OnState(a_state);
			return true;
		case SpawnBook::AbsentStep::kNoBase:
			if (absentNoBase.size() >= MAX_BLOCKED_NOTED) {
				absentNoBase.clear();
			}
			if (auto& noBase = absentNoBase.try_emplace(id, NoBase{ Clock::now() }).first->second;
				!noBase.said && Clock::now() - noBase.since >= NpcRoll::IDENTITY_WAIT && absentLogged < LOGGED) {
				noBase.said = true;
				++absentLogged;
				REX::INFO("Spawns: player {} runs {:08X}, which our game has no reference of (its cell is not loaded here), and {}: no copy of it here yet", a_owner, id,
					NpcSync::RollOf(id) ? "none of the NPCs its roll names is one we place" : "no roll of it has come to name what to place it from");
			}
			return false;
		case SpawnBook::AbsentStep::kAdd:
			break;
		}
		// Booked afresh: a copy of an old booking (another owner's, or one let go of) goes first.
		if (known) {
			if (known->local != 0) {
				Discard(id);
			}
			theirs.Forget(id);
			seenAt.erase(id);
		}
		if (!theirs.Add(Protocol::Spawn{ a_owner, id, base, at.cell, at.worldspace, at.x, at.y, at.z, a_state.heading }, LocalPlayer())) {
			return false;
		}
		absentNoBase.erase(id);
		++absentBooked;
		if (absentLogged < LOGGED) {
			++absentLogged;
			REX::INFO("Spawns: player {} runs {:08X}, which our game has no reference of (a temporary reference a quest of theirs took out of a cell we have not loaded): our copy of it is placed from {:08X} (roll {:08X}) at ({:.0f},{:.0f},{:.0f}) in {:08X}",
				a_owner, id, base, NpcSync::RollOf(id) ? NpcSync::RollOf(id)->originalBase : 0, at.x, at.y, at.z, at.cell ? at.cell : at.worldspace);
		}
		return true;
	}

	bool IsAbsent(std::uint32_t a_id)
	{
		const auto copy = Protocol::IsSpawnRef(a_id) ? nullptr : theirs.Find(a_id);
		return copy && !SpawnBook::Theirs::PlacedSuit(copy->spawn);
	}

	Suit PlacedSuit(const Protocol::ActorState& a_state, std::uint32_t a_owner, std::uint32_t a_base)
	{
		const auto id = a_state.refId;
		if (const auto known = theirs.Find(id); known && !known->gone && known->spawn.playerId == a_owner && known->spawn.base == a_base && SpawnBook::Theirs::PlacedSuit(known->spawn)) {
			OnState(a_state);
			return Suit::kKnown;
		}
		if (IsAbsent(id)) {  // booked as an NPC before their word of it came: its copy goes first
			Discard(id, false);
			theirs.Forget(id);
		}
		DropPlacedSuit(id);
		const auto at = RemoteEdits::SpotOf(a_state);
		if (!theirs.Add(Protocol::Spawn{ a_owner, id, a_base, at.cell, at.worldspace, at.x, at.y, at.z, a_state.heading, 0, 0, Protocol::SpawnKind::kFrame }, LocalPlayer())) {
			return Suit::kNone;
		}
		REX::INFO("Spawns: frame {:08X} (base {:08X}) is player {}'s own suit, at ({:.0f},{:.0f},{:.0f}) in {:08X}; a copy of it stands there, and ours stays our world's", id, a_base, a_owner, at.x, at.y, at.z,
			at.cell ? at.cell : at.worldspace);
		return Suit::kNew;
	}

	void DropPlacedSuit(std::uint32_t a_id)
	{
		// Asked at every state of any NPC a friend runs (ParkedSuits::TakesState): a friend's NPC our game has no reference of
		// (Absent) is under a plugin's id too, and its copy stays.
		if (!theirs.HoldsSuit(a_id)) {
			return;
		}
		if (theirs.LocalOf(a_id) != 0) {
			Discard(a_id);
		}
		theirs.Forget(a_id);
		seenAt.erase(a_id);
	}

	bool IsPlacedSuit(std::uint32_t a_id)
	{
		const auto copy = theirs.Find(a_id);
		return copy && !copy->gone && SpawnBook::Theirs::PlacedSuit(copy->spawn);
	}

	std::vector<SuitCopy> SuitCopies()
	{
		std::vector<SuitCopy> out;
		for (const auto& [id, copy] : placed) {
			const auto spawn = theirs.Find(id);
			if (spawn && SpawnBook::Theirs::PlacedSuit(spawn->spawn)) {
				out.push_back({ id, spawn->spawn.playerId, copy.handle });
			}
		}
		return out;
	}

	bool Expects(std::uint32_t a_id)
	{
		const auto copy = theirs.Find(a_id);
		return copy && !copy->dead && !copy->gone;
	}

	void OnFrameKit(const Protocol::FrameKit& a_kit)
	{
		const auto copy = theirs.Find(a_kit.spawnId);
		if (!copy || copy->spawn.playerId != a_kit.playerId || !Equipment::IsPowerArmorFrame(RE::TESForm::GetFormByID(copy->spawn.base))) {
			REX::INFO("Spawns: player {}'s pieces for frame {:08X} name no frame of theirs we know; dropped", a_kit.playerId, a_kit.spawnId);
			return;
		}
		++kitsHeardCount;
		kitsHeard[a_kit.spawnId] = { a_kit.kit, ++kitsNumbered };
		REX::INFO("Spawns: player {}'s frame {:08X} holds {} pieces now; our copy shows them as it may", a_kit.playerId, a_kit.spawnId, FrameKit::PiecesOf(a_kit.kit).items.size());
	}

	bool GivenBack(const Protocol::FrameReturn& a_return)
	{
		if (FrameLoan::ChoosePlace(a_return) != FrameLoan::Place::kMove) {
			return false;
		}
		const RemoteEdits::Spot at{ a_return.cell, a_return.worldspace, a_return.x, a_return.y, a_return.z };
		const auto              copy = theirs.Find(a_return.spawnId);
		const float             from = copy ? RemoteEdits::Distance(copy->at, at) : -1.0f;
		if (!theirs.GivenBack(a_return.spawnId, at, a_return.heading, Clock::now())) {
			return false;
		}
		REX::INFO("Spawns: player {}'s frame {:08X} was given back at ({:.0f},{:.0f},{:.0f}) in {:08X}, {:.0f} units from where our book had it; our copy stands there now", copy->spawn.playerId,
			a_return.spawnId, at.x, at.y, at.z, at.cell ? at.cell : at.worldspace, from);
		return true;
	}

	void ApplyDeath(const Protocol::ActorDeath& a_death)
	{
		if (!Protocol::IsSpawnRef(a_death.refId) && !IsAbsent(a_death.refId)) {
			return;
		}
		std::uint32_t local = 0;
		auto          whose = CopyKill::Whose::kCopy;
		if (theirs.Knows(a_death.refId)) {
			local = theirs.Died(a_death.refId);
			copiesKilled += local != 0;
		} else if ((local = ours.LocalOf(a_death.refId)) != 0) {
			whose = Protocol::KillerOf(a_death) != 0 ? CopyKill::Whose::kOwnByPlayer : CopyKill::Whose::kOwnByNobody;
			// A friend's copy of ours fell, while ours has a health with no end here (an infinite maximum: a script or the
			// console made it immortal). Nothing fells it in our game, and a friend's damage on it is refused (DamageHold):
			// it stands, as an essential one does.
			if (const auto actor = SaveGuard::LookUp<RE::Actor>(local); actor && !actor->IsDead(false) && WorldSync::HealthWithoutEnd(actor)) {
				if (++endlessKept <= LOGGED) {
					REX::INFO("Spawns: player {}'s copy of our {:08X} (spawn {:08X}) fell, but its health has no end here: it stands", a_death.playerId, local, a_death.refId);
				}
				return;
			}
			++oursKilled;  // a friend killed their copy of ours: it dies here too
		}
		// Killed now if it can be, else once it stands loaded in the world (TryKills, every frame). A copy lying down with its
		// runner's (Puppets::SetNpcDown) is essential through an override of ours while it does: the death is its runner's,
		// so its own override is back first, as WorldSync's TryKill has it (essential, it would be taken as dead as it gets).
		if (local != 0) {
			if (const auto actor = SaveGuard::LookUp<RE::Actor>(local); actor && !actor->IsDeleted()) {
				Puppets::EndNpcHold(actor);
			}
			pendingKills.Add(local, whose);
			TryKill(local, Clock::now());
		}
	}

	namespace
	{
		// The runtime NPC that has this ID now, its handle 0 when it is gone.
		UsedIds::Reference ReferenceOf(std::uint32_t a_local)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_local);
			return { a_local, actor ? actor->GetHandle().get_handle() : 0u };
		}
	}

	bool KilledHere(std::uint32_t a_local)
	{
		return killedHere.Is(ReferenceOf(a_local));
	}

	std::uint32_t OnLocalDeath(std::uint32_t a_local, bool a_reported)
	{
		// A creature of ours from a judged alias (QuestAliasDeaths::Judged) that died in our world, not held for the session's
		// list: that alias's next creature is a respawn of a fight going on here (DN119's script places one as the last dies),
		// shared as before. Ours we paired with a friend's spawn and killed for its death there count too.
		const auto actor = SaveGuard::LookUp<RE::Actor>(a_local);
		const auto self = ReferenceOf(a_local);
		const bool held = aliasHeld.Take(self);
		if (!held && actor) {
			aliasDeaths.DiedHere(AliasHeldOf(KeysOf(actor, true)));
		}
		const auto id = theirs.IdOf(a_local);
		const bool killedForReport = killedHere.Take(self);
		TellUnsharedDeath(a_local, actor,
			{ .inSession = LocalPlayer() != 0, .held = held, .killedForReport = killedForReport, .shared = ours.IdOf(a_local) != 0, .friends = id != 0, .reported = a_reported });
		if (killedForReport) {
			return 0;
		}
		if (const auto own = ours.IdOf(a_local)) {
			return own;
		}
		return id != 0 && theirs.DiedHere(id, Clock::now()) != 0 ? id : 0;  // our copy, killed here first: the kill is ours to report (raised if it is not taken: RaiseCopies)
	}

	void StopQuestRun(std::uint32_t a_quest, bool a_actorsOnly)
	{
		if (a_quest == 0) {
			return;
		}
		if (a_actorsOnly) {
			if (!std::ranges::contains(pendingSweeps, a_quest)) {
				pendingSweeps.push_back(a_quest);
			}
		} else if (!std::ranges::contains(pendingStops, a_quest, &PendingStop::quest)) {
			pendingStops.push_back({ a_quest, Clock::now() });
		}
	}

	bool StopsBooked()
	{
		return WorldSync::InWorld() && LocalPlayer() != 0;
	}

	std::vector<RE::ObjectRefHandle> RunActors(std::uint32_t a_quest)
	{
		std::vector<Removal> found;
		if (a_quest != 0) {
			GatherRunActors(a_quest, found);
		}
		std::vector<RE::ObjectRefHandle> out;
		for (const auto& removal : found) {
			if (removal.handle && !std::ranges::contains(out, removal.handle)) {
				out.push_back(removal.handle);
			}
		}
		return out;
	}

	void RemoveRunActors(std::uint32_t a_quest, const std::vector<RE::ObjectRefHandle>& a_actors)
	{
		for (const auto& handle : a_actors) {
			if (handle) {
				pendingRemovals.push_back({ handle, a_quest });  // Frame takes only one that still is an actor (a deleted one's handle is stale)
			}
		}
	}

	void Frame()
	{
		PERF_SCOPE("Spawns");  // inside NpcSync's part
		// Our encounters first: runs booked for a stop are stopped here, outside the actor scan that found them, and runs
		// whose quest no longer runs are over.
		if (WorldSync::InWorld() && LocalPlayer() != 0) {
			if (settleRuns) {
				SettleRunning(Clock::now());
			}
			encounters.Ran(Clock::now());  // a loading screen or a stall since the last frame is not counted by the windows
			if (!settleRuns) {
				encounters.Talking(PlayerInTalk(), Clock::now());  // nor is our player's time in a conversation or a scene
			}
			StopPending();
			CheckRuns(Clock::now());
			TakeHits();
			RemoveFollowed();
			SendFrameKits(Clock::now());
			TellKeptDeaths();
		}
		TryKills();
		// A friend's frame no longer shared takes its kit with it.
		std::erase_if(kitsHeard, [](const auto& a_entry) { return !theirs.Knows(a_entry.first); });
		std::erase_if(kitsShown, [](const auto& a_entry) { return !kitsHeard.contains(a_entry.first); });
		if (theirs.Size() == 0) {
			unplacedWhy.clear();
			whyNow.clear();  // none left to have no copy (`net status` counts these)
			return;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto cell = player ? player->GetParentCell() : nullptr;
		if (!cell || !WorldSync::InWorld() || Story::InOpening()) {
			return;
		}
		const auto now = Clock::now();
		const auto us = SpotOf(player);
		int        placedNow = 0;
		int        looksNow = 0;
		RaiseCopies(now);
		KeepCompanionCopies(now);
		unrunEnded += static_cast<std::uint32_t>(theirs.EndGraces(now));  // nobody took them back: over, and their copies go below
		for (const auto id : theirs.Ids()) {
			const auto copy = theirs.Find(id);
			if (!copy) {
				continue;
			}
			// A friend's NPC our game had no reference of (Absent) that it has now (its cell loaded here): ours is mirrored
			// (NpcSync), and our copy goes.
			if (!Protocol::IsSpawnRef(id) && !SpawnBook::Theirs::PlacedSuit(copy->spawn) && RE::TESForm::GetFormByID(id)) {
				if (++absentHereNow <= LOGGED) {  // a few lines in all: a game that loads and unloads such cells would say it again and again
					REX::INFO("Spawns: our game has {:08X} now; our copy of player {}'s goes, and ours is mirrored", id, copy->spawn.playerId);
				}
				if (copy->local != 0) {
					Discard(id, false);  // a corpse too: our game's own reference is here now, and would lie beside it
				}
				theirs.Forget(id);
				continue;
			}
			// A frame its owner's game made: placed as a friend's parked frame is, not as an NPC.
			if (Equipment::IsPowerArmorFrame(RE::TESForm::GetFormByID(copy->spawn.base))) {
				UpdateFrameCopy(id, cell, now, placedNow);
				continue;
			}
			// A quest alias's creature (QuestActors.h): ours from the same alias paired with it, or held back from a copy
			// while ours is in the alias.
			if (paired.contains(id)) {
				UpdatePaired(id, *copy, us);
				continue;
			}
			if ((copy->spawn.kind == Protocol::SpawnKind::kQuestActor || copy->spawn.kind == Protocol::SpawnKind::kPlain) && !copy->dead && !copy->gone && !RadiantSync::FollowsSpawn(id) &&
				PairOrHold(id, *copy, us, now)) {
				if (const auto held = theirs.Find(id); held && held->local == 0) {
					NoteHeld(id, *held, pairLooked[id], now);
				}
				continue;
			}
			if (const auto look = pairLooked.find(id); look != pairLooked.end()) {
				look->second.heldSince = {};
			}
			SpawnBook::Facts facts{ .player = us };
			if (const auto state = RemotePlayers::LastStateOf(copy->spawn.playerId)) {
				facts.owner = RemoteEdits::SpotOf(*state);
			}
			const auto from = PlaceBase(id, copy->spawn.base);
			if (copy->local != 0) {
				const auto ref = CopyOf(id);  // one the engine unloaded with its cell: back, or forgotten (see Refresh)
				// A corpse the engine unloaded with its cell is our game's from here on: its cell brings it back as it lay.
				if (!ref && LeaveCorpse(id)) {
					continue;  // the record is gone: copy points at nothing now
				}
				facts.copyThere = ref && !ref->IsDeleted() && ref->GetFormID() == copy->local;
				if (const auto it = placed.find(id); it != placed.end() && facts.copyThere) {
					const auto actor = ref->As<RE::Actor>();
					it->second.corpse = actor && actor->IsDead(false) && theirs.LeavesCorpse(id);
				}
				// Just placed, it has a cell before its 3D (SpawnBook::LOAD_WAIT): not taken for one that unloaded.
				if (facts.copyThere && ref->GetParentCell()) {
					facts.copyAt = SpotOf(ref.get());
					facts.copyLoaded = ref->Get3D() != nullptr;
				}
			} else {
				// An encounter's named character gets a copy unless our own game runs that encounter now (its own is here); so
				// does an actor of a radiant's run we follow with the owner's actors (RadiantSync::FollowsSpawn: it goes into the
				// quest's alias here, in place of our own, which is removed).
				facts.baseOk = BaseOk(from, (copy->spawn.kind == Protocol::SpawnKind::kEncounter && !QuestRunningHere(copy->spawn.quest)) || RadiantSync::FollowsSpawn(id));
				const auto seen = seenAt.try_emplace(id, now).first->second;
				facts.waiting = !NpcSync::RollOf(id) && now - seen < NpcRoll::IDENTITY_WAIT;
			}
			// A runtime NPC of our own of the same encounter standing where their game has it stands for it
			// (SpawnBook::Facts::oursThere): looked for only as the copy is about to be placed, never around one placed
			// already, and not kept: ours gone, the copy is placed.
			// Not for the host's game's settler (SettlerSpawns.h): a settler of our own save's standing there is another person,
			// and a job asked for the host's names its copy.
			if (copy->local == 0 && !SettlerSpawns::IsSettler(copy->spawn.kind) && theirs.WhyNotPlaced(id, facts, now) == SpawnBook::Theirs::Why::kPlace) {
				auto& look = oursThereLooked[id];
				if (look.at == Clock::time_point{} || now - look.at >= OURS_THERE_LOOK) {
					// None can be placed in this frame any more, or enough were looked for: this one's turn is a later frame.
					if (placedNow >= PLACE_PER_FRAME || looksNow >= OURS_LOOKS_PER_FRAME) {
						continue;
					}
					++looksNow;
					look.at = now;
					const auto roll = NpcSync::RollOf(id);
					const auto own = OwnMadeNpcAt(copy->spawn.base, roll ? roll->originalBase : 0, copy->at);
					if (own != 0 && own != look.own) {
						++npcCopiesWithheld;
						REX::INFO("Spawns: {:08X} of our own, the same encounter's, stands where player {}'s spawn {:08X} (base {:08X}) is: ours stands for it, no copy is placed while it does",
							own, copy->spawn.playerId, id, copy->spawn.base);
					}
					look.own = own;
				}
				facts.oursThere = look.own != 0;
			} else if (copy->local != 0) {
				oursThereLooked.erase(id);
			}
			// A friend's vehicle (SpawnBook::VehicleWhy): no copy beside the one our player rides that stands for it, nor on
			// or beside another vehicle here, and a placed one that comes to be either goes. Looked at every OURS_THERE_LOOK,
			// whether our player rides that copy every frame (a copy is never taken from under them).
			if (!copy->dead && !copy->gone && !SettlerSpawns::IsSettler(copy->spawn.kind)) {
				auto&      look = vehicleLooked[id];
				const auto ref = copy->local != 0 && facts.copyThere ? CopyOf(id) : RE::NiPointer<RE::TESObjectREFR>{};
				if (look.at == Clock::time_point{} || now - look.at >= OURS_THERE_LOOK) {
					look.at = now;
					look.facts = LookAroundVehicle(id, *copy, from, ref.get(), facts.copyAt, look.kind);
				} else if (look.facts.vehicle) {
					const auto ride = OurVehicle();
					const auto copyActor = ref ? ref->As<RE::Actor>() : nullptr;
					look.facts.ridden = (ride && copyActor && ride == copyActor) || Rides::Holds(copyActor);
				}
				facts.vehicle = look.facts;
				const auto keep = SpawnBook::VehicleWhy(facts.vehicle, copy->local != 0);
				if (keep != SpawnBook::VehicleKeep::kFree && keep != look.said) {
					const bool  byRide = keep == SpawnBook::VehicleKeep::kOurRide;
					const float off = byRide ? facts.vehicle.ourRide.value_or(-1.0f) : facts.vehicle.nearest.value_or(-1.0f);
					if (copy->local != 0) {
						++vehicleCopiesGone;
						REX::INFO("Spawns: our copy {:08X} of player {}'s vehicle {:08X} (base {:08X}) goes: {} ({:.0f} units off)", copy->local, copy->spawn.playerId, id, copy->spawn.base,
							byRide ? "the vehicle our player rides, our own game's, stands for it" : "it stands on or beside another vehicle here", off);
					} else {
						++vehicleCopiesWithheld;
						REX::INFO("Spawns: player {}'s vehicle {:08X} (base {:08X}) gets no copy here: {} ({:.0f} units off)", copy->spawn.playerId, id, copy->spawn.base,
							byRide ? "the vehicle our player rides, our own game's, stands for it" : "it would stand on or beside another vehicle here", off);
					}
				}
				look.said = keep;
			} else {
				vehicleLooked.erase(id);
			}
			const auto act = theirs.Decide(id, facts, now);
			switch (act) {
			case SpawnBook::Act::kPlace:
				{
					if (placedNow >= PLACE_PER_FRAME) {
						break;
					}
					++placedNow;
					const auto playerId = copy->spawn.playerId;
					const auto base = copy->spawn.base;
					const bool encounter = copy->spawn.kind == Protocol::SpawnKind::kEncounter;
					const bool settler = SettlerSpawns::IsSettler(copy->spawn.kind);
					const auto handle = PlaceCopy(id, *copy, from, cell);
					const auto ref = handle.get();
					if (!ref) {
						theirs.Placed(id, 0, now);
						++placeFailed;
						REX::WARN("Spawns: could not place a copy of player {}'s {:08X} (base {:08X}, from {:08X})", playerId, id, base, from);
						break;
					}
					placed[id] = { handle, now, SaveGuard::IdsOf(ref.get()) };
					theirs.Placed(id, ref->GetFormID(), now);
					++copiesPlaced;
					encountersPlaced += encounter;
					settlersPlaced += settler;
					// An encounter's actor and a settler are told past the plain spawns' lines, as their sharing is (Add):
					// the copy's id is read from this line.
					if (logged < LOGGED || (encounter && encountersPlaced <= LOGGED) || (settler && settlersPlaced <= LOGGED)) {
						++logged;
						REX::INFO("Spawns: placed {} as our copy of player {}'s {:08X}", RefTag::Of(ref.get()), playerId, id);
					}
					break;
				}
			case SpawnBook::Act::kDiscard:
				Discard(id);
				break;
			case SpawnBook::Act::kLost:
				NpcSync::DropMirror(id);
				placed.erase(id);
				theirs.Unplaced(id);
				++copiesLost;
				break;
			case SpawnBook::Act::kForget:
				theirs.Forget(id);
				seenAt.erase(id);
				break;
			case SpawnBook::Act::kMove:     // a frame's (UpdateFrameCopy): never an NPC's
			case SpawnBook::Act::kAbandon:
			case SpawnBook::Act::kNone:
				break;
			}
			if (act == SpawnBook::Act::kNone && copy->local == 0) {
				const auto why = theirs.WhyNotPlaced(id, facts, now);
				whyNow[id] = why;
				NoteUnplaced(id, *copy, why, facts, now);
			} else if (act != SpawnBook::Act::kNone) {
				unplacedWhy.erase(id);
			}
		}
		// A spawn forgotten some other way (its player gone, the server's word) takes its first sighting with it.
		std::erase_if(unplacedWhy, [&](const auto& a_entry) { return !theirs.Find(a_entry.first); });
		std::erase_if(whyNow, [&](const auto& a_entry) { return !theirs.Find(a_entry.first); });
		std::erase_if(seenAt, [&](const auto& a_entry) { return !theirs.Find(a_entry.first); });
		std::erase_if(oursThere, [&](std::uint32_t a_id) { return !theirs.Find(a_id); });
		std::erase_if(oursThereLooked, [&](const auto& a_entry) { return !theirs.Find(a_entry.first); });
		std::erase_if(vehicleLooked, [&](const auto& a_entry) { return !theirs.Find(a_entry.first); });
		std::erase_if(pairLooked, [&](const auto& a_entry) { return !theirs.Find(a_entry.first); });
		std::erase_if(paired, [&](const auto& a_entry) { return !theirs.Find(a_entry.first); });
		std::erase_if(pairedOwn, [&](const auto& a_entry) { return !paired.contains(a_entry.first); });
		std::erase_if(reportedKeyed, [](std::uint32_t a_local) { return !ours.Shares(a_local); });
		std::erase_if(yielding, [&](const auto& a_entry) { return now - a_entry.second.since >= YIELD_WAIT; });
		std::erase_if(keptClear, [&](std::uint32_t a_id) { return !theirs.Find(a_id); });
		std::erase_if(theirSeq, [&](const auto& a_entry) { return !theirs.Find(a_entry.first); });
		std::erase_if(theirHeard, [&](const auto& a_entry) { return !theirs.Find(a_entry.first); });
		std::erase_if(offeredEncounter, [&](const auto& a_entry) { return !ours.Holds(a_entry.first); });
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void DiscardCopies(bool a_load)
	{
		for (const auto id : theirs.Ids()) {
			const auto copy = theirs.Find(id);
			if (!copy || copy->local == 0) {
				continue;
			}
			// A frame copy someone is being sent out of is kept as it is, saved with the frame they wear (a load takes it with
			// the old world): buried, the save would have them wear a frame it does not have (RemotePlayers::SomeoneSentOutOf).
			if (const auto it = placed.find(id); it != placed.end()) {
				// One our player wears on loan is saved with them, as it is (FrameLoans: the LOAN record cleans it up after a load).
				if (const auto ref = it->second.handle.get(); ref && FrameLoans::KeepsThroughSave(ref.get())) {
					REX::INFO("Spawns: our copy {:08X} of player {}'s frame is kept through the save or load; our player wears it on loan", ref->GetFormID(), copy->spawn.playerId);
					continue;
				}
				if (const auto ref = it->second.handle.get(); ref && RemotePlayers::SomeoneSentOutOf(ref.get())) {
					REX::INFO("Spawns: our copy {:08X} of player {}'s frame is kept through the save or load; someone is being sent out of it", ref->GetFormID(), copy->spawn.playerId);
					RemotePlayers::NoteKeptThroughSave(ref.get());
					continue;
				}
			}
			// Before a save, a living copy (not one of our game's own creatures paired with theirs, which is ours to save as our
			// game has it) stays where it is, drawn and mirrored as it is, and is kept out of the save all the same
			// (RemotePlayers::KeepNpcCopyThroughSave: never one in a frame, seated or talking, which goes as before with its copies):
			// taken out and placed anew, a friend's enemies vanished for a moment at every save. NpcSync::ReleaseMirrors leaves its
			// mirror as it is.
			// So does a copy of a friend's frame (one they left standing, or their parked one taken over) with nobody else in it
			// and nobody being sent out of it (RemotePlayers::KeepCopyThroughSave), as an item's copy does.
			if (const auto it = placed.find(id); !a_load && it != placed.end() && !paired.contains(id)) {
				const auto ref = it->second.handle.get();
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (actor && actor->GetFormID() == copy->local && !actor->IsDead(false) && RemotePlayers::KeepNpcCopyThroughSave(actor)) {
					++keptThroughSaves;
					continue;
				}
				if (ref && !actor && ref->GetFormID() == copy->local && Equipment::IsPowerArmorFrame(ref->GetObjectReference()) &&
					RemotePlayers::KeepCopyThroughSave(ref.get())) {
					++framesKeptThroughSaves;
					continue;
				}
			}
			// Before a save a corpse is handed to our game, and saved as its own are (LeaveCorpse). A load takes the old world,
			// corpses and all: there it is deleted as the living copies are.
			Discard(id, !a_load);
		}
	}

	bool DropLentCopy(std::uint32_t a_id)
	{
		if (!placed.contains(a_id)) {
			return false;
		}
		Discard(a_id);
		return true;
	}

	std::vector<RE::ObjectRefHandle> FrameCopies()
	{
		std::vector<RE::ObjectRefHandle> out;
		for (const auto& [id, copy] : placed) {
			const auto spawn = theirs.Find(id);
			if (spawn && Equipment::IsPowerArmorFrame(RE::TESForm::GetFormByID(spawn->spawn.base))) {
				out.push_back(copy.handle);
			}
		}
		return out;
	}

	void OnGameLoaded()
	{
		// Our copies went before the load (DiscardCopies); a handle left would name something of the loaded game.
		for (const auto id : theirs.Ids()) {
			theirs.Unplaced(id);
		}
		placed.clear();
		paired.clear();  // unpaired before the load (DiscardCopies): the loaded world's quests pair afresh
		pairedOwn.clear();
		pairLooked.clear();
		killedHere.Clear();
		pendingKills.Clear();
		keptDeaths.Loaded();
		aliasDeaths.Loaded();  // our world's own deaths went with it; the list comes again with the world state asked for
		aliasHeld.Clear();
		aliasWaitNoted.clear();
		aliasUnshared.clear();
		raises.Clear();
		leaving.clear();
		placeWaits.clear();
		blockedNoted.clear();  // the loaded world's ids name other NPCs
		twinsNoted.clear();
		firstSeen.clear();
		yielding.clear();
		reportedKeyed.clear();
		unplacedWhy.clear();
		whyNow.clear();
		oursThere.clear();  // the loaded world's frames are looked at afresh
		keptClear.clear();
		encounters.Clear();  // the loaded world's encounters are its own runs, settled as its first frame comes (Frame)
		settleRuns = true;
		offeredEncounter.clear();
		calmOffered.clear();
		shareSettle.Clear();
		calmHeldNoted.clear();
		settlersHeldNoted.clear();
		awaitingNoted.Clear();
		ledOffered.clear();  // the loaded world's ids name other NPCs
		ledHeldNoted.clear();
		ledMissNoted.clear();
		madeOffered.clear();
		madeHeldNoted.clear();
		companionCopies.clear();
		piecesNoted.clear();
		pendingStops.clear();  // a quest of the world left behind
		pendingSweeps.clear();
		pendingRemovals.clear();
		followRemovals.clear();
		followDisabled.clear();
		followSettle.Clear();
		{
			std::scoped_lock l{ hitsLock };  // hits by NPCs of the world left behind
			hitsOnUs.clear();
		}
		encounterActors.clear();
		// Our NPCs' ids name the loaded game's references now: the ones we shared are let go (the others' copies go,
		// before anything the loaded game makes is offered under the same id), and what it makes is shared afresh.
		const auto released = ours.Ids();
		ours.Clear();
		ownFrames.clear();
		kitsSent.clear();
		if (LocalPlayer() == 0) {
			return;
		}
		for (std::size_t i = 0; i < released.size(); i += Protocol::MAX_ACTORS_PER_PACKET) {
			const auto end = (std::min)(released.size(), i + Protocol::MAX_ACTORS_PER_PACKET);
			outgoing.push_back(Protocol::EncodeRelease(std::vector<std::uint32_t>(released.begin() + i, released.begin() + end)));
		}
	}

	void Reset(Clock::time_point a_lastHeard)
	{
		// The hits on our player not taken yet are taken first, while their ids still name the actors that hit and our
		// copies of friends' NPCs are still known as theirs (a run of ours whose actor hurt our player stands); out of the
		// session they are taken each frame (IdleFrame). Out of the world (a loading screen, a quit to the menu) they go.
		if (WorldSync::InWorld()) {
			TakeHits();
		} else {
			std::scoped_lock l{ hitsLock };
			hitsOnUs.clear();
		}
		// Every copy goes, as at a save, but none is kept: one someone is being sent out of waits for them in RemotePlayers
		// (or, with the session over, is left to them). A corpse is handed to our game, as at a save (LeaveCorpse): what
		// lies on a friend's dead enemy is still there for our player after the session.
		for (const auto id : theirs.Ids()) {
			if (const auto copy = theirs.Find(id); copy && copy->local != 0) {
				Discard(id);
			}
		}
		placed.clear();
		paired.clear();
		pairedOwn.clear();
		pairLooked.clear();
		seenAt.clear();
		unplacedWhy.clear();
		whyNow.clear();
		placeWaits.clear();
		blockedNoted.clear();
		twinsNoted.clear();
		firstSeen.clear();
		yielding.clear();
		reportedKeyed.clear();
		absentNoBase.clear();
		theirs.Clear();
		raises.Clear();
		ours.Clear();
		ownFrames.clear();
		kitsSent.clear();
		kitsHeard.clear();
		kitsShown.clear();
		oursThere.clear();
		keptClear.clear();
		killedHere.Clear();
		pendingKills.Clear();
		keptDeaths.Lost(Clock::now());
		aliasDeaths.Reset();  // the session's list goes with it; our world's own deaths stay (it goes on)
		sharesHeld = false;
		aliasHeld.Clear();
		aliasWaitNoted.clear();
		// Our world goes on without the session, and so do our encounter runs: the book keeps them (when each began,
		// settled, hurt) and the stops it made, so a run rolled a moment before the link failed, or while out, is judged
		// as one against the welcome's spawns as we come back, not settled, its window counting only the time in contact
		// (Encounters::Book::LeftSession, Settle). The stops booked and not carried out are dropped below: their runs are
		// met afresh. Our encounter actors' handles stay (encounterActors).
		{
			std::vector<std::uint32_t> unstopped;
			unstopped.reserve(pendingStops.size());
			for (const auto& stop : pendingStops) {
				unstopped.push_back(stop.quest);
			}
			encounters.LeftSession(Clock::now(), a_lastHeard, unstopped);
		}
		theirSeq.clear();
		theirHeard.clear();
		offeredEncounter.clear();
		calmOffered.clear();
		shareSettle.Clear();
		calmHeldNoted.clear();
		settlersHeldNoted.clear();
		awaitingNoted.Clear();
		ledOffered.clear();
		ledHeldNoted.clear();
		ledMissNoted.clear();
		madeOffered.clear();
		madeHeldNoted.clear();
		companionCopies.clear();
		piecesNoted.clear();
		pendingStops.clear();
		pendingSweeps.clear();
		pendingRemovals.clear();
		followRemovals.clear();
		followDisabled.clear();
		followSettle.Clear();
		settleRuns = true;  // the next session's world is met as it comes up: what runs then, the book judges (Settle)
		outgoing.clear();
	}

	void OnServerChanged()
	{
		encounters.ServerChanged();
		keptDeaths.Left();
	}

	void OnWelcome(std::uint64_t a_session, std::uint32_t a_wentBack, bool a_hosting)
	{
		keptDeaths.Welcomed(a_session, a_wentBack, a_hosting, Clock::now());
		aliasDeaths.Welcomed();
	}

	void OnAliasDeaths(const Protocol::QuestAliasDeaths& a_list)
	{
		const bool first = !aliasDeaths.Current();
		aliasDeaths.Heard(a_list.aliases);
		if (first || a_list.aliases.size() <= LOGGED) {
			REX::INFO("Spawns: the session has {} quest alias(es) whose creature died{}", a_list.aliases.size(),
				first ? "; a creature of ours from one is killed here, not shared" : "");
		}
	}

	void Heard(Clock::time_point a_at)
	{
		encounters.Heard(a_at);
	}

	void IdleFrame()
	{
		if (WorldSync::InWorld()) {
			TakeHits();
		}
	}

	void HoldNewShares(bool a_on)
	{
		sharesHeld = a_on;
		REX::INFO("Spawns: the dev channel {} our new spawns", a_on ? "holds back" : "no longer holds back");
	}

	std::string DescribeShare(std::uint32_t a_ref)
	{
		const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
		const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
		if (!actor) {
			return "error: no such actor";
		}
		const auto local = actor->GetFormID();
		const auto process = actor->currentProcess;
		bool       high = false;
		if (const auto lists = RE::ProcessLists::GetSingleton()) {
			for (const auto& handle : lists->highActorHandles) {
				if (handle.get().get() == actor) {
					high = true;
					break;
				}
			}
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		const bool mayFollow = !actor->IsDead(false) && !NpcSync::IsOurCompanion(actor);
		const auto followedRun = mayFollow ? FollowedRadiantOf(actor) : 0u;
		auto       encounter = mayFollow ? EncounterOf(actor) : AliasKey{};
		const bool encounterRuns = encounter.quest != 0 && QuestRunningHere(encounter.quest);
		const auto ownedRadiant = mayFollow && (encounter.quest == 0 || !encounterRuns) ? OwnedRadiantOf(actor) : 0u;
		const auto settlerBench = player && mayFollow && (encounter.quest == 0 || !encounterRuns) && ownedRadiant == 0 ? WorkshopSync::SettlerBenchToShare(*actor) : 0u;
		const auto look = LedFactsOf(actor, player);
		const auto& f = look.facts;
		const bool fights = player && OursToShare(actor, player);
		const auto made = MadeFactsOf(actor, player);
		const bool noOther = !encounterRuns && ownedRadiant == 0 && settlerBench == 0 && !(mayFollow && LedCreatures::Led(f));
		const auto madeVerdict = player && noOther ? MadeCompanions::Decide(made, madeOffered.size()) : MadeCompanions::Verdict::kNo;
		const bool madeWaits = madeVerdict == MadeCompanions::Verdict::kWait && !madeOffered.contains(local);
		const bool madeOne = madeVerdict != MadeCompanions::Verdict::kNo && !madeWaits;
		const auto base = BaseToPlace(actor);
		// The first of Share's returns it would take now, in Share's order (nothing here changes anything).
		std::string_view gate = "offered";
		if (actor->IsPlayerRef() || Puppets::IsRegistered(actor) || Puppets::IsPuppet(actor)) {
			gate = "a player or a stand-in";
		} else if (actor->IsDeleted() || actor->IsDisabled()) {
			gate = "deleted or disabled";
		} else if (!actor->Get3D() || !actor->GetParentCell()) {
			gate = "no 3D or no cell";
		} else if (!Protocol::IsSpawnRef(local)) {
			gate = "no runtime NPC (a plugin's: NpcSync mirrors it)";
		} else if (theirs.IdOf(local) != 0) {
			gate = "our copy of a friend's spawn";
		} else if (LocalPlayer() == 0) {
			gate = "not in a session";
		} else if (Leaving(local)) {
			gate = "leaving";
		} else if (AwaitsFollowRemoval(actor)) {
			gate = "awaits its removal (a followedRun run's)";
		} else if (ours.IdOf(local) == 0 && WorkshopSync::PieceActor(*actor) != BuiltWalk::ActorPiece::kNo) {
			gate = "a workshop piece";
		} else if (followedRun != 0) {
			gate = "a followedRun radiant's";
		} else if (encounter.quest != 0 && (EncounterRuns::Follows(encounter.quest) || encounters.IsStopped(encounter.quest, Clock::now()))) {
			gate = "a followedRun or stopped encounter's";
		} else if (WorkshopSync::AwaitsPutAway(*actor)) {
			gate = "our own settler at the host's settlement, waiting to be put away";
		} else if (yielding.contains(local)) {
			gate = "yielding to a friend's twin";
		} else if (ours.IdOf(local) != 0) {
			gate = "shared already";
		} else if (sharesHeld) {
			gate = "held by the dev channel (sharehold)";
		} else if (madeWaits) {
			gate = "a companion made at run time, waiting for a place";
		} else if (!player || (!encounterRuns && ownedRadiant == 0 && settlerBench == 0 && !LedCreatures::Led(f) && !madeOne && !fights)) {
			gate = "calm and no rule's (not shared)";
		} else if (SpawnBook::ShareBlock(base, Placeable(SpotOf(actor))) != SpawnBook::Block::kNone) {
			gate = "blocked (no base or no place)";
		}
		return std::format(
			"share {:08X} gate='{}' high={} level={} spawnId={:08X} copyOf={:08X} followedRadiant={:08X} encounter={:08X}{} ownedRadiant={:08X} settlerBench={:08X} fights={} "
			"base={:08X} led: links={} leader={:08X} creature={} vertibird={} leaderRunHere={} leaderNear={} ledFails='{}' ledOurs={} "
			"made: current={} been={} canBe={} madeOurs={}",
			local, gate, high, process ? static_cast<int>(process->processLevel) : -1, ours.IdOf(local), theirs.IdOf(local), followedRun, encounter.quest,
			encounter.quest != 0 && !encounterRuns ? "(not running)" : "", ownedRadiant, settlerBench, fights, base, look.links, look.leader, f.creature, f.vertibird,
			f.leaderRunHere, f.leaderNear, LedCreatures::Failing(f), ledOffered.size(), made.current, made.been, made.canBe, madeOffered.size());
	}

	std::string Describe()
	{
		return std::format("spawns: ours={} theirs={} copies={} reported={} granted={} refused={} received={} placed={} placeFailed={} discarded={} keptThroughSaves={}/{} lost={} killed={}/{} kills: killsTried={} killsLifted={} killsWaiting={} killsGivenUp={} killsStoodUp={} frames: ours={} reported={} placed={} moved={} taken={} unloaded={} back={} oursThere={}/{} keptClear={}/{} npcOursThere={} copiesRolled={}/{} absent={}/{} unrunKept={} unrunEnded={} questActors: paired={} pairs={} unpairs={} keyed={} twinsHeld={} restored={} spotPairs={} yields={} keyTakenPlain={}", ours.Size(),
			theirs.Size(), theirs.PlacedCount(), reported, granted, refused, received, copiesPlaced, placeFailed, copiesDiscarded, keptThroughSaves, framesKeptThroughSaves, copiesLost, copiesKilled, oursKilled, killsTried, protectionsLifted, pendingKills.Size(), killsGivenUp, killsStoodUp, ownFrames.size(), framesReported,
			frameCopiesPlaced, frameCopiesMoved, frameCopiesTaken, copiesUnloaded, copiesBack, oursThere.size(), frameCopiesWithheld, keptClear.size(), frameCopiesKeptClear, npcCopiesWithheld, copiesRolled, copiesNotRolled, absentBooked, absentNoBase.size(), unrunKept, unrunEnded,
			paired.size(), pairs, unpairs, keyedReported, twinsHeld, rollsRestored, spotPairs, yields, keyTakenPlain) +
		       std::format(" encounters: runs={} shared={} calm={} calmHeld={} received={} stopped={} stopsWaited={} removed={} over={} sharedOn={} theirsOver={} kindsVetoed={} hurt={} followRemoved={} followKept={} followWaited={} followDisabled={} radiantActors={} settle={}/{}/{} rejoinStops={}", encounters.Size(), encountersShared, calmOffered.size(), calmHeld,
			   encountersReceived, encountersStopped, stopsWaited, actorsRemoved, encountersOver, sharedOn, theirsOver, kindsVetoed, runsHurt, followRemoved, followKept, followWaited, followDisabledCount, radiantActorsShared, shareSettle.Size(),
			   shareSettle.Begun(), shareSettle.Expired(), rejoinStops) +
		       // The host's game's settlers (SettlerSpawns.h). Every field's name is this segment's own: the rig reads a field by its name.
		       std::format(" settlers: settlersAwaiting={} settlersOurs={} settlersShared={} settlersHeld={} settlersTheirs={} settlersReceived={} settlersVetoed={} piecesKept={} framesVetoed={}", awaitingKept, ours.Count(SpawnPlaces::Group::kSettler), settlersShared, settlersHeld,
			   TheirSettlers(), settlersReceived, settlersVetoed, piecesKept, framesVetoed) +
		       std::format(" corpsesLeft={} corpsesHeld={}", corpsesLeft, corpsesHeld) +  // dead copies handed to our game as corpses (LeaveCorpse)
		       std::format(" vehicleCopiesWithheld={} vehicleCopiesGone={}", vehicleCopiesWithheld, vehicleCopiesGone) +  // friends' vehicles kept apart from ours (SpawnBook::VehicleWhy)
		       // Our creatures that walk with an NPC our game runs (LedCreatures.h): shared now, shared so far, held for want of a place.
		       std::format(" led: ledOurs={} ledShared={} ledHeld={}", std::ranges::count_if(ledOffered, [](std::uint32_t a_local) { return ours.Shares(a_local); }), ledShared, ledHeld) +
		       // Our companions made at run time (MadeCompanions.h), as the led ones; friends' ones with a copy here, and how often one was blocked.
		       std::format(" made: madeOurs={} madeShared={} madeHeld={} madeTheirs={} madeBlocked={}",
			       std::ranges::count_if(madeOffered, [](std::uint32_t a_local) { return ours.Shares(a_local); }), madeShared, madeHeld, companionCopies.size(), companionCopiesBlocked) +
		       // The pieces on shared frames (FrameKit.h). Every field's name is this segment's own.
		       std::format(" kits: kitsSent={} kitsHeard={} kitsFilled={} kitsAlreadyOn={}", kitsSentCount, kitsHeardCount, kitsFilled, kitsAlreadyOn) +
		       // Quest aliases whose creature died in the session (QuestAliasDeaths.h): the list's size, whether it came since the
		       // welcome or the load, the aliases whose creature died here, our creatures killed for it, those that waited, and those
		       // that died unshared and were told to the server (toldLate: after a lost link).
		       std::format(" aliasDeaths: aliasDead={} aliasListed={} aliasDiedHere={} aliasHeld={} aliasWaited={} aliasTold={} aliasToldLate={}", aliasDeaths.Size(), aliasDeaths.Current(), aliasDeaths.DiedHereCount(),
			   aliasHolds, aliasWaits, aliasTold, aliasToldLate) +
		       Unplaced() + " " + FrameLoans::Describe();
	}
}
